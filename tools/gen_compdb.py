#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""生成 compile_commands.json，给 clangd / VSCode C++ 插件做全工程索引。

为什么需要它：
	本工程按 as-master 的 AC 分层组织 —— `src/infras/mcal/Port/Port.c` 只声明
	`PortAc_PinInit()`，实现在 `src/platform/cvm0146/src/PortAc.c`。
	这是**链接期绑定**（`U` 找 `T`），语义上"跳转"本来就只能到声明，
	所以靠 IDE 的 F12 会让人以为"代码不全"。

	有了 compile_commands.json，clangd 会索引整个工程：
	  - **Find all references** 能列出定义处与所有调用点（这是真正好用的那个功能）
	  - 补全、类型检查、宏展开都准确（包括 USE_PORT 这类平台宏）
	  - 悬停能看到宏展开后的真实代码

做法：
	CMake 在配置时已经为每个构建树写出 `compile_commands.json`
	（`CMAKE_EXPORT_COMPILE_COMMANDS ON`）。这里只做三件事：按 `--app` 跑一次
	配置生成、读出那份数据库、去重后写到 `--out`。

用法：
	python tools/gen_compdb.py              # 生成到仓库根
	python tools/gen_compdb.py --app=Boot
	python tools/gen_compdb.py --out d.json

	生成后 VSCode 里装 clangd 扩展即可；若报 "stdint.h not found"，
	见同目录 .clangd 里的 --query-driver 说明。

@author binbina
"""

import argparse
import json
import os
import subprocess
import sys

from gen_gate import FIRMWARE_BUILD_REL

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--app", default="App", choices=sorted(FIRMWARE_BUILD_REL))
	ap.add_argument("--out", default=os.path.join(ROOT, "compile_commands.json"))
	a = ap.parse_args()

	result = subprocess.run(
		[sys.executable, "-B", os.path.join(ROOT, "tools", "build_flash", "build_firmware.py"),
		 "--app=%s" % a.app, "--generate"], cwd=ROOT)
	if result.returncode:
		return result.returncode
	with open(os.path.join(ROOT, FIRMWARE_BUILD_REL[a.app], "compile_commands.json"), encoding="utf-8") as fh:
		entries = json.load(fh)
	if not entries:
		raise SystemExit("没解析到编译命令。先确认 `build.bat` 能正常构建。")

	# 去重（同一文件可能在多个构建树里出现）
	seen = {}
	for e in entries:
		seen[e["file"]] = e
	entries = sorted(seen.values(), key=lambda x: x["file"])

	with open(a.out, "w", encoding="utf-8") as fh:
		json.dump(entries, fh, ensure_ascii=False, indent=1)

	print("已生成 %s" % a.out)
	print("  条目 %d 个（去重后）" % len(entries))

	# 抽两条看看路径是否合理，便于排查
	for e in entries[:3]:
		print("  - %s" % os.path.relpath(e["file"], ROOT).replace("\\", "/"))


if __name__ == "__main__":
	sys.exit(main())
