"""Build CVM0146 firmware (App / AppB / Boot) with CMake and Ninja."""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

# 脚本在 tools/build_flash/ 下，公共模块（gen_gate 等）仍在 tools/。
TOOLS_DIR = Path(_ROOT) / "tools"
sys.path.insert(0, str(TOOLS_DIR))

from tools.config.gen_gate import FIRMWARE_BUILD_REL  # noqa: E402


ROOT = TOOLS_DIR.parent
PROJECT_DIR = ROOT / "project" / "cvm0146_evb"
# project.json 声明每个镜像属于哪个固件工程；每个工程只用一个 CMakeLists.txt。
PROJECT_TARGETS = json.loads((PROJECT_DIR / "project.json").read_text(encoding="utf-8"))["targets"]


def run(command):
    try:
        return subprocess.run(command, cwd=ROOT, check=False).returncode
    except FileNotFoundError:
        print(f"[ERROR] Command not found: {command[0]}", file=sys.stderr)
        return 2


def main():
    args = sys.argv[1:]
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False, add_help=False)
    parser.add_argument("--project", default="cvm0146_evb")
    parser.add_argument("--app")
    parser.add_argument("--lib")
    parser.add_argument("--os")
    selection, _ = parser.parse_known_args(args)
    if (selection.project != "cvm0146_evb" or (selection.app or "App") not in FIRMWARE_BUILD_REL
            or selection.lib is not None or selection.os is not None):
        # SCons 已随构建收敛移除：旧单库 / OS 目标不再提供。
        parser.error("只支持 --project=cvm0146_evb 与 --app=App|AppB|Boot")

    parser.add_argument("-h", "--help", action="help", help="show this help message and exit")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("-c", "--clean", action="store_true")
    action.add_argument("--generate", action="store_true")
    parser.add_argument("--gen", action="store_true", help="force communication configuration sync")
    parser.add_argument("--prod", action="store_true")
    parser.add_argument("--profile", choices=("default", "no-shell"), default="default")
    parser.add_argument("--verbose", "-v", action="store_true")
    parser.add_argument("-n", "--dry-run", action="store_true")
    parser.add_argument("-j", "--jobs", type=int)
    app = parser.parse_args(args)
    if app.jobs is not None and app.jobs < 1:
        parser.error("--jobs requires a positive number")

    image = app.app or "App"
    if image == "Boot" and app.profile != "default":
        parser.error("Boot has its own configuration; App profiles apply to App and AppB")

    build_dir = ROOT / FIRMWARE_BUILD_REL[image]
    fragment = ""
    if app.profile == "no-shell":
        build_dir = build_dir.with_name(f"{build_dir.name}-no-shell")
        fragment = PROJECT_DIR / "app" / "profiles" / "no-shell.conf"

    configure = [
        "cmake", "-S", str(PROJECT_DIR / PROJECT_TARGETS[image]), "-B", str(build_dir), "-G", "Ninja",
        f"-DLIKEAS_IMAGE={image}",
        f"-DLIKEAS_APP_CONFIG_FRAGMENT={fragment}",
        f"-DLIKEAS_BOOT_FORCE_UDS={'ON' if image == 'Boot' and os.environ.get('BOOT_FORCE_UDS') == '1' else 'OFF'}",
        f"-DPython3_EXECUTABLE={sys.executable}",
        f"-DTOOLCHAIN_DIR={os.environ.get('ARMGCC') or 'C:/app/GCC/10.3.1'}",
        f"-DLIKEAS_APP_PRODUCTION={'ON' if app.prod else 'OFF'}",
    ]
    rc = run(configure)
    if rc:
        return rc
    if app.gen and not (app.clean or app.dry_run):
        rc = run([sys.executable, "-B", str(ROOT / "tools/config.py"), "sync", "--force"])
        if rc:
            return rc

    build = ["cmake", "--build", str(build_dir)]
    if app.clean:
        build += ["--target", "clean"]
    elif app.generate:
        build += ["--target", "firmware_configuration"]
    if app.jobs:
        build += ["--parallel", str(app.jobs)]
    if app.verbose:
        build += ["--verbose"]
    if app.dry_run:
        build += ["--", "-n"]
    return run(build)


if __name__ == "__main__":
    sys.exit(main())
