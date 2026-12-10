# -*- coding: utf-8 -*-
"""Board / Shell 构建期配置生成入口。

旧链路：`tools/build/generate_config.py` → `tools/generator.{Board,Shell}.Gen`。
本模块是等价入口，产物路径/文件名保持不变（`generated/Board/GEN` 8 个文件、
`generated/Shell/GEN` 2 个文件）——这些输出被 `host_build.py`、`config_view.py`、
`perf_mon.c`、`rte_sched.c` 等消费，路径不能改。

- Board 真源：`project/<项目>/config/board.yaml`（YAML；旧中间 JSON 不再落盘，
  没有消费方）；
- Shell 真源：`project/<项目>/app/config/Shell/Shell.json`。

构建期 CMake 分两条命令调用（一条只生成 Board、一条只生成 Shell），所以两个
入口参数都允许为 `None`，表示本次不生成该类配置。
"""

import json

import yaml

from .board import Gen_Files
from .shell_cfg import Gen_Shell

__all__ = ["generate", "load_source"]


def load_source(path):
	"""读 YAML 或 JSON 真源（按后缀判断；YAML 是入库格式，JSON 兼容旧配置）。"""
	with open(path, encoding="utf-8") as stream:
		if str(path).lower().endswith((".yaml", ".yml")):
			return yaml.safe_load(stream)
		return json.load(stream)


def generate(board_yaml=None, shell_json=None, board_out_dir=None, shell_out_dir=None):
	"""生成 Board / Shell 配置，返回本次写出的文件路径列表。

	@param board_yaml    Board 真源路径（YAML/JSON），None 表示不生成
	@param shell_json    Shell 真源路径（JSON/YAML），None 表示不生成
	@param board_out_dir Board 产物目录（构建期 `generated/Board/GEN`）
	@param shell_out_dir Shell 产物目录（构建期 `generated/Shell/GEN`）
	"""
	written = []

	if board_yaml is not None:
		if board_out_dir is None:
			raise ValueError("generate: 生成 Board 必须提供 board_out_dir")
		written += Gen_Files(load_source(board_yaml), str(board_out_dir))

	if shell_json is not None:
		if shell_out_dir is None:
			raise ValueError("generate: 生成 Shell 必须提供 shell_out_dir")
		written += Gen_Shell(load_source(shell_json), str(shell_out_dir))

	return written
