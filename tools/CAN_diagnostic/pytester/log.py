"""Print diagnostic traffic at the outermost active protocol layer."""

from contextlib import contextmanager
from contextvars import ContextVar
from datetime import datetime
import sys
from typing import Callable


_active_layer: ContextVar[str | None] = ContextVar("diagnostic_log_layer", default=None)
_writer: ContextVar[Callable[[str], None] | None] = ContextVar("diagnostic_log_writer", default=None)


@contextmanager
def log_output(writer: Callable[[str], None]):
    """Route logs from this operation to a caller such as the desktop UI."""
    token = _writer.set(writer)
    try:
        yield
    finally:
        _writer.reset(token)


@contextmanager
def log_layer(layer: str):
    """Keep the outer caller's layer active until its operation finishes."""
    if _active_layer.get() is not None:
        yield
        return
    token = _active_layer.set(layer)
    try:
        yield
    finally:
        _active_layer.reset(token)


def log_message(layer: str, direction: str, data: bytes | bytearray, *, can_id: int | None = None) -> None:
    """Write one timestamped hex dump to stderr, leaving stdout for CLI JSON."""
    if _active_layer.get() not in (None, layer):
        return
    stamp = datetime.now().isoformat(sep=" ", timespec="milliseconds")
    label = layer if can_id is None else f"{layer} 0x{can_id:X}"
    line = f"{stamp} {direction} [{label}] {data.hex(' ').upper()}"
    writer = _writer.get()
    if writer is None:
        print(line, file=sys.stderr, flush=True)
    else:
        writer(line)
