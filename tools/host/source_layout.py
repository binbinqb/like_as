"""Resolve public infrastructure headers without importing the build system."""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from pathlib import Path


INFRAS_ROOT = Path(_ROOT) / "src" / "infras"


def infras_includes(*modules):
    """Return the include directories of the named modules."""
    return [str(INFRAS_ROOT / module / "include") for module in modules]
