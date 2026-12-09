"""Resolve public infrastructure headers without importing the build system."""

from pathlib import Path


INFRAS_ROOT = Path(__file__).resolve().parents[1] / "src" / "infras"


def infras_includes(*modules):
    """Return the include directories of the named modules."""
    return [str(INFRAS_ROOT / module / "include") for module in modules]
