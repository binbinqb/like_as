# -*- coding: utf-8 -*-
"""CAN 层配置同步：过渡期桥，实际生成已交给 tools/new_config_tool。

## 为什么变成薄桥

CAN 层配置（通道 / 邮箱 / HTH）的真源已迁到 `config/can.yaml`，由
`tools/new_config_tool/tool.py generate` 渲染 `Can_Cfg.c`。旧的
"从 Can.json 注入 @generated 区块" 路径不再使用（旧 JSON 已随 P6a-2 删除）：
`Can_Cfg.c` 现在是整文件生成物，不再是"手写文件里挖几个区块"。

本脚本保留原命令行入口（`config.py sync` 的第 2 步会调它），只负责转调，
避免两套渲染器同时存在。旧实现见 git 历史（提交 `e76bd3c` 之前）。

@note 切回旧路径不要改本文件；把 can.yaml 删除并 checkout 上一版 sync_can.py 即可。
"""

import os as _os
import sys as _sys

_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
	_sys.path.insert(0, _ROOT)

import subprocess  # noqa: E402

from tools.common.project import project_dir  # noqa: E402

TOOL = _os.path.join(_ROOT, "tools", "new_config_tool", "tool.py")
TARGET = _os.path.join(project_dir(), "config", "Can_Cfg.c")


def main():
	result = subprocess.run(
		[_sys.executable, TOOL, "check"],
		cwd=_ROOT, capture_output=True, text=True, errors="replace")
	if result.returncode != 0:
		_sys.stderr.write(result.stdout + result.stderr)
		return result.returncode

	result = subprocess.run(
		[_sys.executable, TOOL, "generate", "--out", TARGET],
		cwd=_ROOT, capture_output=True, text=True, errors="replace")
	_sys.stdout.write(result.stdout + result.stderr)
	return result.returncode


if __name__ == "__main__":
	_sys.exit(main())
