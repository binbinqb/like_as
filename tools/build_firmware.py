"""Route the default CVM0146 App to CMake and legacy targets to SCons."""

import argparse
import os
from pathlib import Path
import subprocess
import sys

from gen_gate import APP_BUILD_REL


ROOT = Path(__file__).resolve().parents[1]
APP_SOURCE = ROOT / "project" / "cvm0146_evb_cmake"
APP_BUILD = ROOT / APP_BUILD_REL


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
    if (selection.project != "cvm0146_evb" or selection.app not in (None, "App")
            or selection.lib is not None or selection.os is not None):
        return run([sys.executable, "-m", "SCons", "--cpl=CM4GCC", *args])

    parser.add_argument("-h", "--help", action="help", help="show this help message and exit")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("-c", "--clean", action="store_true")
    action.add_argument("--generate", action="store_true")
    parser.add_argument("--gen", action="store_true", help="force communication configuration sync")
    parser.add_argument("--prod", action="store_true")
    parser.add_argument("--verbose", "-v", action="store_true")
    parser.add_argument("-n", "--dry-run", action="store_true")
    parser.add_argument("-j", "--jobs", type=int)
    app = parser.parse_args(args)
    if app.jobs is not None and app.jobs < 1:
        parser.error("--jobs requires a positive number")

    configure = [
        "cmake", "-S", str(APP_SOURCE), "-B", str(APP_BUILD), "-G", "Ninja",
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

    build = ["cmake", "--build", str(APP_BUILD)]
    if app.clean:
        build += ["--target", "clean"]
    elif app.generate:
        build += ["--target", "app_configuration"]
    if app.jobs:
        build += ["--parallel", str(app.jobs)]
    if app.verbose:
        build += ["--verbose"]
    if app.dry_run:
        build += ["--", "-n"]
    return run(build)


if __name__ == "__main__":
    sys.exit(main())
