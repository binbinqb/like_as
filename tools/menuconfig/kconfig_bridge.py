#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    kconfig_bridge.py
@brief   Kconfig 功能层桥接：菜单配置、.config 持久化、autoconf.h 与模块清单生成

@details 本脚本是功能选择的唯一入口，负责三件事：

          | 子命令 | 作用 | 产物 |
          |---|---|---|
          | `menuconfig` | 打开终端菜单编辑功能选择 | `.config` |
          | `generate` | 把 `.config` 翻译成 C 头与构建清单 | `autoconf.h`、`modules.env` |
          | `list` | 打印启用的模块名，供命令行核对 | 标准输出 |

          @section BRIDGE_WHY 为什么要桥接而不是直接用 Kconfig 的 autoconf
          Kconfig 原生生成的 `autoconf.h` 用 `CONFIG_*` 宏，而本项目 C 源码
          与生成器认的是 `USE_*`（如 `USE_PDUR`、`USE_CANSM`）。同时 SCons
          不读头文件，它需要一份模块清单来决定加载哪些 SConscript。
          因此这里做一次单向翻译：`.config`（真源）→ 两个派生产物。

          @section BRIDGE_SCOPE 当前范围
          第一阶段只做翻译与验证，不接入 SConscript。SCons 侧消费
          `modules.env` 将在下一阶段完成，届时可对比构建结果确认行为不变。

          @note 依赖 `kconfiglib` 与 `windows-curses`，须装到 build.bat
          使用的 Python312，装到 WorkBuddy 自带的 Python 无效。

@author  binbina
@version V1.0.0
"""

import argparse
import importlib.util
import os
import sys

import kconfiglib

# 脚本位于 tools/menuconfig/，回退三级才是仓库根。
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
KCONFIG_FILE = os.path.join(ROOT, "Kconfig")
CONFIG_FILE = os.path.join(ROOT, ".config")
BUILD_CONFIG_DIR = os.path.join(ROOT, "build", "config")

# MODULE_* 符号 → USE_* 宏的映射。只列出源码实际读取的宏，
# 避免生成无人使用的定义污染编译命令行。
USE_MACROS = {
    "MODULE_CAN": "USE_CAN",
    "MODULE_DIO": "USE_DIO",
    "MODULE_PORT": "USE_PORT",
    "MODULE_ADC": "USE_ADC",
    "MODULE_PWM": "USE_PWM",
    "MODULE_NVM": "USE_NVM",
    "MODULE_MEMENGINE": "USE_MEMENGINE",
    "MODULE_CANIF": "USE_CANIF",
    "MODULE_CANTP": "USE_CANTP",
    "MODULE_CANSM": "USE_CANSM",
    "MODULE_PDUR": "USE_PDUR",
    "MODULE_COM": "USE_COM",
    "MODULE_COMM": "USE_COMM",
    "MODULE_NM": "USE_NM",
    "MODULE_CANNM": "USE_CANNM",
    "MODULE_DET": "USE_DET",
    "MODULE_ECUM": "USE_ECUM",
    "MODULE_STDTIMER": "USE_STDTIMER",
    "MODULE_DCM": "USE_DCM",
    "MODULE_DEM": "USE_DEM",
    "MODULE_SHELL": "USE_SHELL",
}

# 符号命名约定决定它怎么翻译：
#   PLATFORM_*  选平台，转成 LIKEAS_PLATFORM
#   FEATURE_*   平台能力，转成 LIKEAS_FEATURES
#   MODULE_*    模块开关，转成 USE_* 宏
#   其余        模块内部选项，符号名即 C 宏名，原名透传给编译器
#
# 这条约定让新增模块的 Kconfig 不必改动本脚本：模块目录里声明什么，
# 构建侧就拿到什么宏。少了这一步，菜单里能点但编译器看不见，等于假开关。
_RESERVED_PREFIXES = ("PLATFORM_", "FEATURE_", "MODULE_")

# kconfiglib 内部符号，不是用户声明的配置项。
_KCONFIG_INTERNAL = ("MODULES",)

FEATURE_SYMBOLS = (
    "FEATURE_CAN",
    "FEATURE_GPIO",
    "FEATURE_ADC_PWM",
    "FEATURE_IO",
    "FEATURE_TIMER",
    "FEATURE_STORAGE",
    "FEATURE_FLASH",
    "FEATURE_UPDATE",
)

PLATFORM_SYMBOLS = ("PLATFORM_CVM0146",)


def _load_kconfig(config_file=None):
    """加载 Kconfig 并读取 .config；缺文件时回退到默认值。

    `source` 的相对路径以 srctree 为基准，所以必须先把 srctree 指到仓库根，
    否则模块目录下的 Kconfig 找不到。kconfiglib 在未设置时退回 CWD，
    从别处调用本脚本就会解析失败。
    """
    os.environ["srctree"] = ROOT
    kconf = kconfiglib.Kconfig(KCONFIG_FILE)
    if config_file is None and os.path.isfile(CONFIG_FILE):
        config_file = CONFIG_FILE
    if config_file is not None:
        kconf.load_config(config_file, replace=False)
    return kconf


def _enabled(kconf, symbol):
    """符号是否启用，未定义的符号视为关闭。"""
    sym = kconf.syms.get(symbol)
    return sym is not None and sym.str_value == "y"


def _passthrough_symbols(kconf):
    """收集模块内部选项，按命名约定自动发现，不需要手工清单。

    @return 已启用的符号名列表，符号名同时就是 C 宏名。

    @note 只取 str_value == "y" 的 bool。tristate 的 m 与 n 都不生成宏，
          因为嵌入式单体内核没有"模块可插拔"这一层。
    """
    names = []
    for name, sym in kconf.syms.items():
        if name.startswith("$") or name in _KCONFIG_INTERNAL:
            continue
        if name.startswith(_RESERVED_PREFIXES):
            continue
        if sym.str_value == "y":
            names.append(name)
    return sorted(names)


def cmd_menuconfig(args):
    """打开 Kconfiglib 的终端菜单。

    @note menuconfig.py 是 kconfiglib 包外的独立脚本，没进包命名空间，
          必须按文件路径动态加载，不能 `from kconfiglib import menuconfig`。
    """
    menuconfig_py = os.path.join(os.path.dirname(kconfiglib.__file__), "menuconfig.py")
    spec = importlib.util.spec_from_file_location("kconfiglib_menuconfig", menuconfig_py)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)

    kconf = _load_kconfig()
    module.menuconfig(kconf)
    return 0


def cmd_generate(args):
    """把 .config 翻译成 autoconf.h 与 modules.env。"""
    kconf = _load_kconfig(args.config)
    os.makedirs(args.output_dir, exist_ok=True)
    autoconf_file = os.path.join(args.output_dir, "autoconf.h")
    modules_env_file = os.path.join(args.output_dir, "modules.env")

    platforms = [name for name in PLATFORM_SYMBOLS if _enabled(kconf, name)]
    if len(platforms) != 1:
        print("[ERROR] 必须且只能选中一个平台，当前：%s" % (platforms or "无"))
        return 3

    features = [name[len("FEATURE_"):].lower() for name in FEATURE_SYMBOLS if _enabled(kconf, name)]
    modules = [name[len("MODULE_"):] for name in USE_MACROS if _enabled(kconf, name)]
    defines = _passthrough_symbols(kconf)

    with open(autoconf_file, "w", encoding="utf-8", newline="\n") as f:
        f.write("/* Generated by tools/menuconfig/kconfig_bridge.py from .config. Do not edit. */\n")
        f.write("#ifndef LIKEAS_AUTOCONF_H\n#define LIKEAS_AUTOCONF_H\n\n")
        for symbol, macro in USE_MACROS.items():
            if _enabled(kconf, symbol):
                f.write("#define %s 1\n" % macro)
        if defines:
            f.write("\n/* Module-internal options, symbol name is the macro name. */\n")
            for name in defines:
                f.write("#define %s 1\n" % name)
        f.write("\n#endif /* LIKEAS_AUTOCONF_H */\n")

    with open(modules_env_file, "w", encoding="utf-8", newline="\n") as f:
        f.write("# Generated by tools/menuconfig/kconfig_bridge.py from .config. Do not edit.\n")
        f.write("LIKEAS_PLATFORM=%s\n" % platforms[0][len("PLATFORM_"):].lower())
        f.write("LIKEAS_FEATURES=%s\n" % ",".join(features))
        f.write("LIKEAS_MODULES=%s\n" % ",".join(modules))
        f.write("LIKEAS_DEFINES=%s\n" % ",".join(defines))

    print("[GEN] %s (%d macros, %d extra defines)" % (autoconf_file, len(modules), len(defines)))
    print("[GEN] %s" % modules_env_file)
    return 0


def cmd_list(args):
    """打印启用的功能与模块，供命令行核对。"""
    kconf = _load_kconfig()
    platforms = [name for name in PLATFORM_SYMBOLS if _enabled(kconf, name)]
    print("platform: %s" % ",".join(platforms) or "none")
    print("features: %s" % ",".join(
        name[len("FEATURE_"):].lower() for name in FEATURE_SYMBOLS if _enabled(kconf, name)
    ))
    print("modules:  %s" % ",".join(
        name[len("MODULE_"):] for name in USE_MACROS if _enabled(kconf, name)
    ))
    return 0


def main():
    parser = argparse.ArgumentParser(description="Kconfig feature bridge for like_as")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("menuconfig", help="edit feature selection in a terminal menu")
    gen = sub.add_parser("generate", help="generate autoconf.h and modules.env")
    gen.add_argument("--config", help="input config file (defaults to the repository .config)")
    gen.add_argument("--output-dir", default=BUILD_CONFIG_DIR, help="generated file directory")
    sub.add_parser("list", help="print the current feature selection")
    args = parser.parse_args()
    return {
        "menuconfig": cmd_menuconfig,
        "generate": cmd_generate,
        "list": cmd_list,
    }[args.command](args)


if __name__ == "__main__":
    sys.exit(main())
