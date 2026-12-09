# -*- coding: utf-8 -*-
"""用 J-Link 烧写 CVM0146（SWD）——不依赖 IAR 的兜底路径。

## 为什么有它

`flash.py` 走 IAR CSpyBat，需要本机装 IAR 与器件包。没装 IAR 的机器上，
只要有 J-Link 就能烧：J-Link 的器件库里已包含 CVM0146 的 Flash 算法，
用 S-record 直接下载即可。

两条路径的差别只在"谁来驱动 Flash 算法"：CSpyBat 用 IAR 的器件描述，
J-Link 用自己的器件库。烧写的地址与镜像完全相同。

## 用法

	python tools/flash/jlink_flash.py --image App --run
	python tools/flash/jlink_flash.py --image App --boot --run   # 先烧 Boot 再烧 App
	python tools/flash/jlink_flash.py --image Boot --run
	python tools/flash/jlink_flash.py --image App --dry-run      # 只打印命令脚本

@note 镜像用 `.s19` 而不是 `.exe`：J-Link Commander 对无扩展名约定的 ELF
      认不出来（报 "File is of unknown / unsupported format"），S-record 稳定。
@note 烧完默认复位并运行；`--no-run` 停在 halted，便于接调试器。

@author binbina
"""

import argparse
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))

from tools.common.jlink import find as find_jlink  # noqa: E402
from tools.common.project import firmware  # noqa: E402

DEVICE = "CVM0146"
SPEED = 4000


def commander_script(images, run):
	"""拼 J-Link Commander 的命令脚本。"""
	lines = ["connect", "r", "h"]
	for path in images:
		lines.append("loadfile " + path.replace("\\", "/"))
	lines.append("r")
	if run:
		lines.append("g")
	lines.append("exit")
	return "\n".join(lines) + "\n"


def main():
	ap = argparse.ArgumentParser(description="J-Link 烧写（SWD）")
	ap.add_argument("--image", choices=("App", "AppB", "Boot"), default="App")
	ap.add_argument("--boot", action="store_true", help="先烧 Boot（0x0）再烧镜像")
	ap.add_argument("--no-run", action="store_true", help="烧完不复位运行")
	ap.add_argument("--run", action="store_true",
	                help="烧完复位运行（默认行为，保留与 flash.py 的参数一致）")
	ap.add_argument("--speed", type=int, default=SPEED, help="SWD 时钟 kHz（默认 4000）")
	ap.add_argument("--device", default=DEVICE)
	ap.add_argument("--dry-run", action="store_true")
	a = ap.parse_args()

	jlink = find_jlink()
	if not jlink:
		raise SystemExit("找不到 JLink.exe；设置 JLINK_EXE 或安装 SEGGER J-Link")

	images = []
	if a.boot:
		images.append(firmware("Boot", "Boot.s19"))
	images.append(firmware(a.image, a.image + ".s19"))
	for path in images:
		if not os.path.isfile(path):
			raise SystemExit("找不到镜像：%s（先跑 build.bat）" % path)

	script_text = commander_script(images, not a.no_run)
	fd, script = tempfile.mkstemp(prefix="jlink_", suffix=".txt")
	with os.fdopen(fd, "w", encoding="ascii") as stream:
		stream.write(script_text)

	cmd = [jlink, "-NoGui", "1", "-device", a.device, "-if", "SWD",
	       "-speed", str(a.speed), "-autoconnect", "1", "-CommandFile", script]
	if a.dry_run:
		print("; ".join(cmd))
		print(script_text)
		os.remove(script)
		return 0

	print("+ " + " ".join(cmd))
	result = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
	tail = "\n".join((result.stdout or "").splitlines()[-8:])
	print(tail)

	bad = [word for word in ("Error", "unsupported", "Could not")
	       if word in (result.stdout or "")]
	if not bad and "Flash download" in (result.stdout or ""):
		print("[PASS] 烧写完成：%s" % ", ".join(os.path.basename(p) for p in images))
		os.remove(script)
		return 0
	print("[FAIL] 烧写未确认成功（rc=%d）" % result.returncode)
	os.remove(script)
	return 1


if __name__ == "__main__":
	sys.exit(main())
