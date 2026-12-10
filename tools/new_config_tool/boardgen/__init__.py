# -*- coding: utf-8 -*-
"""构建期 Board / Shell 配置生成（自研实现）。

替代旧 `tools/new_config_tool` 之前的 Board/Shell 生成器目录（AS 派生）这条构建期依赖：

- 自有代码（`board.py` / `iohwab.py` / `bcm_rte.py` / `can_util.py`）从旧目录
  搬移，生成逻辑不动，只改 import；
- AS 派生的 `helper.py` / `Shell.py` 不复制，按旧产物的可观察行为重写在
  `helpers.py` / `shell_cfg.py`；
- 构建期入口仍是 `tools/build/generate_config.py`，产物路径/文件名不变。

入口：`generate.generate(board_yaml, shell_json, board_out_dir, shell_out_dir)`。
"""

from .generate import generate

__all__ = ["generate"]
