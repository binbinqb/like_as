#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    host_build.py
@brief   Host（PC）最小构建：把业务源码编成可执行文件并跑用例

@details @section HOSTBUILD_WHY 为什么独立于固件构建
         固件走 CMake/Ninja：交叉编译、链接脚本、镜像产物一条链。
         Host 用例的判据只是"同一份业务代码能在 PC 上编过并跑出预期"，
         不需要镜像，也不想把 Det 等固件依赖拖进来，所以保留这个独立驱动，
         直接调宿主编译器。

@note    每个用例是**独立可执行文件**（各自一个 main、各自一份全局状态），
         不是一个进程里跑多个 suite：BcmSig / RTE 都有静态影子，
         同进程连续跑会互相污染，且失败时定位成本高得多。

@author  binbina
@version V0.2.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：gcc/MSVC 双路径，编译 + 运行一体 |
| V0.2.0 | 2026-11-17 | binbina | 拆成多用例（bcm / rte），各自独立可执行 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import glob
from tools.common.project import APP_BOARD_GEN_REL, CFG_REL, PROJECT_REL
from tools.host.source_layout import infras_includes
import os
import shutil
import subprocess
import sys

ROOT = _ROOT
OUT_DIR = os.path.join(ROOT, PROJECT_REL, "app", "build", "host")

# 业务与运行时源码：**就是目标板上编的那几个文件**，一个字符都不改。
# 将来新增业务模块在这里加；不要为了 Host 复制一份"能编的版本"，
# 那样测试和被交付的代码就是两份，等于没测。
APP_SRCS = [
	PROJECT_REL + "/app/src/services/signals/bcm_sig.c",
	PROJECT_REL + "/app/src/services/signals/bcm_sig_cfg.c",
	PROJECT_REL + "/app/src/features/bcm_biz.c",
	PROJECT_REL + "/app/src/features/led_biz.c",
	PROJECT_REL + "/app/src/services/signals/rx_mon.c",
	PROJECT_REL + "/app/src/rte/rte.c",
	PROJECT_REL + "/app/src/rte/rte_cfg.c",
	# RTE 的 DIN/AIN/DOUT 端口直接走 IoHwAb，Host 侧用内存后端
	PROJECT_REL + "/app/src/services/io/iohwab.c",
	"src/platform/host/test/iohwab_host_ops.c",
	APP_BOARD_GEN_REL + "/IoHwAb_Cfg.c",
]

HOST_SRCS = sorted(glob.glob(os.path.join(ROOT, "src/platform/host/src/*.c")))

# (名称, 用例源文件, 附加源, 附加头文件目录, 附加 -D)
# 每个用例单独一个可执行文件；附加源/目录为空表示"用根目录的 APP_SRCS + HOST_SRCS"。
BOOT_SRCS = [
	"src/platform/cvm0146/src/BootMeta.c",
	PROJECT_REL + "/boot/src/boot_choice.c",
	"src/platform/host/test/boot_sim_flash.c",
	"src/infras/libraries/crc/src/Crc_32.c",
]
BOOT_INCS = ["src/platform/host/include/boot_sim", "src/platform/cvm0146/include", PROJECT_REL + "/boot/include", CFG_REL]

TESTS = [
	("bcm", "src/platform/host/test/test_bcm.c", [], [], []),
	("rte", "src/platform/host/test/test_rte.c", [], [], []),
	# 10.6 第一条完整业务闭环：LED 控制/闪烁/超时状态机
	("led_biz", "src/platform/host/test/test_led_biz.c", [], [], []),
	# 22.3 元数据/校验：真编译 BootMeta.c + 假 Flash
	("boot_meta", "src/platform/host/test/test_boot_meta.c", BOOT_SRCS, BOOT_INCS, []),
	# 22.3 选槽判定：同一份 boot_choice.c 编两次，分别验开发/量产策略
	("boot_dev", "src/platform/host/test/test_boot_choice.c", BOOT_SRCS, BOOT_INCS,
	 ["-DBOOT_MODE_PRODUCTION=0"]),
	("boot_prod", "src/platform/host/test/test_boot_choice.c", BOOT_SRCS, BOOT_INCS,
	 ["-DBOOT_MODE_PRODUCTION=1"]),
	# IoHwAb V1.0：Core 与目标板编同一份源码，后端换成内存模拟。
	# 依赖 Board 生成物（IoHwAb_Cfg.c），先跑一次 build 或 tools/config.py gen。
	("iohwab", "src/platform/host/test/test_iohwab.c",
	 [PROJECT_REL + "/app/src/services/io/iohwab.c",
	  "src/platform/host/test/iohwab_host_ops.c",
	  APP_BOARD_GEN_REL + "/IoHwAb_Cfg.c"],
	 [APP_BOARD_GEN_REL], []),
	# ADC 采样调度：完成才发布/超时丢弃，Host 替身模拟转换延迟
	("adc_sampler", "src/platform/host/test/test_adc_sampler.c",
	 [PROJECT_REL + "/app/src/services/io/adc_sampler.c",
	  "src/platform/host/test/adc_sampler_host_ops.c"],
	 [], []),
	# MuxManager：状态机与 IoHwAb 胶水一起编，Host 替身模拟 ABC/COM/ADC 时序
	("mux", "src/platform/host/test/test_mux.c",
	 [PROJECT_REL + "/app/src/services/io/mux.c",
	  PROJECT_REL + "/app/src/services/io/iohwab_mux.c",
	  "src/platform/host/test/mux_host_ops.c"],
	 [], []),
	# 10.5 runnable 调度表：真实配置（Board.json rte.schedule）驱动替身 runnable，
	# 验证顺序与分频；多周期/变体配置在 tools/rte_sched_check.py
	("sched", "src/platform/host/test/test_sched.c",
	 [PROJECT_REL + "/app/src/rte/rte_sched.c"],
	 [APP_BOARD_GEN_REL], []),
	# P6b-2 Com 深度：真编 Com.c，测试自带合成小配置（不编 Com_Cfg.c），
	# 钉小端/大端位打包、符号扩展、更新位一次性、首超时/超时动作、
	# I-PDU 组门控、触发发送；PduR/Det 是本地 stub。
	("com_pack", "src/platform/host/test/test_com_pack.c",
	 ["src/infras/communication/Com/Com.c",
	  "src/platform/host/src/CriticalAc.c"],
	 ["src/infras/communication/Com",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 ["-DUSE_DET"]),
	# F-02：同一份 Com.c 在 **不定义 USE_DET** 时也必须拒收短帧（目标默认配置）。
	("com_short", "src/platform/host/test/test_com_short.c",
	 ["src/infras/communication/Com/Com.c",
	  "src/platform/host/src/CriticalAc.c"],
	 ["src/infras/communication/Com",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 []),
	# F-03：接收侧在短临界区取"更新位 + 信号字节"快照，解锁后再解包；
	# 测试自带临界区 stub，在入口/出口投递另一帧，钉"不拼两帧"。
	("com_snapshot", "src/platform/host/test/test_com_snapshot.c",
	 ["src/infras/communication/Com/Com.c"],
	 ["src/infras/communication/Com",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 []),
	# P6c Det：真编 Det.c，测试用强符号 Det_Log 覆盖弱钩子；
	# det_validate_off.c 在同一可执行文件里 #undef USE_DET，对照宏零开销。
	("det", "src/platform/host/test/test_det.c",
	 ["src/infras/system/Det/Det.c", "src/platform/host/test/det_validate_off.c"],
	 ["src/infras/system/Det/include"],
	 ["-DUSE_DET"]),
	# P6c NvM：真编包装层 NvM.c，测试实现 NvM_Port* 假后端（4 块假 Flash），
	# 钉状态映射/脏块 WriteAll 游标/DET；不编 config/NvM_Cfg.c（厂商依赖）。
	("nvm", "src/platform/host/test/test_nvm.c",
	 ["src/infras/memory/NvM/NvM.c"],
	 ["src/infras/memory/NvM/include", "src/infras/memory/NvM",
	  "src/infras/memory/MemIf/include", "src/infras/system/Det/include"],
	 []),
	# P6c CanTp：真编 CanTp.c，CanIf/PduR/Det 用本地 stub 记录帧与回调；
	# 钉 SF/FF/CF、FC、SN 错误、N_As/N_Bs/N_Cr 超时、STmin/BS、非法长度。
	("cantp", "src/platform/host/test/test_cantp.c",
	 ["src/infras/communication/CanTp/CanTp.c",
	  # R1 起 CanTp 用 USE_CANTP_CRITICAL 保护 ISR 与主函数共享状态；
	  # Host 用平台空实现接住 EnterCritical/ExitCritical。
	  "src/platform/host/src/CriticalAc.c"],
	 ["src/infras/communication/CanTp/include",
	  "src/infras/communication/CanTp",
	  "src/infras/communication/CanIf/include",
	  "src/infras/mcal/Can/include",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 ["-DUSE_DET"]),
	# P7 H3：Dem 脏标志只在 NvM 最终成功后清（失败/在途再改保留）。
	# 真编 Dem.c，NvM 四个 API 用 stub 模拟“受理→忙→最终 OK/NOT_OK”。
	("dem", "src/platform/host/test/test_dem.c",
	 ["src/infras/diagnostic/Dem/Dem.c"],
	 ["src/infras/diagnostic/Dem/include",
	  "src/infras/diagnostic/Dem",
	  "src/infras/memory/NvM/include",
	  "src/infras/memory/MemIf/include",
	  "src/infras/system/Det/include",
	  PROJECT_REL + "/app/config"],
	 []),
	# P7 H7：CanIf PDU 模式门控（SWS_CANIF_00073/00489/00137/00864）。
	# 真编 CanIf.c，fake 配置 + stub Can/Det 记录回调次数；同一源码编两次：
	# 池大小 0 走同步分发，池大小 2 走 RX/TX 池与 MainFunction_Fast。
	("canif", "src/platform/host/test/test_canif.c",
	 ["src/infras/communication/CanIf/CanIf.c"],
	 ["src/infras/communication/CanIf",
	  "src/infras/mcal/Can/include",
	  "src/infras/system/Det/include",
	  "src/infras/libraries/mempool/include"],
	 ["-DUSE_DET"]),
	("canif_pool", "src/platform/host/test/test_canif.c",
	 ["src/infras/communication/CanIf/CanIf.c",
	  "src/infras/libraries/mempool/mempool.c"],
	 ["src/infras/communication/CanIf",
	  "src/infras/mcal/Can/include",
	  "src/infras/system/Det/include",
	  "src/infras/libraries/mempool/include"],
	 ["-DUSE_DET",
	  "-DCANIF_RX_PACKET_POOL_SIZE=2", "-DCANIF_TX_PACKET_POOL_SIZE=2"]),
	# P7 R0 Dcm：真编 Dcm 四个 .c，测试自带最小配置表（不编 app/boot 的
	# Dcm_Cfg.c，避免拖入 NvM/Dem/FlashLoader）；PduR/Dcm_SessionChangeIndication/
	# Det 用测试内 stub 接住，钉会话/S3/0x78/服务分发/安全访问。R2 起 Dcm
	# 用 EnterCritical/ExitCritical 保护 ISR 与主函数共享状态，Host 用 CriticalAc.c。
	("dcm", "src/platform/host/test/test_dcm.c",
	 ["src/infras/diagnostic/Dcm/Dcm.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsl.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsd.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsp.c",
	  "src/platform/host/src/CriticalAc.c"],
	 ["src/platform/host/test",
	  "src/infras/diagnostic/Dcm",
	  "src/infras/diagnostic/Dcm/include",
	  "src/infras/diagnostic/Dem/include",
	  "src/infras/memory/NvM/include",
	  "src/infras/memory/MemIf/include",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 ["-DUSE_DET",
	  "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]),
	# P7 R2 Dcm 可选服务框架：同一份 test_dcm.c 的第二套编译，额外打开
	# 0x28/0x2F/0x85（默认关闭的宏），覆盖服务内校验、项目钩子与响应布局。
	("dcm_services", "src/platform/host/test/test_dcm.c",
	 ["src/infras/diagnostic/Dcm/Dcm.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsl.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsd.c",
	  "src/infras/diagnostic/Dcm/Dcm_Dsp.c",
	  "src/platform/host/src/CriticalAc.c"],
	 ["src/platform/host/test",
	  "src/infras/diagnostic/Dcm",
	  "src/infras/diagnostic/Dcm/include",
	  "src/infras/diagnostic/Dem/include",
	  "src/infras/memory/NvM/include",
	  "src/infras/memory/MemIf/include",
	  "src/infras/communication/PduR/include",
	  "src/infras/system/Det/include"],
	 ["-DUSE_DET",
	  "-DDCM_USE_SERVICE_COMMUNICATION_CONTROL",
	  "-DDCM_USE_SERVICE_INPUT_OUTPUT_CONTROL",
	  "-DDCM_USE_SERVICE_CONTROL_DTC_SETTING",
	  "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]),
	# SYS-01/SYS-02：真编 Port.c / Dio.c，平台访问层换成测试内的引脚内存模型；
	# 钉 Dio 通道组"掩码=物理位"的读写语义（mask=0x30/offset=4）、Port 刷新
	# 只刷 MUX/方向（保持运行期输出电平）并排除运行期改向脚（SWS_Port_00061）。
	# Det 用测试源里的 stub 接住。
	("port_dio", "src/platform/host/test/test_port_dio.c",
	 ["src/infras/mcal/Port/Port.c",
	  "src/infras/mcal/Dio/Dio.c"],
	 ["src/infras/mcal/Port/include",
	  "src/infras/mcal/Port",
	  "src/infras/mcal/Dio/include",
	  "src/infras/mcal/Dio",
	  "src/infras/system/Det/include"],
	 ["-DUSE_PORT", "-DUSE_DIO", "-DUSE_DET"]),
]

# 这些用例**不**套用 APP_SRCS + HOST_SRCS：它们验证的是与宿主平台无关的
# 纯判定逻辑，源码集合由 TESTS 的第 3 项显式给出。
STANDALONE_TESTS = {"boot_meta", "boot_dev", "boot_prod", "iohwab", "mux", "adc_sampler", "sched",
                    "com_pack", "com_short", "com_snapshot", "det", "nvm", "cantp", "canif", "canif_pool",
                    "dem", "dcm", "dcm_services", "port_dio"}

INCLUDES = [
	"src/platform/include",
	PROJECT_REL + "/app/src/features",
	PROJECT_REL + "/app/src/rte",
	PROJECT_REL + "/app/src/services/signals",
	"src/platform/host/include",
	PROJECT_REL + "/app/src/services/io/include",
	PROJECT_REL + "/config",
	PROJECT_REL + "/config/CanIf",
	# 生成的端口表 / 通道枚举（Rte_Ports.h、IoHwAb_Cfg.h）
	APP_BOARD_GEN_REL,
] + infras_includes("common", "mcal/Can", "communication/CanIf", "communication/Com", "libraries/crc", "system/timer")

CFLAGS_COMMON = ["-std=c99", "-Wall", "-Wextra"]

# 宿主编译器候选路径：先 PATH，再本机约定目录。
# 宿主 mingw 与 ARM gcc 放在同一父目录下（如 C:/app），属于"工具链统一放"
# 的项目约定；不写进系统 PATH 也能用，避免影响其它工程的 gcc 选择。
# 注意：候选目录里的 bin 同时带 cmake/ninja，所以只取 gcc 路径，不改 PATH。
GCC_CANDIDATES = [
	r"C:/app/mingw/bin/gcc.exe",
	r"C:/soft/mingw64/bin/gcc.exe",
]


def find_gcc():
	"""返回可用的宿主编译器路径；没有返回 None。"""
	g = shutil.which("gcc")
	if g:
		return g
	for c in GCC_CANDIDATES:
		if os.path.isfile(c):
			return c
	return None


def run(cmd, cwd=ROOT, env=None):
	"""跑一条命令并把输出直接透传给调用者（不被缓冲吞掉）。"""
	print("+ " + (cmd if isinstance(cmd, str) else " ".join(cmd)))
	return subprocess.run(cmd, cwd=cwd, env=env).returncode


def build_gcc(gcc, srcs, exe, extra_incs=None, extra_defs=None):
	inc = []
	# 附加头文件目录排在**最前**：`boot_sim/platform_cvm0146.h` 要能遮蔽
	# 同名真实平台头，否则 Host 会去 include 厂商 SDK。
	for i in (extra_incs or []):
		inc += ["-I", os.path.join(ROOT, i)]
	for i in INCLUDES:
		inc += ["-I", os.path.join(ROOT, i)]
	cmd = [gcc] + CFLAGS_COMMON + inc + list(extra_defs or []) + srcs + ["-o", exe]
	return run(cmd)


def msvc_env_manual():
	"""在 vcvarsall.bat 缺失时，手工拼出 cl 需要的 PATH/INCLUDE/LIB。

	部分 VS 安装只有编译器二进制：`VC/Auxiliary/Build/` 下没有
	`vcvarsall.bat`，`VC/Tools/MSVC/<ver>/include` 也可能不存在。
	两者任一缺失都判不可用 —— 硬编下去只会在 `#include <stdint.h>` 处失败，
	报错信息离真正原因很远。
	"""
	cls = sorted(glob.glob(
		r"C:/Program Files*/Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/bin/Hostx64/x64/cl.exe"))
	sdk_inc = sorted(glob.glob(r"C:/Program Files (x86)/Windows Kits/10/Include/*"))
	sdk_lib = sorted(glob.glob(r"C:/Program Files (x86)/Windows Kits/10/Lib/*"))
	if not cls or not sdk_inc or not sdk_lib:
		return None

	cl = cls[-1]
	vc_root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(cl))))
	inc_root = sdk_inc[-1]
	lib_root = sdk_lib[-1]

	# vcruntime.h 在 VC/Tools/MSVC/<ver>/include 下；没有这个目录说明只装了
	# 编译器、没装 C++ 工作负载（本机就是这样）。
	if not os.path.isdir(os.path.join(vc_root, "include")):
		return None

	env = dict(os.environ)
	env["PATH"] = os.path.dirname(cl) + os.pathsep + env.get("PATH", "")
	env["INCLUDE"] = os.pathsep.join([
		os.path.join(vc_root, "include"),
		os.path.join(inc_root, "ucrt"),
		os.path.join(inc_root, "shared"),
		os.path.join(inc_root, "um"),
	])
	env["LIB"] = os.pathsep.join([
		os.path.join(vc_root, "lib", "x64"),
		os.path.join(lib_root, "ucrt", "x64"),
		os.path.join(lib_root, "um", "x64"),
	])
	return env, cl


def build_msvc_manual(env, cl, srcs, exe, extra_incs=None, extra_defs=None):
	inc = []
	for i in (extra_incs or []):
		inc.append("/I" + os.path.join(ROOT, i))
	for i in INCLUDES:
		inc.append("/I" + os.path.join(ROOT, i))
	cmd = [cl, "/nologo", "/std:c11", "/utf-8", "/W3",
	       "/Fe:" + exe, "/Fd:" + OUT_DIR + "\\"] + inc
	cmd += [("/D" + d[2:]) if d.startswith("-D") else d for d in (extra_defs or [])]
	cmd += srcs
	print("+ cl (manual env)")
	return subprocess.run(cmd, cwd=ROOT, env=env).returncode


def build_and_run(gcc, msvc, name, test_src, extra_srcs=None, extra_incs=None, extra_defs=None):
	exe = os.path.join(OUT_DIR, "%s_test.exe" % name)
	if name in STANDALONE_TESTS:
		# 独立用例：源码集合完全由 TESTS 决定（见那里的注释）
		srcs = [os.path.join(ROOT, s) for s in (extra_srcs or [])]
	else:
		srcs = [os.path.join(ROOT, s) for s in APP_SRCS] + HOST_SRCS
		srcs += [os.path.join(ROOT, s) for s in (extra_srcs or [])]
	srcs.append(os.path.join(ROOT, test_src))

	print("\n=== build %s ===" % name)
	if gcc:
		rc = build_gcc(gcc, srcs, exe, extra_incs, extra_defs)
	else:
		rc = build_msvc_manual(msvc[0], msvc[1], srcs, exe, extra_incs, extra_defs)

	if rc != 0:
		print("[ERROR] %s 编译失败，rc=%d" % (name, rc))
		return rc
	if not os.path.isfile(exe):
		print("[ERROR] %s 返回 0 但没有产物：%s" % (name, exe))
		return 3

	print("--- run %s ---" % name)
	return run([exe])


def main():
	os.makedirs(OUT_DIR, exist_ok=True)

	gcc = find_gcc()
	msvc = None if gcc else msvc_env_manual()
	if (not gcc) and (msvc is None):
		print("[ERROR] 找不到宿主编译器：PATH 上没有 gcc，也没有可用的 MSVC")
		return 2

	bad = 0
	for name, src, extra_srcs, extra_incs, extra_defs in TESTS:
		rc = build_and_run(gcc, msvc, name, src, extra_srcs, extra_incs, extra_defs)
		if rc != 0:
			bad += 1
			print("[FAIL] %s rc=%d" % (name, rc))

	print("\n== %d/%d suites passed ==" % (len(TESTS) - bad, len(TESTS)))
	return 0 if bad == 0 else 1


if __name__ == "__main__":
	sys.exit(main())
