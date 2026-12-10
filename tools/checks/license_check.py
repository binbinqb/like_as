# -*- coding: utf-8 -*-
"""许可边界断言：防止新增 AS 派生代码，并确认许可声明文件在位。

## 为什么需要它

上游 AS 是 GPLv3 + 商业双许可，本仓库正在把 AS 派生代码替换为自有实现。
这个检查做两件事：

1. `src/` 与 `tools/generator/` 里**不允许出现清单之外的 AS 版权头**
   （清单 = `tools/checks/as_legacy_allowlist.txt`，是待删除对象的账本）；
2. 根 `LICENSE`（MIT）与 `THIRD_PARTY_NOTICES.md` 必须存在。

## 用法

    python tools/checks/license_check.py            # 检查（回归用例）
    python tools/checks/license_check.py --update   # 替换/删除 AS 文件后刷新清单

删除一个 AS 模块时，与代码提交一起跑 `--update` 并更新第三方声明。
"""

import argparse
import os
import sys

_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ALLOWLIST = os.path.join(_ROOT, "tools", "checks", "as_legacy_allowlist.txt")
AS_MARKERS = ("SSAS - Simple Smart Automotive Software", "Parai Wang")

SCAN_ROOTS = [
	(os.path.join(_ROOT, "src"), (".c", ".h")),
	(os.path.join(_ROOT, "tools", "generator"), (".py",)),
]


def scan():
	found = {}
	for root, suffixes in SCAN_ROOTS:
		for current, _dirs, files in os.walk(root):
			for name in files:
				if not name.endswith(suffixes):
					continue
				path = os.path.join(current, name)
				try:
					with open(path, encoding="utf-8", errors="replace") as stream:
						text = stream.read()
				except OSError:
					continue
				if any(marker in text for marker in AS_MARKERS):
					found[os.path.relpath(path, _ROOT).replace("\\", "/")] = True
	return found


def read_allowlist():
	if not os.path.isfile(ALLOWLIST):
		return set()
	with open(ALLOWLIST, encoding="utf-8") as stream:
		return set(line.strip() for line in stream if line.strip())


def write_allowlist(found):
	with open(ALLOWLIST, "w", encoding="utf-8", newline="\n") as stream:
		for path in sorted(found):
			stream.write(path + "\n")
	print("allowlist: %d 个 AS 派生文件 -> %s"
	      % (len(found), os.path.relpath(ALLOWLIST, _ROOT)))


def check():
	failures = 0

	license_path = os.path.join(_ROOT, "LICENSE")
	notices_path = os.path.join(_ROOT, "THIRD_PARTY_NOTICES.md")
	license_ok = False
	if os.path.isfile(license_path):
		with open(license_path, encoding="utf-8") as stream:
			license_ok = "MIT License" in stream.read()
	if license_ok:
		print("  [PASS] L1 LICENSE 存在且为 MIT")
	else:
		failures += 1
		print("  [FAIL] L1 缺少 MIT LICENSE")
	if os.path.isfile(notices_path):
		print("  [PASS] L2 第三方声明存在")
	else:
		failures += 1
		print("  [FAIL] L2 缺少 THIRD_PARTY_NOTICES.md")

	found = scan()
	allowed = read_allowlist()
	new_files = sorted(set(found) - allowed)
	stale = sorted(allowed - set(found))
	if new_files:
		failures += 1
		print("  [FAIL] L3 新增 AS 派生文件（禁止新增依赖）：")
		for path in new_files[:10]:
			print("         " + path)
	else:
		print("  [PASS] L3 无新增 AS 派生文件（现有 %d 个在清单内）" % len(found))
	if stale:
		print("  [WARN] L4 清单中 %d 个文件已不存在（删改后请跑 --update）" % len(stale))

	print("-- 3 项断言，%d 项失败" % failures)
	return 0 if failures == 0 else 1


def main(argv=None):
	parser = argparse.ArgumentParser(description="许可边界断言")
	parser.add_argument("--update", action="store_true", help="刷新 AS 派生文件清单")
	args = parser.parse_args(argv)
	if args.update:
		write_allowlist(scan())
		return 0
	return check()


if __name__ == "__main__":
	sys.exit(main())
