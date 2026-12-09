"""Synchronous ISO-TP transport for Kvaser based on can-isotp 2.x.

Dependencies: python-can and can-isotp==2.0.7. Use one session per bus reader.
The caller owns the KvaserBus. Data is a complete application payload, without
the ISO-TP header or CAN frame padding. UDS responses are returned as received.
"""

from __future__ import annotations

import argparse
import json
import math
import time

import can
import isotp

if __package__:
    from .kvaser_bus import DEFAULT_BITRATE, DEFAULT_CHANNEL, KvaserBus
    from .log import log_layer, log_message
else:
    from kvaser_bus import DEFAULT_BITRATE, DEFAULT_CHANNEL, KvaserBus
    from log import log_layer, log_message


DEFAULT_TX_ID = 0x7E0
DEFAULT_RX_ID = 0x7E8
MAX_PAYLOAD_SIZE = 4095


class IsoTp:
    """Exchange complete ISO-TP payloads over one Classic CAN address pair."""

    def __init__(
        self,
        bus: KvaserBus,
        *,
        tx_id: int = DEFAULT_TX_ID,
        rx_id: int = DEFAULT_RX_ID,
        extended: bool = False,
    ) -> None:
        self._bus = bus
        self._deadline = 0.0
        mode = isotp.AddressingMode.Normal_29bits if extended else isotp.AddressingMode.Normal_11bits
        self._transport = isotp.TransportLayerLogic(
            rxfn=self._recv_frame,
            txfn=self._send_frame,
            address=isotp.Address(mode, txid=tx_id, rxid=rx_id),
            error_handler=self._raise_transport_error,
            params={
                "tx_padding": 0xCC,
                "tx_data_min_length": 8,
                "blocksize": 8,
                "wftmax": 8,
                "max_frame_size": MAX_PAYLOAD_SIZE,
            },
        )

    def send(self, payload: bytes, *, timeout: float = 2.0) -> None:
        """Send one payload, including any required flow-control exchanges."""
        with log_layer("ISO-TP"):
            self._send(payload, time.monotonic() + self._validate_timeout(timeout))

    def receive(self, *, timeout: float = 2.0) -> bytes:
        """Return one reassembled payload or raise TimeoutError."""
        with log_layer("ISO-TP"):
            return self._receive(time.monotonic() + self._validate_timeout(timeout))

    def request(self, payload: bytes, *, timeout: float = 2.0) -> bytes:
        """Send a payload and receive one reply under a shared deadline."""
        with log_layer("ISO-TP"):
            deadline = time.monotonic() + self._validate_timeout(timeout)
            self._send(payload, deadline)
            return self._receive(deadline)

    @staticmethod
    def _validate_timeout(timeout: float) -> float:
        if not math.isfinite(timeout) or timeout <= 0:
            raise ValueError("timeout must be positive and finite")
        return timeout

    def _send(self, payload: bytes, deadline: float) -> None:
        if not 1 <= len(payload) <= MAX_PAYLOAD_SIZE:
            raise ValueError(f"payload must contain 1 to {MAX_PAYLOAD_SIZE} bytes")
        self._transport.send(payload)
        while self._transport.transmitting():
            self._poll(deadline)
        log_message("ISO-TP", "TX", payload)

    def _receive(self, deadline: float) -> bytes:
        while True:
            payload = self._transport.recv()
            if payload is not None:
                log_message("ISO-TP", "RX", payload)
                return bytes(payload)
            self._poll(deadline)

    def _poll(self, deadline: float) -> None:
        self._deadline = deadline
        remaining = deadline - time.monotonic()
        try:
            if remaining <= 0:
                raise TimeoutError("ISO-TP operation timed out")
            read_timeout = min(0.01, remaining)
            cf_delay = self._transport.next_cf_delay()
            if cf_delay is not None:
                read_timeout = min(read_timeout, cf_delay)
            self._transport.process(rx_timeout=read_timeout)
        except (OSError, can.CanError, isotp.IsoTpError):
            self._transport.reset()
            raise

    def _recv_frame(self, timeout: float) -> isotp.CanMessage | None:
        remaining = self._deadline - time.monotonic()
        if remaining <= 0:
            return None
        frame = self._bus.recv(timeout=min(timeout, remaining))
        if frame is None or frame.is_remote_frame or frame.is_error_frame or frame.is_fd:
            return None
        return isotp.CanMessage(arbitration_id=frame.arbitration_id, dlc=frame.dlc,
                               data=frame.data, extended_id=frame.is_extended_id)

    def _send_frame(self, frame: isotp.CanMessage) -> None:
        remaining = self._deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("ISO-TP operation timed out before sending a CAN frame")
        message = self._bus.make_frame(frame.arbitration_id, frame.data,
                                       extended=frame.is_extended_id)
        self._bus.send(message, timeout=remaining)

    @staticmethod
    def _raise_transport_error(error: isotp.IsoTpError) -> None:
        raise error


def add_transport_options(parser: argparse.ArgumentParser, *, timeout: float = 2.0) -> None:
    parser.add_argument("--channel", type=int, default=DEFAULT_CHANNEL)
    parser.add_argument("--bitrate", type=int, default=DEFAULT_BITRATE)
    parser.add_argument("--tx-id", default=f"{DEFAULT_TX_ID:X}", help="Hex CAN request ID")
    parser.add_argument("--rx-id", default=f"{DEFAULT_RX_ID:X}", help="Hex CAN response ID")
    parser.add_argument("--extended", action="store_true", help="Use 29-bit CAN IDs with normal addressing")
    parser.add_argument("--timeout", type=float, default=timeout, help="Total request/reply timeout in seconds")


def validate_transport_options(parser: argparse.ArgumentParser, args: argparse.Namespace) -> tuple[int, int]:
    try:
        tx_id = int(args.tx_id, 16)
        rx_id = int(args.rx_id, 16)
    except ValueError:
        parser.error("TX and RX IDs must be hexadecimal")
    if args.channel < 0 or args.bitrate <= 0:
        parser.error("channel must be non-negative and bitrate must be positive")
    id_limit = 0x1FFFFFFF if args.extended else 0x7FF
    if not (0 <= tx_id <= id_limit and 0 <= rx_id <= id_limit and tx_id != rx_id):
        parser.error("TX and RX must be distinct CAN IDs in the selected frame format")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("timeout must be positive and finite")
    return tx_id, rx_id


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Send one ISO-TP request and print a JSON reply")
    parser.add_argument("payload", type=bytes.fromhex, help='Hex application payload, e.g. "22 F1 90"')
    add_transport_options(parser)
    args = parser.parse_args(argv)
    tx_id, rx_id = validate_transport_options(parser, args)
    if not 1 <= len(args.payload) <= MAX_PAYLOAD_SIZE:
        parser.error(f"payload must contain 1 to {MAX_PAYLOAD_SIZE} bytes")

    result = {"channel": args.channel, "tx_id": tx_id, "rx_id": rx_id}
    exit_code = 0
    try:
        with KvaserBus(args.channel, args.bitrate) as bus:
            session = IsoTp(bus, tx_id=tx_id, rx_id=rx_id, extended=args.extended)
            reply = session.request(args.payload, timeout=args.timeout)
        result.update(status="ok", payload_hex=reply.hex(" ").upper())
    except (TimeoutError, isotp.FlowControlTimeoutError, isotp.ConsecutiveFrameTimeoutError) as exc:
        result.update(status="timeout", error=str(exc))
        exit_code = 3
    except (can.CanError, OSError, isotp.IsoTpError, ValueError) as exc:
        result.update(status="error", error=str(exc))
        exit_code = 1
    print(json.dumps(result, ensure_ascii=True))
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
