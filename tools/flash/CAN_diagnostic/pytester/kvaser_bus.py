"""Kvaser Classical CAN helpers and a JSON CLI for test scripts.

Use KvaserBus as a context manager. The CLI writes operation results as one JSON
object to stdout. Exit codes are 0 for success, 1 for a bus error, 2 for invalid
arguments, and 3 for a receive timeout (including partial results).
"""

from __future__ import annotations

import argparse
import json
import math
import time

import can

if __package__:
    from .log import log_message
else:
    from log import log_message


DEFAULT_CHANNEL = 0
DEFAULT_BITRATE = 500_000


class KvaserBus:
    """Own the connection to one Kvaser Classical CAN channel."""

    def __init__(self, channel: int = DEFAULT_CHANNEL, bitrate: int = DEFAULT_BITRATE) -> None:
        self._bus = can.Bus(interface="kvaser", channel=channel, bitrate=bitrate,
                            fd=False, ignore_config=True)

    def __enter__(self) -> KvaserBus:
        return self

    def __exit__(self, exc_type, exc_value, traceback) -> None:
        self.close()

    def close(self) -> None:
        """Release the Kvaser channel."""
        self._bus.shutdown()

    @staticmethod
    def list_channels() -> list[dict]:
        """Enumerate channels without opening them for communication."""
        return list(can.detect_available_configs(interfaces="kvaser"))

    @staticmethod
    def make_frame(arbitration_id: int, data: bytes = b"", *, extended: bool = False) -> can.Message:
        """Build a validated Classical CAN data frame."""
        return can.Message(arbitration_id=arbitration_id, data=data, is_extended_id=extended,
                           is_fd=False, check=True)

    def send(self, frame: can.Message, *, timeout: float = 1.0) -> None:
        """Transmit a frame, waiting up to timeout seconds for the driver."""
        self._bus.send(frame, timeout=timeout)
        log_message("CAN", "TX", frame.data, can_id=frame.arbitration_id)

    def recv(self, timeout: float = 1.0) -> can.Message | None:
        """Receive one raw CAN frame. A zero timeout polls without blocking."""
        frame = self._bus.recv(timeout=timeout)
        if frame is not None:
            log_message("CAN", "RX", frame.data, can_id=frame.arbitration_id)
        return frame

    def receive(
        self,
        *,
        timeout: float = 1.0,
        count: int = 1,
        arbitration_id: int | None = None,
        extended: bool = False,
    ) -> list[can.Message]:
        """Read up to count frames before a single deadline, returning any partial result.

        An ID filter also matches its frame format. Skipped frames consume the same
        timeout budget and do not modify the bus's hardware filters.
        """
        if count < 1 or not math.isfinite(timeout) or timeout <= 0:
            raise ValueError("count and timeout must be positive, and timeout must be finite")

        frames = []
        deadline = time.monotonic() + timeout
        while len(frames) < count:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                break
            frame = self._bus.recv(timeout=remaining)
            if frame is None:
                break
            if arbitration_id is not None and (
                frame.is_error_frame
                or frame.arbitration_id != arbitration_id
                or frame.is_extended_id != extended
            ):
                continue
            frames.append(frame)
            log_message("CAN", "RX", frame.data, can_id=frame.arbitration_id)
        return frames


def _frame_json(frame: can.Message) -> dict:
    return {
        "arbitration_id": frame.arbitration_id,
        "extended": frame.is_extended_id,
        "data_hex": frame.data.hex(" ").upper(),
        "dlc": frame.dlc,
        "timestamp": frame.timestamp,
        "remote": frame.is_remote_frame,
        "error": frame.is_error_frame,
    }


def _timeout(value: str) -> float:
    seconds = float(value)
    if not math.isfinite(seconds) or seconds <= 0:
        raise argparse.ArgumentTypeError("timeout must be positive and finite")
    return seconds


def _hex_id(value: str) -> int:
    try:
        return int(value, 16)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("CAN ID must be hexadecimal, e.g. 7E0") from exc


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Kvaser Classical CAN tool with JSON output")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("list", help="List detected Kvaser channels")
    send = commands.add_parser("send", help="Send one Classical CAN data frame")
    recv = commands.add_parser("recv", help="Receive frames within a total time limit")
    for command in (send, recv):
        command.add_argument("--channel", type=int, default=DEFAULT_CHANNEL, help="Kvaser channel index")
        command.add_argument("--bitrate", type=int, default=DEFAULT_BITRATE, help="Bitrate in bit/s")
        command.add_argument("--id", dest="arbitration_id", type=_hex_id,
                             required=command is send, help="Hex CAN ID, e.g. 7E0 or 0x7E0")
        command.add_argument("--extended", action="store_true", help="Use a 29-bit ID")
        command.add_argument("--timeout", type=_timeout, default=1.0, help="Timeout in seconds")
    send.add_argument("--data", type=bytes.fromhex, default=b"", help='Hex data, e.g. "02 3E 00"')
    recv.add_argument("--count", type=int, default=1, help="Number of frames to collect")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = _parser()
    args = parser.parse_args(argv)
    if args.command != "list":
        if args.channel < 0 or args.bitrate < 1:
            parser.error("channel must be non-negative and bitrate must be positive")
        if args.command == "recv" and (args.count < 1 or (args.extended and args.arbitration_id is None)):
            parser.error("recv requires a positive count and --extended requires --id")
        if args.arbitration_id is not None:
            try:
                frame = KvaserBus.make_frame(args.arbitration_id, getattr(args, "data", b""),
                                             extended=args.extended)
            except ValueError as exc:
                parser.error(str(exc))

    exit_code = 0
    try:
        if args.command == "list":
            result = {"status": "ok", "channels": KvaserBus.list_channels()}
        else:
            with KvaserBus(args.channel, args.bitrate) as bus:
                if args.command == "send":
                    bus.send(frame, timeout=args.timeout)
                    result = {"status": "ok", "channel": args.channel, "sent": _frame_json(frame)}
                    result["sent"].pop("timestamp")  # A constructed message has no bus timestamp.
                else:
                    frames = bus.receive(count=args.count, timeout=args.timeout,
                                         arbitration_id=args.arbitration_id, extended=args.extended)
                    exit_code = 0 if len(frames) == args.count else 3
                    result = {"status": "ok" if exit_code == 0 else "timeout", "channel": args.channel,
                              "frames": [_frame_json(frame) for frame in frames]}
    except (can.CanError, OSError, ValueError) as exc:
        result = {"status": "error", "command": args.command, "error": str(exc)}
        exit_code = 1
    print(json.dumps(result, ensure_ascii=True))
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
