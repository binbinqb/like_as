"""Build CVM0146 firmware (App / AppB / Boot) with CMake and Ninja."""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import os
import subprocess
import sys

from tools.common.project import build_dir, image_project, load  # noqa: E402

ROOT = _ROOT


def run(command, cwd=ROOT):
    try:
        return subprocess.run(command, cwd=cwd, check=False).returncode
    except FileNotFoundError:
        print(f"[ERROR] Command not found: {command[0]}", file=sys.stderr)
        return 2


def preset_name(contract, image, profile):
    """镜像 + profile → configure preset 名（与各工程 CMakePresets.json 同名）。"""
    base = {"App": "app_a", "AppB": "app_b"}.get(image, "boot")
    if not profile:
        return base
    return base + contract["profiles"][profile]["buildDirSuffix"]


def main():
    args = sys.argv[1:]
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False, add_help=False)
    parser.add_argument("--project", default=None)
    parser.add_argument("--app")
    parser.add_argument("--lib")
    parser.add_argument("--os")
    selection, _ = parser.parse_known_args(args)
    # 镜像、构建目录、profile 只有一个来源：project/<name>/project.json
    contract = load(selection.project)
    images = contract["images"]
    profiles = sorted(contract.get("profiles") or {})
    if selection.lib is not None or selection.os is not None:
        # SCons 已随构建收敛移除：旧单库 / OS 目标不再提供。
        parser.error("只支持 --app=App|AppB|Boot")

    parser.add_argument("-h", "--help", action="help", help="show this help message and exit")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("-c", "--clean", action="store_true")
    action.add_argument("--generate", action="store_true")
    parser.add_argument("--gen", action="store_true", help="force communication configuration sync")
    parser.add_argument("--prod", action="store_true")
    parser.add_argument("--reproducible", action="store_true",
                        help="固定 __DATE__/__TIME__（SOURCE_DATE_EPOCH），用于四镜像 payload 复现")
    parser.add_argument("--source-date-epoch", type=int, default=0,
                        help="配合 --reproducible 使用的秒级时间戳，默认 0")
    parser.add_argument("--profile", choices=["default"] + profiles, default="default")
    parser.add_argument("--flash", action="store_true",
                        help="构建成功后用 J-Link 烧写并复位运行")
    parser.add_argument("--flash-boot", action="store_true",
                        help="烧写时先烧 Boot（首次部署或改过 Boot 时用），隐含 --flash")
    parser.add_argument("--verbose", "-v", action="store_true")
    parser.add_argument("-n", "--dry-run", action="store_true")
    parser.add_argument("-j", "--jobs", type=int)
    app = parser.parse_args(args)
    if app.jobs is not None and app.jobs < 1:
        parser.error("--jobs requires a positive number")

    if app.reproducible:
        # GCC 用 SOURCE_DATE_EPOCH 固定 __DATE__/__TIME__；不设置时保持真实构建时间。
        os.environ["SOURCE_DATE_EPOCH"] = str(app.source_date_epoch)
        print("[reproducible] SOURCE_DATE_EPOCH=%d" % app.source_date_epoch)
    # 环境变量 Ninja 看不见：只改它，对象不会被判定失效。所以同一组值再作为
    # CMake cache 变量送进 configure，由 cmake/likeas_image.cmake 变成编译宏，
    # 落在 ninja 命令行的 DEFINES 上；模式或 epoch 一变就会重编（Codex F-05）。
    # 非可复现时固定传 0，避免残留上一次的 epoch 影响指纹。
    fingerprint_epoch = app.source_date_epoch if app.reproducible else 0

    image = app.app or "App"
    if image not in images:
        parser.error("未知镜像 %s；可选：%s" % (image, ", ".join(sorted(images))))
    profile = None if app.profile == "default" else app.profile
    if profile and image not in contract["profiles"][profile]["images"]:
        parser.error("%s 不适用于镜像 %s；该 profile 支持：%s" % (
            profile, image, ", ".join(contract["profiles"][profile]["images"])))

    source = image_project(image, selection.project)
    directory = build_dir(image, profile, selection.project)

    # 配置一律走 preset：工具链、构建目录、Kconfig 输入都由它带出，
    # 命令行只补与本次调用相关的开关。
    configure = [
        "cmake", "--preset", preset_name(contract, image, profile),
        f"-DPython3_EXECUTABLE={sys.executable}",
        f"-DLIKEAS_APP_PRODUCTION={'ON' if app.prod else 'OFF'}",
        f"-DLIKEAS_REPRODUCIBLE={'ON' if app.reproducible else 'OFF'}",
        f"-DLIKEAS_SOURCE_DATE_EPOCH={fingerprint_epoch}",
        f"-DLIKEAS_BOOT_FORCE_UDS={'ON' if image == 'Boot' and os.environ.get('BOOT_FORCE_UDS') == '1' else 'OFF'}",
    ]
    rc = run(configure, cwd=source)
    if rc:
        return rc

    if app.gen and not (app.clean or app.dry_run):
        rc = run([sys.executable, "-B",
                  os.path.join(ROOT, "tools", "config", "config.py"), "sync", "--force"])
        if rc:
            return rc

    build = ["cmake", "--build", directory]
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
    rc = run(build)
    if rc or app.dry_run:
        return rc

    # 烧写是独立的显式动作：只有给了 --flash / --flash-boot 才碰板子。
    if app.flash or app.flash_boot:
        flash = [sys.executable, "-B",
                 os.path.join(ROOT, "tools", "flash", "jlink_flash.py"),
                 "--image", image, "--run"]
        if app.flash_boot:
            flash.append("--boot")
        return run(flash)
    return rc


if __name__ == "__main__":
    sys.exit(main())
