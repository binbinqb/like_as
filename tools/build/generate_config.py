# -*- coding: utf-8 -*-
"""构建期 Board / Shell 配置生成入口（自研工具）。

命令行与迁移前一致，CMake 调用方式不变：

    python -B tools/build/generate_config.py <tools> <Board|Shell> <真源> <输出父目录>

- `<tools>`：旧入口用来把 `tools/` 加进 `sys.path` 以便 import `generator.*`；
  新工具不再需要它，仅为兼容旧命令行保留（不参与生成）。
- `<真源>`：Board 给 `board.yaml`，Shell 给 `Shell.json`；两者都兼容 YAML/JSON。
- `<输出父目录>`：产物写到其下的 `GEN/`，即 `generated/Board/GEN` 与
  `generated/Shell/GEN`——路径/文件名被 host_build.py、config_view.py、
  perf_mon.c、rte_sched.c 等消费，不能变。

旧链路会先把 YAML 落成 JSON 中间产物再交给上游生成器；新工具直接读 YAML，
中间 JSON 没有消费方，不再落盘。
"""

import os as _os, sys as _sys

_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
	_sys.path.insert(0, _ROOT)

import sys
from pathlib import Path

from tools.new_config_tool.boardgen.generate import generate

_USAGE = ("用法: generate_config.py <tools> <Board|Shell> <真源> <输出父目录>")


def main():
	args = sys.argv[1:]
	if len(args) != 4:
		raise SystemExit(_USAGE)
	_tools_legacy, config_type, source, destination = args

	# 与迁移前一致：产物落在 <destination>/GEN/。
	out_dir = Path(destination).resolve() / "GEN"
	if config_type == "Board":
		generate(board_yaml=source, board_out_dir=out_dir)
	elif config_type == "Shell":
		generate(shell_json=source, shell_out_dir=out_dir)
	else:
		raise SystemExit("未知配置类型：%s（只支持 Board / Shell）\n%s"
		                 % (config_type, _USAGE))


if __name__ == "__main__":
	main()
