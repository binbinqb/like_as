"""Run an existing Board or Shell generator on a build-local copy of its input."""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from importlib import import_module
from pathlib import Path
from shutil import copyfile
import sys


def main():
    tools, config_type, source, destination = sys.argv[1:]
    sys.path.insert(0, tools)
    source_path = Path(source)
    destination_path = Path(destination).resolve() / source_path.name
    destination_path.parent.mkdir(parents=True, exist_ok=True)
    copyfile(source_path, destination_path)
    import_module(f"generator.{config_type}").Gen(str(destination_path))


if __name__ == "__main__":
    main()
