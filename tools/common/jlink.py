# -*- coding: utf-8 -*-
"""J-Link 可执行文件的探测。

台架脚本与烧写脚本都需要 JLink.exe，但机器上的安装位置并不统一。这里按优先级
解析：环境变量 `JLINK_EXE` → SEGGER 默认安装位置 → `C:\\app\\Jlink\\<版本>\\`。

@author binbina
"""

import glob
import os

_DEFAULTS = (
	r"C:\Program Files\SEGGER\JLink\JLink.exe",
	r"C:\Program Files (x86)\SEGGER\JLink\JLink.exe",
)


def find():
	"""返回可用的 JLink.exe 路径；找不到返回 None。"""
	env = os.environ.get("JLINK_EXE")
	if env and os.path.isfile(env):
		return env
	for path in _DEFAULTS:
		if os.path.isfile(path):
			return path
	hits = sorted(glob.glob(os.path.join(r"C:\app\Jlink", "*", "JLink.exe")), reverse=True)
	return hits[0] if hits else None
