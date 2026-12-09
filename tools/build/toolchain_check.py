#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    toolchain_check.py
@brief   构建链自检：python / cmake / ninja / arm-none-eabi-gcc 四件套是否就绪

@details 只回答一个问题：这台机器现在能不能构建固件。
         不构建、不改任何文件；缺失或版本过低时给出可操作的修复提示。

@author  binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import os
import re
import shutil
import subprocess
import sys

TOOLCHAIN_DIR = os.environ.get("ARMGCC", r"C:\app\GCC\10.3.1")
MIN_PYTHON = (3, 12)
MIN_CMAKE = (3, 20)


def _run(cmd):
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=30,
                             stdin=subprocess.DEVNULL)
        return (out.stdout or "") + (out.stderr or "")
    except Exception as exc:  # noqa: BLE001 - 自检脚本要把原因原样报出来
        return "调用失败：%s" % exc


def _version(text, pattern):
    m = re.search(pattern, text)
    return tuple(int(x) for x in m.groups()) if m else None


def main():
    ap = argparse.ArgumentParser(description="检查构建链四件套")
    ap.add_argument("--quiet", action="store_true", help="只输出失败项")
    args = ap.parse_args()

    rows, bad = [], []

    py = sys.version_info[:2]
    ok = py >= MIN_PYTHON
    rows.append(("python", ".".join(map(str, py)), ok,
                 "需要 >= %d.%d" % MIN_PYTHON))
    if not ok:
        bad.append("python")

    cmake = shutil.which("cmake")
    if cmake:
        ver = _version(_run([cmake, "--version"]), r"cmake version (\d+)\.(\d+)")
        ok = ver is not None and ver >= MIN_CMAKE
        rows.append(("cmake", ".".join(map(str, ver)) if ver else "未知", ok,
                     "需要 >= %d.%d" % MIN_CMAKE))
    else:
        rows.append(("cmake", "未找到", False, "安装 CMake 并加入 PATH"))
    if not rows[-1][2]:
        bad.append("cmake")

    ninja = shutil.which("ninja")
    if ninja:
        rows.append(("ninja", _run([ninja, "--version"]).strip() or "未知", True, ""))
    else:
        rows.append(("ninja", "未找到", False, "安装 Ninja 并加入 PATH"))
        bad.append("ninja")

    gcc = os.path.join(TOOLCHAIN_DIR, "bin", "arm-none-eabi-gcc.exe")
    if not os.path.isfile(gcc):
        gcc = shutil.which("arm-none-eabi-gcc") or ""
    if gcc:
        ver = _version(_run([gcc, "--version"]), r"(\d+)\.(\d+)\.(\d+)")
        rows.append(("arm-none-eabi-gcc", ".".join(map(str, ver)) if ver else "未知",
                     True, gcc))
    else:
        rows.append(("arm-none-eabi-gcc", "未找到", False,
                     "设置 ARMGCC 指向工具链根目录，或把 bin 加入 PATH"))
        bad.append("arm-none-eabi-gcc")

    for name, ver, ok, hint in rows:
        if args.quiet and ok:
            continue
        print("  [%s] %-18s %-12s %s" % ("OK" if ok else "!!", name, ver, hint))

    if bad:
        print("\n构建链不完整：%s" % "、".join(bad))
        return 1
    if not args.quiet:
        print("\n构建链就绪。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
