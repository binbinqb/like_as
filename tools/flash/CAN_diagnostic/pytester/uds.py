"""UDS test client for one ISO-TP address pair.

CLI exit codes: 0 positive response, 1 transport/protocol error, 2 invalid
arguments, 3 timeout, 4 final negative response. Traffic logs go to stderr.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import math
import time

import can
import isotp

if __package__:
    from .isotp_transport import MAX_PAYLOAD_SIZE, IsoTp, add_transport_options, validate_transport_options
    from .kvaser_bus import KvaserBus
    from .log import log_layer, log_message
else:
    from isotp_transport import MAX_PAYLOAD_SIZE, IsoTp, add_transport_options, validate_transport_options
    from kvaser_bus import KvaserBus
    from log import log_layer, log_message


class UdsProtocolError(Exception):
    """The received payload does not match the active UDS request."""


@dataclass(frozen=True)
class UdsResponse:
    payload: bytes
    nrc: int | None = None

    @property
    def positive(self) -> bool:
        return self.nrc is None


class UdsClient:
    """Run sequential UDS tests over a caller-owned ISO-TP session."""

    def __init__(self, transport: IsoTp) -> None:
        self._transport = transport

    def request(self, payload: bytes, *, timeout: float = 6.0) -> UdsResponse:
        """Wait for the final response, logging NRC 0x78 replies along the way."""
        if not 1 <= len(payload) <= MAX_PAYLOAD_SIZE:
            raise ValueError(f"UDS request must contain 1 to {MAX_PAYLOAD_SIZE} bytes")
        if not math.isfinite(timeout) or timeout <= 0:
            raise ValueError("timeout must be positive and finite")

        sid = payload[0]
        deadline = time.monotonic() + timeout
        with log_layer("UDS"):
            log_message("UDS", "TX", payload)
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("UDS deadline expired before sending")
            self._transport.send(payload, timeout=remaining)
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError("UDS final response timed out")
                reply = self._transport.receive(timeout=remaining)
                log_message("UDS", "RX", reply)
                if reply[:1] == b"\x7F":
                    if len(reply) != 3 or reply[1] != sid:
                        raise UdsProtocolError("negative response length or requested SID does not match")
                    if reply[2] == 0x78:
                        continue
                    return UdsResponse(reply, nrc=reply[2])
                if not reply or reply[0] != ((sid + 0x40) & 0xFF):
                    raise UdsProtocolError(f"unexpected positive response for SID 0x{sid:02X}")
                return UdsResponse(reply)

    def tester_present(self, *, timeout: float = 6.0) -> UdsResponse:
        response = self.request(b"\x3E\x00", timeout=timeout)
        if response.positive and response.payload != b"\x7E\x00":
            raise UdsProtocolError("TesterPresent response must echo subfunction 0x00")
        return response

    def tester_present_suppressed(self, *, timeout: float = 6.0) -> None:
        """Send TesterPresent with suppressPositiveResponse set."""
        payload = b"\x3E\x80"
        with log_layer("UDS"):
            log_message("UDS", "TX", payload)
            self._transport.send(payload, timeout=timeout)

    def read_did(self, did: int, *, timeout: float = 6.0) -> UdsResponse:
        if not 0 <= did <= 0xFFFF:
            raise ValueError("DID must be a 16-bit value")
        encoded = did.to_bytes(2, "big")
        response = self.request(b"\x22" + encoded, timeout=timeout)
        if response.positive and response.payload[1:3] != encoded:
            raise UdsProtocolError(f"ReadDataByIdentifier response must echo DID 0x{did:04X}")
        return response


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Run one UDS test and print a JSON result")
    commands = parser.add_subparsers(dest="command", required=True)
    request = commands.add_parser("request", help="Send any hex UDS payload and wait for its final reply")
    request.add_argument("payload", type=bytes.fromhex, help='Hex payload, e.g. "22 F1 90"')
    tester = commands.add_parser("tester-present", help="Check TesterPresent 3E 00")
    read_did = commands.add_parser("read-did", help="Read one DID and check the echoed value")
    read_did.add_argument("did", help="Hex DID, e.g. F190")
    for command in (request, tester, read_did):
        add_transport_options(command, timeout=6.0)
    args = parser.parse_args(argv)
    tx_id, rx_id = validate_transport_options(parser, args)
    if args.command == "request" and not 1 <= len(args.payload) <= MAX_PAYLOAD_SIZE:
        parser.error(f"payload must contain 1 to {MAX_PAYLOAD_SIZE} bytes")
    if args.command == "read-did":
        try:
            did = int(args.did, 16)
        except ValueError:
            parser.error("DID must be hexadecimal")
        if not 0 <= did <= 0xFFFF:
            parser.error("DID must be a 16-bit value")

    result = {"command": args.command, "channel": args.channel, "tx_id": tx_id, "rx_id": rx_id}
    try:
        with KvaserBus(args.channel, args.bitrate) as bus:
            client = UdsClient(IsoTp(bus, tx_id=tx_id, rx_id=rx_id, extended=args.extended))
            if args.command == "tester-present":
                reply = client.tester_present(timeout=args.timeout)
            elif args.command == "read-did":
                reply = client.read_did(did, timeout=args.timeout)
            else:
                reply = client.request(args.payload, timeout=args.timeout)
        result.update(status="ok" if reply.positive else "negative",
                      payload_hex=reply.payload.hex(" ").upper())
        if reply.nrc is not None:
            result["nrc"] = reply.nrc
        exit_code = 0 if reply.positive else 4
    except (TimeoutError, isotp.FlowControlTimeoutError, isotp.ConsecutiveFrameTimeoutError) as exc:
        result.update(status="timeout", error=str(exc))
        exit_code = 3
    except (UdsProtocolError, can.CanError, OSError, isotp.IsoTpError, ValueError) as exc:
        result.update(status="error", error=str(exc))
        exit_code = 1
    print(json.dumps(result, ensure_ascii=True))
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
