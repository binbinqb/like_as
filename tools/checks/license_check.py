# -*- coding: utf-8 -*-
"""许可边界断言：防止新增 AS 派生代码，并确认许可声明文件在位。

## 为什么需要它

上游 AS 是 GPLv3 + 商业双许可，本仓库正在把 AS 派生代码替换为自有实现。
这个检查做两件事：

1. `src/` 与项目配置目录（`project/*/config`、`project/*/app|boot/config`）里
   **不允许出现清单之外的 AS 版权头**（清单 = `tools/checks/as_legacy_allowlist.txt`，
   是待删除对象的账本；P4-3 删除旧生成器目录后应只剩空文件）；
2. 根 `LICENSE`（MIT）与 `THIRD_PARTY_NOTICES.md` 必须存在。

## 用法

    python tools/checks/license_check.py                 # 检查（仓库账本）
    python tools/checks/license_check.py --self-test     # 证伪用例 + 仓库账本（回归用例）
    python tools/checks/license_check.py --update        # 替换/删除 AS 文件后刷新清单

`--self-test` 是"审计无证伪"的补课：在临时目录里放一个带 AS 标记的 `.c`
与一个干净 `.c/.h`，断言扫描能命中脏文件、不误报干净文件；如果扫描器被改坏
（恒返回空 / 恒返回全部），自检必须变红。自检通过后继续跑仓库账本，所以回归
用例用的就是它——证伪与真实检查都不会漏。

删除一个 AS 模块时，与代码提交一起跑 `--update` 并更新第三方声明。
"""

import argparse
import os
import sys
import tempfile

_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ALLOWLIST = os.path.join(_ROOT, "tools", "checks", "as_legacy_allowlist.txt")
AS_MARKERS = ("SSAS - Simple Smart Automotive Software", "Parai Wang")

#: 自检构造的样本：脏文件必须命中，干净文件必须沉默
DIRTY_SAMPLE = (
    "/*\n * SSAS - Simple Smart Automotive Software\n * Copyright (C) 2021 Parai Wang\n */\n"
    "static int DirtySample;\n"
)
CLEAN_SAMPLE = "/* like_as 自有实现：不含上游版权头 */\nstatic int CleanSample;\n"


def _project_config_dirs():
    """列出所有项目配置目录（AS 派生配置文件曾出现在 config/ 与 app|boot/config/）。"""
    projects = os.path.join(_ROOT, "project")
    out = []
    if not os.path.isdir(projects):
        return out
    for name in sorted(os.listdir(projects)):
        base = os.path.join(projects, name)
        if not os.path.isdir(base):
            continue
        for sub in ("config", os.path.join("app", "config"), os.path.join("boot", "config")):
            path = os.path.join(base, sub)
            if os.path.isdir(path):
                out.append((path, (".c", ".h")))
    return out


def scan_roots():
    """扫描范围：src/ + 各项目配置目录。"""
    return [(os.path.join(_ROOT, "src"), (".c", ".h"))] + _project_config_dirs()


def scan(roots=None, base=None):
    """扫描 `(根目录, 后缀)` 列表，返回命中 AS 标记的路径字典。

    `roots` 缺省为仓库扫描范围；自检用临时目录显式传入，避免为了"可测"
    把仓库路径写死进扫描实现。`base` 是输出相对路径的基准（缺省仓库根，
    与 `as_legacy_allowlist.txt` 的记账口径一致）。
    """
    anchor = _ROOT if base is None else base
    found = {}
    for root, suffixes in (scan_roots() if roots is None else roots):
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
                    found[os.path.relpath(path, anchor).replace("\\", "/")] = True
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
    """仓库账本检查：LICENSE / 第三方声明 / 无新增 AS 派生文件。

    @return (断言数, 失败数)
    """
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

    return 3, failures


def self_test():
    """证伪用例：扫描器必须能命中脏样本、且不误报干净样本。

    断言顺序刻意让"恒绿"和"恒红"两种坏实现都过不了：
    - 恒返回空 → S1 失败；
    - 恒返回全部/不筛后缀 → S2 失败；
    - 命中集合不精确（如把 .h 也当命中）→ S3 失败。
    """
    print("== 许可边界断言（--self-test：证伪用例 + 仓库账本）==")

    with tempfile.TemporaryDirectory() as tmp:
        with open(os.path.join(tmp, "dirty.c"), "w", encoding="utf-8", newline="\n") as stream:
            stream.write(DIRTY_SAMPLE)
        with open(os.path.join(tmp, "clean.c"), "w", encoding="utf-8", newline="\n") as stream:
            stream.write(CLEAN_SAMPLE)
        with open(os.path.join(tmp, "clean.h"), "w", encoding="utf-8", newline="\n") as stream:
            stream.write(CLEAN_SAMPLE)
        found = scan([(tmp, (".c", ".h"))], base=tmp)

    cases = [
        ("S1 带 SSAS 标记的 .c 能命中", "dirty.c" in found),
        ("S2 干净 .c/.h 不误报", "clean.c" not in found and "clean.h" not in found),
        ("S3 命中集合精确（仅 dirty.c）", sorted(found) == ["dirty.c"]),
    ]
    failures = 0
    for what, ok in cases:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", what))
        if not ok:
            failures += 1

    total, repo_failures = check()
    failures += repo_failures
    total += len(cases)
    print("-- %d 项断言，%d 项失败" % (total, failures))
    return 0 if failures == 0 else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description="许可边界断言")
    parser.add_argument("--update", action="store_true", help="刷新 AS 派生文件清单")
    parser.add_argument("--self-test", action="store_true",
                        help="证伪用例（临时目录样本）+ 仓库账本，回归用例用这个")
    args = parser.parse_args(argv)
    if args.update:
        write_allowlist(scan())
        return 0
    if args.self_test:
        return self_test()
    total, failures = check()
    print("-- %d 项断言，%d 项失败" % (total, failures))
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
