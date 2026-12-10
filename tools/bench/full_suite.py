#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""P6a-1 台架全量编排：一条命令按固定顺序跑完上板验收。

## 为什么需要它

上板脚本是**按里程碑**一篇篇长出来的，各自为战：

- argparse 不统一：有的要 `--port COMx`，有的要 `--channel 0/1`，
  `m2`/`can_tx_all` 还要 `--ch0/--ch1`；
- **每例之间不复位**：前序用例可能留下 CAN bus-off、PDU `TX_OFFLINE`、
  Com 分组关闭、NM 未释放等状态，下一例首轮就假红（P4/P5 实际踩过）；
- 没有统一汇总，也没有"尺子自校验"（同样的用例连跑两遍结果是否一致）。

本脚本只做三件事，**不重写任何一例的判据**：

1. 固定顺序执行用例表（真实脚本名 + 参数适配 + 给足超时）；
2. 每例前用 J-Link 烧写同一份 App 镜像并复位（`jlink_flash.py --image App --run`），
   等 `--settle` 秒（默认 2.5 s）再跑，清掉总线/组状态残留；
3. 打印 PASS/FAIL/SKIP 汇总与耗时，落盘 `build/bench_suite_<时间戳>.json`
   （每例完整日志在同名目录下，均不入库）。

`--twice` 连续跑两遍并逐例比较，用于回答"台架这把尺子今天稳不稳"。

## 用法

	python tools/bench/full_suite.py                    # 全量（约 20-30 min）
	python tools/bench/full_suite.py --list             # 只列用例与命令，不开硬件
	python tools/bench/full_suite.py --only m0,m2       # 只跑指定用例
	python tools/bench/full_suite.py --skip can_restart # 跳过破坏性用例
	python tools/bench/full_suite.py --port COM4        # 串口（本台架 USB CH343）
	python tools/bench/full_suite.py --twice            # 连跑两遍并比较逐例结果
	python tools/bench/full_suite.py --no-reset         # 不复位（调试单例时用）
	python tools/bench/full_suite.py --only m2 --verbose  # 看子进程完整输出

## 判定与退出码

- PASS/FAIL **只信子进程退出码**：验收脚本约定失败非零退出；
- SKIP 只用于"缺依赖 / 脚本不支持该参数"，原因写进汇总与 JSON；
- 退出码：0 = 全部 PASS/SKIP 且两遍一致；1 = 有 FAIL 或两遍不一致；
  2 = 开跑前环境检查失败（J-Link / 镜像 / 串口）。

## 不要做什么

- 不要多个台架同时跑：Kvaser 通道与串口都是独占的，冲突时报的是"打开失败"；
- 不要在 `--no-reset` 下跑全量：后面的用例会吃到前面留下的 bus-off/组状态；
- 不要把本脚本当"判据扩展"：要加断言改对应 `m*_check.py`，这里只编排。

@author binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)
from tools.bench import _env

import argparse
import importlib.util
import io
import json
import os
import subprocess
import sys
import time

ROOT = _ROOT
PY = sys.executable
BUILD_DIR = os.path.join(ROOT, "build")
# 本台架串口是 USB-CH343 → COM4（脚本各自的 COM2 默认值是旧机器的残留）。
DEFAULT_PORT = "COM4"
DEFAULT_SETTLE = 2.5
RESET_TIMEOUT = 180


# ============================ [ 参数拼装 ] ============================
#
# 各脚本 argparse 不统一，这里按"真实脚本"逐个适配，不在命令行里手拼。

def _arg_serial(a):
	"""只要串口：m0 / m4 / m5 / m12。"""
	return ["--port", a.port]


def _arg_ch(a, channel):
	"""单路 Kvaser：`--channel N`。"""
	return ["--port", a.port, "--channel", str(channel), "--bitrate", str(a.bitrate)]


def _arg_ch0(a):
	return _arg_ch(a, a.ch0)


def _arg_ch1(a):
	return _arg_ch(a, a.ch1)


def _arg_dual(a):
	"""双路 Kvaser：`--ch0 N --ch1 M`（m2 / can_tx_all / can_restart）。"""
	return ["--port", a.port,
	        "--ch0", str(a.ch0), "--ch1", str(a.ch1),
	        "--bitrate", str(a.bitrate)]


def _arg_plain(a):
	"""脚本没有串口/通道参数（led_loop_check 只开两路 CAN）。"""
	return []


def _skip_led_loop(a):
	"""led_loop_check.py 的通道是硬编码的（无 --ch0/--ch1 参数）。

	脚本本身不带复位/串口参数，默认台架（ch0=0/ch1=1）可以直接跑；
	一旦命令行覆盖了通道或波特率，就不能保证它测的是同一套接线 —— 判 SKIP
	比"静默跑错通道"诚实。
	"""
	if (a.ch0, a.ch1) != (0, 1):
		return "led_loop_check.py 硬编码 Kvaser ch0=0/ch1=1（无 --ch0/--ch1 参数）"
	if a.bitrate != 500000:
		return "led_loop_check.py 硬编码 500 kbit/s（无 --bitrate 参数）"
	return ""


# ============================ [ 用例表 ] ============================
#
# 顺序 = 依赖顺序：先启动/基础链路，再存储/诊断，再通信矩阵，最后破坏性用例。
# 字段：
#   key            —— `--only/--skip` 用的键；
#   desc           —— 汇总表里的一句话；
#   script         —— 真实脚本（相对仓库根）；
#   args(a)        —— 该脚本 argparse 需要的参数；
#   timeout        —— 默认单例超时（秒），按"正常耗时 × 2~3"给足；
#   needs_can      —— 需要 python-can（缺包判 SKIP）；
#   needs_serial   —— 需要 pyserial（缺包判 SKIP）；
#   self_reset     —— 脚本自己会 J-Link 复位（编排复位是双保险，不冲突）；
#   skip(a)        —— 返回原因字符串则本例 SKIP。
CASES = [
	{"key": "m0", "desc": "启动横幅 + printf 自检 + 心跳 + 串口回显",
	 "script": "tools/bench/m0_check.py", "args": _arg_serial, "timeout": 90,
	 "needs_can": False, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m2", "desc": "CanIf 双通道收发 + 扩展帧 + 控制面",
	 "script": "tools/bench/m2_check.py", "args": _arg_dual, "timeout": 180,
	 "needs_can": True, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m3", "desc": "PduR + CanTp + Dcm（ISO-TP 多帧 / NRC / S3）",
	 "script": "tools/bench/m3_check.py", "args": _arg_ch0, "timeout": 120,
	 "needs_can": True, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m4", "desc": "NvM + FEE 存储栈（掉电保持 / GC 压测）",
	 "script": "tools/bench/m4_check.py", "args": _arg_serial, "timeout": 150,
	 "needs_can": False, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m5", "desc": "DTC + Dem + bus-off 检测（故障注入/持久化）",
	 "script": "tools/bench/m5_check.py", "args": _arg_serial, "timeout": 120,
	 "needs_can": False, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m6", "desc": "Dcm 0x19 读故障码 / 0x14 清故障码",
	 "script": "tools/bench/m6_check.py", "args": _arg_ch0, "timeout": 120,
	 "needs_can": True, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m7", "desc": "Dcm 0x27 安全访问 / 0x2E 写 DID（结束写回 VIN）",
	 "script": "tools/bench/m7_check.py", "args": _arg_ch0, "timeout": 120,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "m9", "desc": "CanNm 网络管理（可被唤醒 / 会自己睡）",
	 "script": "tools/bench/m9_check.py", "args": _arg_ch0, "timeout": 150,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "m10", "desc": "Com 信号层（打包/解包/超时/分组启停）",
	 "script": "tools/bench/m10_check.py", "args": _arg_ch0, "timeout": 150,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "m11", "desc": "EcuM 三阶段 + ComM/CanSM 链路 + RUN↔POST_RUN",
	 "script": "tools/bench/m11_check.py", "args": _arg_ch0, "timeout": 150,
	 "needs_can": True, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m12", "desc": "唤醒源识别 + STOP 睡眠可返回",
	 "script": "tools/bench/m12_check.py", "args": _arg_serial, "timeout": 90,
	 "needs_can": False, "needs_serial": True, "self_reset": True, "skip": None},

	{"key": "m14", "desc": "通信矩阵承载压测（逐条精确 + 混合丢帧率）",
	 "script": "tools/bench/m14_check.py", "args": _arg_ch0, "timeout": 180,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "m19", "desc": "CAN1 真实矩阵 34 条接收（邮箱计数 == PDU 计数）",
	 "script": "tools/bench/m19_check.py", "args": _arg_ch1, "timeout": 150,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "m23", "desc": "车身信号绑定层（语义 ↔ 总线 raw 整帧对拍）",
	 "script": "tools/bench/m23_check.py", "args": _arg_ch1, "timeout": 150,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "can_tx_all", "desc": "12 个 TX 邮箱重复发送覆盖",
	 "script": "tools/bench/can_tx_all_check.py", "args": _arg_dual, "timeout": 120,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "com_retry", "desc": "Com 发送重试（stop/start 后计数连续）",
	 "script": "tools/bench/com_retry_check.py", "args": _arg_ch0, "timeout": 90,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "led_loop", "desc": "LED 双向闭环（控制 → 业务 → 状态上报）",
	 "script": "tools/bench/led_loop_check.py", "args": _arg_plain, "timeout": 90,
	 "needs_can": True, "needs_serial": False, "self_reset": False,
	 "skip": _skip_led_loop},

	{"key": "a9_biz", "desc": "业务骨架端到端（驻车制动 → 制动灯）",
	 "script": "tools/bench/a9_biz_check.py", "args": _arg_ch1, "timeout": 90,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},

	{"key": "a1_s3", "desc": "实测 S3 超时反推 BSW 主函数调用频率",
	 "script": "tools/bench/a1_s3_check.py", "args": _arg_ch0, "timeout": 90,
	 "needs_can": True, "needs_serial": True, "self_reset": True, "skip": None},

	# 最后跑：S5 会主动让 CAN0 进 bus-off 并写 Dem/NvM，收尾复位由编排负责。
	{"key": "can_restart", "desc": "CAN 反复启停 + 同邮箱重发 + 无 ACK 正向证明",
	 "script": "tools/bench/can_restart_check.py", "args": _arg_dual, "timeout": 300,
	 "needs_can": True, "needs_serial": True, "self_reset": False, "skip": None},
]

VALID_KEYS = [case["key"] for case in CASES]


# ============================ [ 环境与执行 ] ============================

def _split(text):
	"""逗号分隔参数 → 列表（空串返回空列表）。"""
	return [item.strip() for item in (text or "").split(",") if item.strip()]


def _have_module(name):
	"""模块是否可用（不真的 import，避免缺包时抛一半）。"""
	try:
		return importlib.util.find_spec(name) is not None
	except (ImportError, ValueError):
		return False


def _skip_reason(case, a, have):
	"""返回 SKIP 原因；空串表示可以跑。"""
	if case["skip"] is not None:
		reason = case["skip"](a)
		if reason:
			return reason
	if case["needs_can"] and not have["can"]:
		return "缺少 python-can（pip install python-can）"
	if case["needs_serial"] and not have["serial"]:
		return "缺少 pyserial（pip install pyserial）"
	return ""


def _child_env():
	"""子进程统一用 UTF-8 输出。

	台架脚本的打印里有中文，而 Windows 管道的默认编码随控制台代码页变化。
	父进程用固定 UTF-8 解码 + 子进程固定 UTF-8 输出，日志才不会在
	"控制台是 cp936 / 用 -X utf8 启动" 两种情况下互相错位。
	"""
	env = os.environ.copy()
	env["PYTHONIOENCODING"] = "utf-8"
	return env


def reset_dut():
	"""烧写同一份 App 镜像并复位运行，返回 (ok, detail)。

	用 `tools/flash/jlink_flash.py --image App --run`：J-Link 连接 → 复位 →
	halt → 下载已构建的 S-record → 再复位运行。目的不是"换固件"，而是把
	**同一份镜像**重新起一遍，清掉 bus-off / PDU offline / Com 组关闭等
	运行时残留状态。
	"""
	cmd = [PY, _env.flash_script(), "--image", "App", "--run"]
	t0 = time.time()
	try:
		proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
		                      encoding="utf-8", errors="replace",
		                      env=_child_env(), timeout=RESET_TIMEOUT,
		                      stdin=subprocess.DEVNULL)
	except subprocess.TimeoutExpired:
		return False, "复位超时（%d s）" % RESET_TIMEOUT
	out = ((proc.stdout or "") + (proc.stderr or "")).strip()
	tail = " | ".join(out.splitlines()[-2:]) if out else "(无输出)"
	detail = "%.1fs %s" % (time.time() - t0, tail)
	return proc.returncode == 0, detail


def _timeout_text(exc):
	"""subprocess.TimeoutExpired 的已捕获输出（text 模式下仍可能是 bytes）。"""
	parts = []
	for value in (exc.stdout, exc.stderr):
		if value is None:
			continue
		if isinstance(value, bytes):
			value = value.decode("utf-8", "replace")
		parts.append(value)
	return "".join(parts)


def run_one(case, a, have, run_no, logdir):
	"""跑一例（必要时先复位），返回结果字典。"""
	row = {"key": case["key"], "desc": case["desc"], "script": case["script"],
	       "self_reset": case["self_reset"], "argv": [], "status": "FAIL",
	       "rc": None, "reason": "", "reset": "skipped" if a.no_reset else "pending",
	       "reset_detail": "", "duration_s": 0.0, "log": "", "output_tail": ""}
	started = time.time()

	reason = _skip_reason(case, a, have)
	if reason:
		row["status"] = "SKIP"
		row["reason"] = reason
		row["reset"] = "skipped"
		row["duration_s"] = time.time() - started
		return row

	argv = [PY, case["script"]] + case["args"](a)
	row["argv"] = argv

	if not a.no_reset:
		ok, detail = reset_dut()
		row["reset_detail"] = detail
		if not ok:
			row["status"] = "FAIL"
			row["reset"] = "failed"
			row["reason"] = "复位失败：" + detail
			row["duration_s"] = time.time() - started
			return row
		row["reset"] = "ok"
		time.sleep(a.settle)

	timeout = a.timeout if a.timeout > 0 else case["timeout"]
	out = ""
	try:
		proc = subprocess.run(argv, cwd=ROOT, capture_output=True, text=True,
		                      encoding="utf-8", errors="replace",
		                      env=_child_env(), timeout=timeout,
		                      stdin=subprocess.DEVNULL)
		out = (proc.stdout or "") + (proc.stderr or "")
		row["rc"] = proc.returncode
		row["status"] = "PASS" if proc.returncode == 0 else "FAIL"
		if proc.returncode != 0:
			row["reason"] = "rc=%d" % proc.returncode
	except subprocess.TimeoutExpired as exc:
		out = _timeout_text(exc)
		row["status"] = "FAIL"
		row["reason"] = "超时 %gs" % timeout
	except OSError as exc:
		row["status"] = "FAIL"
		row["reason"] = "子进程启动失败：%s" % exc

	row["duration_s"] = time.time() - started
	row["_raw"] = out
	tail = out.rstrip().splitlines()[-12:] if out.strip() else []
	row["output_tail"] = "\n".join(tail)

	path = os.path.join(logdir, "run%d_%s.log" % (run_no, case["key"]))
	with io.open(path, "w", encoding="utf-8") as stream:
		stream.write("argv: %s\n" % " ".join(argv))
		stream.write("status: %s\nreason: %s\n" % (row["status"], row["reason"]))
		stream.write("reset: %s %s\n\n" % (row["reset"], row["reset_detail"]))
		stream.write(out)
	row["log"] = os.path.relpath(path, ROOT).replace(os.sep, "/")
	return row


def _indent(text, prefix="      | "):
	"""给多行文本加前缀；空文本返回空串。"""
	lines = text.rstrip().splitlines()
	return "\n".join(prefix + line for line in lines) if lines else ""


def run_suite(cases, a, have, run_no, stamp, rows):
	"""跑一遍完整用例表；结果逐例追加进 rows（中断时也能保留已完成部分）。

	@return 本遍耗时（秒）。
	"""
	logdir = os.path.join(BUILD_DIR, "bench_suite_%s" % stamp, "run%d" % run_no)
	os.makedirs(logdir, exist_ok=True)

	print()
	print("=" * 88)
	if a.no_reset:
		print("  第 %d 遍：%d 个用例（--no-reset，不复位）" % (run_no, len(cases)))
	else:
		print("  第 %d 遍：%d 个用例（每例前烧写复位，等待 %.1f s）"
		      % (run_no, len(cases), a.settle))
	print("=" * 88)

	t0 = time.time()
	for index, case in enumerate(cases, 1):
		row = run_one(case, a, have, run_no, logdir)
		raw = row.pop("_raw", "")
		rows.append(row)

		reason = ("  ← " + row["reason"]) if row["reason"] else ""
		print("  [%-4s] %2d/%-2d %-12s %7.1fs  %s%s"
		      % (row["status"], index, len(cases), row["key"],
		         row["duration_s"], row["desc"], reason))
		if a.verbose and raw:
			print(_indent(raw))
		elif row["status"] == "FAIL" and row["output_tail"]:
			print(_indent(row["output_tail"]))
		if row["status"] == "FAIL" and row["log"]:
			print("        日志：%s" % row["log"])
		sys.stdout.flush()

	elapsed = time.time() - t0
	counts = count_status(rows)
	print("-" * 88)
	print("  第 %d 遍完成：%d 例，PASS %d / FAIL %d / SKIP %d，耗时 %.1f s"
	      % (run_no, len(rows), counts["PASS"], counts["FAIL"],
	         counts["SKIP"], elapsed))
	return elapsed


def count_status(rows):
	counts = {"PASS": 0, "FAIL": 0, "SKIP": 0}
	for row in rows:
		counts[row["status"]] = counts.get(row["status"], 0) + 1
	return counts


def compare_runs(first, second):
	"""逐例比较两遍状态，返回差异列表；同时打印对照表。"""
	status_a = {row["key"]: row["status"] for row in first}
	status_b = {row["key"]: row["status"] for row in second}
	diffs = []
	print()
	print("=" * 88)
	print("  两遍一致性（--twice）")
	print("=" * 88)
	print("  %-12s %-6s %-6s  %s" % ("用例", "第1遍", "第2遍", "结论"))
	for row in first:
		key = row["key"]
		left = status_a.get(key, "?")
		right = status_b.get(key, "?")
		same = left == right
		if not same:
			diffs.append({"key": key, "run1": left, "run2": right})
		print("  %-12s %-6s %-6s  %s" % (key, left, right, "一致" if same else "**不一致**"))
	if diffs:
		print("\n  差异 %d 例：" % len(diffs))
		for item in diffs:
			print("    - %s：第1遍 %s → 第2遍 %s"
			      % (item["key"], item["run1"], item["run2"]))
	else:
		print("\n  全部 %d 例两遍状态一致。" % len(first))
	return diffs


def print_cases(cases, a):
	"""`--list`：打印用例、参考超时与将要执行的命令。"""
	print("台架用例（%d 例）：" % len(cases))
	print("  %-12s %8s  %-10s  %s" % ("用例", "超时", "依赖", "命令"))
	for case in cases:
		needs = []
		if case["needs_can"]:
			needs.append("CAN")
		if case["needs_serial"]:
			needs.append("串口")
		needs = "+".join(needs) if needs else "无"
		argv = [case["script"]] + case["args"](a)
		reason = case["skip"](a) if case["skip"] is not None else ""
		mark = "  （将 SKIP：%s）" % reason if reason else ""
		print("  %-12s %7ss  %-10s  python %s%s"
		      % (case["key"], case["timeout"], needs, " ".join(argv), mark))
	print()
	if a.no_reset:
		print("复位：已用 --no-reset 关闭（仅调试单例时建议这样做）")
	else:
		print("复位：每例前 `python tools/flash/jlink_flash.py --image App --run`"
		      "，随后等待 %.1f s" % a.settle)
	print("结果：build/bench_suite_<时间戳>.json + 同名目录下每例完整日志（不入库）")


def _fatal(message):
	"""开跑前环境错误：打印到 stderr，退出码 2（区别于用例 FAIL=1）。"""
	sys.stderr.write(message + "\n")
	raise SystemExit(2)


def preflight(a, cases, have):
	"""开跑前检查环境；缺东西直接给可读错误，避免 20 例各失败一次。"""
	if not a.no_reset:
		if _env.jlink() is None:
			_fatal("[FAIL] 找不到 JLink.exe：设置 JLINK_EXE 或安装 SEGGER J-Link")
		image = _env.firmware("App", "App.s19")
		if not os.path.isfile(image):
			_fatal("[FAIL] 找不到镜像 %s：先 `python tools/build/build.py --app=App`"
			       % image)

	need_serial = any(case["needs_serial"] and not _skip_reason(case, a, have)
	                  for case in cases)
	if need_serial and have["serial"]:
		try:
			import serial
			probe = serial.Serial(a.port, 115200, timeout=0.1)
			probe.close()
		except Exception as exc:              # noqa: BLE001 - 任何打不开都要给可读错误
			_fatal("[FAIL] 串口 %s 打不开：%s（台架默认 %s，用 --port 覆盖）"
			       % (a.port, exc, DEFAULT_PORT))


def write_json(path, report):
	"""落盘汇总 JSON（确保目录存在）。"""
	os.makedirs(os.path.dirname(path), exist_ok=True)
	with io.open(path, "w", encoding="utf-8") as stream:
		json.dump(report, stream, ensure_ascii=False, indent=2)
		stream.write("\n")


def main():
	ap = argparse.ArgumentParser(
		description="P6a-1 bench suite orchestrator: reset before each case, run all HW checks",
		formatter_class=argparse.RawDescriptionHelpFormatter,
		epilog=("Examples:\n"
		        "  python tools/bench/full_suite.py\n"
		        "  python tools/bench/full_suite.py --only m0,m2 --port COM4\n"
		        "  python tools/bench/full_suite.py --twice\n"))
	ap.add_argument("--only", default="",
	                help="run only these cases (comma-separated, e.g. m0,m2)")
	ap.add_argument("--skip", default="",
	                help="skip these cases (comma-separated, e.g. can_restart)")
	ap.add_argument("--port", default=DEFAULT_PORT,
	                help="serial port (default %s; this rig is USB CH343)" % DEFAULT_PORT)
	ap.add_argument("--ch0", type=int, default=0, help="Kvaser channel -> CAN0 (default 0)")
	ap.add_argument("--ch1", type=int, default=1, help="Kvaser channel -> CAN1 (default 1)")
	ap.add_argument("--bitrate", type=int, default=500000, help="CAN bitrate (default 500000)")
	ap.add_argument("--no-reset", action="store_true",
	                help="skip per-case reset (single-case debug only; never for full runs)")
	ap.add_argument("--settle", type=float, default=DEFAULT_SETTLE,
	                help="seconds to wait after reset (default %.1f)" % DEFAULT_SETTLE)
	ap.add_argument("--timeout", type=float, default=0.0,
	                help="override per-case timeout in seconds (0 = per-case defaults)")
	ap.add_argument("--twice", action="store_true",
	                help="run the whole suite twice and compare per-case results")
	ap.add_argument("--verbose", action="store_true",
	                help="print each case's full output")
	ap.add_argument("--list", action="store_true",
	                help="list cases and commands without touching hardware")
	a = ap.parse_args()

	if a.ch0 == a.ch1:
		ap.error("--ch0 and --ch1 must differ: dual-channel cases need both buses")
	if a.settle < 0:
		ap.error("--settle must not be negative")

	only = _split(a.only)
	skip = set(_split(a.skip))
	unknown = [key for key in only + list(skip) if key not in VALID_KEYS]
	if unknown:
		ap.error("unknown case(s): %s (valid: %s)"
		         % (", ".join(unknown), ",".join(VALID_KEYS)))

	cases = [case for case in CASES
	         if (not only or case["key"] in only) and case["key"] not in skip]
	if not cases:
		ap.error("no cases selected (check --only/--skip)")

	if a.list:
		print_cases(cases, a)
		return 0

	have = {"can": _have_module("can"), "serial": _have_module("serial")}
	preflight(a, cases, have)

	stamp = time.strftime("%Y%m%d_%H%M%S")
	json_path = os.path.join(BUILD_DIR, "bench_suite_%s.json" % stamp)
	started_at = time.strftime("%Y-%m-%d %H:%M:%S")
	report = {
		"schema": "bench_suite/1",
		"generated_by": "tools/bench/full_suite.py",
		"started_at": started_at,
		"finished_at": None,
		"options": {
			"port": a.port, "ch0": a.ch0, "ch1": a.ch1, "bitrate": a.bitrate,
			"reset": not a.no_reset, "settle": a.settle, "timeout": a.timeout,
			"twice": a.twice, "only": only, "skip": sorted(skip),
		},
		"cases": [{"key": case["key"], "desc": case["desc"],
		           "script": case["script"], "timeout": case["timeout"],
		           "self_reset": case["self_reset"],
		           "needs_can": case["needs_can"],
		           "needs_serial": case["needs_serial"]} for case in cases],
		"runs": [],
		"twice_consistent": None,
		"differences": [],
		"cleanup_reset": "skipped" if a.no_reset else "pending",
		"summary": {},
	}

	print("== 台架全量编排（%d 例）==" % len(cases))
	print("   项目根：%s" % ROOT)
	print("   串口：%s @115200 / Kvaser ch%d=CAN0, ch%d=CAN1 @%d"
	      % (a.port, a.ch0, a.ch1, a.bitrate))
	print("   复位：%s" % ("关闭（--no-reset）" if a.no_reset
	                       else "每例前 jlink_flash --image App --run + %.1f s 等待" % a.settle))
	print("   两遍：%s" % ("是" if a.twice else "否"))
	print()

	rc = 1
	try:
		run_count = 2 if a.twice else 1
		total_started = time.time()
		for run_no in range(1, run_count + 1):
			rows = []
			report["runs"].append({"run": run_no, "elapsed_s": None, "cases": rows})
			elapsed = run_suite(cases, a, have, run_no, stamp, rows)
			report["runs"][-1]["elapsed_s"] = round(elapsed, 3)

		first_rows = report["runs"][0]["cases"]
		counts = count_status(first_rows)
		same = None
		if a.twice:
			diffs = compare_runs(report["runs"][0]["cases"],
			                     report["runs"][1]["cases"])
			report["differences"] = diffs
			same = not diffs
			report["twice_consistent"] = same
		total_elapsed = time.time() - total_started

		# 收尾复位：can_restart 会把 CAN0 留在 bus-off 并写 Dem，复位一次
		# 交给下一位使用者一个干净状态（失败只告警，不改变本次判定）。
		if not a.no_reset:
			ok, detail = reset_dut()
			report["cleanup_reset"] = "ok" if ok else "failed"
			if ok:
				print("\n收尾复位完成（建议等 %.1f s 再让其他台架接管）" % a.settle)
			else:
				print("\n[WARN] 收尾复位失败：%s" % detail)

		fail_rows = []
		for run_no, run in enumerate(report["runs"], 1):
			for row in run["cases"]:
				if row["status"] == "FAIL":
					fail_rows.append((run_no, row))
		rc = 1 if (fail_rows or (a.twice and not same)) else 0

		report["summary"] = {
			"cases": len(cases),
			"pass": counts["PASS"], "fail": counts["FAIL"], "skip": counts["SKIP"],
			"total_elapsed_s": round(total_elapsed, 3),
			"twice_consistent": same,
			"fail_cases": ["第%d遍 %s" % (run_no, row["key"])
			               for run_no, row in fail_rows],
			"exit_code": rc,
		}

		print()
		print("=" * 88)
		print("  汇总（第一遍为基准；括号内为第二遍）" if a.twice else "  汇总")
		print("=" * 88)
		second_status = {}
		if a.twice:
			second_status = {row["key"]: row["status"]
			                 for row in report["runs"][1]["cases"]}
		for row in first_rows:
			suffix = ""
			if a.twice:
				suffix = "  (第2遍 %s)" % second_status.get(row["key"], "?")
			print("  %-12s [%-4s] %7.1fs%s" % (row["key"], row["status"],
			                                    row["duration_s"], suffix))
		print("-" * 88)
		if a.twice:
			counts2 = count_status(report["runs"][1]["cases"])
			print("  第1遍：PASS %d / FAIL %d / SKIP %d"
			      % (counts["PASS"], counts["FAIL"], counts["SKIP"]))
			print("  第2遍：PASS %d / FAIL %d / SKIP %d"
			      % (counts2["PASS"], counts2["FAIL"], counts2["SKIP"]))
		else:
			print("  PASS %d / FAIL %d / SKIP %d"
			      % (counts["PASS"], counts["FAIL"], counts["SKIP"]))
		print("  总耗时 %.1f s" % total_elapsed)
		if fail_rows:
			print("  失败项：%s"
			      % ", ".join("第%d遍 %s" % (run_no, row["key"])
			                  for run_no, row in fail_rows))
		if a.twice:
			print("  两遍一致性：%s"
			      % ("一致" if same else "不一致（见上方差异）"))
		print("  结果 JSON：%s" % os.path.relpath(json_path, ROOT).replace(os.sep, "/"))
		print("  每例日志：build/bench_suite_%s/" % stamp)

	except KeyboardInterrupt:
		print("\n[中断] 用户中止，已保存已完成部分的结果。")
		report["interrupted"] = True
		rc = 130
	finally:
		report["finished_at"] = time.strftime("%Y-%m-%d %H:%M:%S")
		report["exit_code"] = rc
		if report["summary"]:
			report["summary"]["exit_code"] = rc
		write_json(json_path, report)
		print("  结果已落盘：%s" % os.path.relpath(json_path, ROOT).replace(os.sep, "/"))

	return rc


if __name__ == "__main__":
	sys.exit(main())
