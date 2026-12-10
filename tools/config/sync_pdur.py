# -*- coding: utf-8 -*-
"""PduR 配置同步：过渡期桥，实际渲染已交给 tools/new_config_tool。

## 为什么变成薄桥

PduR 的 50 条路由已迁到 `config/pduR.yaml`，由
`tools/new_config_tool/tool.py pdur-generate` 整文件渲染 `PduR_Cfg.c/h`。

旧的"跑 AS 生成器 + 从 GEN 收集 + 注入区块"路径依赖客户 DBC 与 `PduR.json`
（两者均已退役/删除：DBC 不入库、旧 JSON 随 P6a-2 删除），且引入了 AS 的
生成器代码（许可要求移除），现退役。

@note 切回旧路径不要改本文件；删除 pduR.yaml 并 checkout 历史版本即可。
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
	result = _run(["pdur-check"])
	if result.returncode != 0:
		_sys.stderr.write(result.stdout + result.stderr)
		return result.returncode
	result = _run(["pdur-generate", "--write"])
	_sys.stdout.write(result.stdout + result.stderr)
	return result.returncode


if __name__ == "__main__":
	_sys.exit(main())
