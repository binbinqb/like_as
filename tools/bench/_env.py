# -*- coding: utf-8 -*-
"""台架公共环境：定位 J-Link、烧写入口与固件产物。

台架脚本都在 `tools/bench/` 下，需要的位置只有三类，集中在这里，避免每个脚本
各写一份机器路径：

- **J-Link**：优先取环境变量 `JLINK_EXE`，其次 SEGGER 的默认安装位置，最后在
  `C:\\app\\Jlink` 下按版本号倒序找；
- **烧写入口**：固定为 `tools/flash/flash.py`；
- **固件产物**：交给 `tools.common.project.firmware()`，不在台架脚本里拼路径。

@author binbina
"""

import glob
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

_JLINK_CANDIDATES = (
	r"C:\Program Files\SEGGER\JLink\JLink.exe",
	r"C:\Program Files (x86)\SEGGER\JLink\JLink.exe",
)


def jlink():
	"""返回可用的 JLink.exe；找不到返回 None（调用方负责给出可读错误）。"""
	env = os.environ.get("JLINK_EXE")
	if env and os.path.isfile(env):
		return env
	for path in _JLINK_CANDIDATES:
		if os.path.isfile(path):
			return path
	hits = sorted(glob.glob(os.path.join(r"C:\app\Jlink", "*", "JLink.exe")), reverse=True)
	return hits[0] if hits else None


def flash_script():
	"""烧写入口的绝对路径。"""
	return os.path.join(ROOT, "tools", "flash", "flash.py")


def firmware(image, filename):
	"""固件产物的绝对路径（镜像 → 构建目录 → firmware/）。"""
	from tools.common.project import firmware as resolve

	return resolve(image, filename)
