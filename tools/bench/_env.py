# -*- coding: utf-8 -*-
"""台架公共环境：定位 J-Link、烧写入口与固件产物。

台架脚本都在 `tools/bench/` 下，需要的位置只有三类，集中在这里，避免每个脚本
各写一份机器路径：

- **J-Link**：交给 `tools.common.jlink.find()`（环境变量 → SEGGER 默认位置 →
  `C:\\app\\Jlink\\<版本>`），台架与烧写共用同一套解析；
- **烧写入口**：`tools/flash/jlink_flash.py`（J-Link，无需 IAR）；
- **固件产物**：交给 `tools.common.project.firmware()`，不在台架脚本里拼路径。

@author binbina
"""

import os

from tools.common.jlink import find as _find_jlink

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def jlink():
	"""返回可用的 JLink.exe；找不到返回 None（调用方负责给出可读错误）。"""
	return _find_jlink()


def flash_script():
	"""烧写入口的绝对路径。"""
	return os.path.join(ROOT, "tools", "flash", "jlink_flash.py")


def firmware(image, filename):
	"""固件产物的绝对路径（镜像 → 构建目录 → firmware/）。"""
	from tools.common.project import firmware as resolve

	return resolve(image, filename)
