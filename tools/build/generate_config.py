"""Run an existing Board or Shell generator on a build-local copy of its input.

输入可以是 JSON 或 YAML：YAML 是真源，构建时在这里落成 JSON 再交给上游生成器
（上游只认 JSON 路径）。中间产物只写在构建目录，不碰仓库。
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from importlib import import_module
from pathlib import Path
from shutil import copyfile
import sys

from tools.config import config_source


def main():
    tools, config_type, source, destination = sys.argv[1:]
    sys.path.insert(0, tools)
    source_path = Path(source)
    target_dir = Path(destination).resolve()
    target_dir.mkdir(parents=True, exist_ok=True)

    if config_source.is_yaml(source_path):
        destination_path = Path(config_source.materialize(str(source_path), str(target_dir)))
    else:
        destination_path = target_dir / source_path.name
        copyfile(source_path, destination_path)

    import_module(f"generator.{config_type}").Gen(str(destination_path))


if __name__ == "__main__":
    main()
