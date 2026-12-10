# -*- coding: utf-8 -*-
"""CanIf 配置同步：过渡期桥，实际渲染已交给 tools/new_config_tool。

## 为什么变成薄桥

CanIf 的 RX/TX 表已迁到 `config/canif.yaml`，由
`tools/new_config_tool/tool.py canif-generate` 渲染并注入
`CanIf_Cfg.c/h` 的两个 `@generated` 区块。

旧的"跑 as 生成器 + 从 GEN/ 收集"路径依赖 `can1.dbc`（不在库），
无法重跑；本脚本改为转调新工具，先校验（含跨层 HTH 断言）再写入。

@note 切回旧路径不要改本文件；删除 canif.yaml 并 checkout 历史版本即可。
"""

import os as _os
import sys as _sys

_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
	_sys.path.insert(0, _ROOT)

import subprocess  # noqa: E402

TOOL = _os.path.join(_ROOT, "tools", "new_config_tool", "tool.py")


def _run(args):
	return subprocess.run([_sys.executable, TOOL] + args, cwd=_ROOT,
	                      capture_output=True, text=True, errors="replace")


def main():
	result = _run(["canif-check"])
	if result.returncode != 0:
		_sys.stderr.write(result.stdout + result.stderr)
		return result.returncode

	result = _run(["canif-generate", "--write"])
	_sys.stdout.write(result.stdout + result.stderr)
	return result.returncode


if __name__ == "__main__":
	_sys.exit(main())
