#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""通信栈静态回归基线：一条命令跑完静态检查，出统一结论。

## 为什么需要它

各验收脚本是**按里程碑**写的，退出码约定不统一（有的失败也返回 0），
一条一条跑既容易漏、也没法在交付前说"基线是绿的"。本脚本只做三件事：

1. 按固定顺序执行用例表；
2. 用"退出码 + 输出里的失败计数"双重判定（**不信任退出码**）；
3. 落盘每例完整日志，打印一张汇总表。

## 覆盖范围

全部是静态用例，不需要硬件：邮箱表对账、TX 中断语义、PduR 路由、硬编码守卫、
生成门禁、生成物幂等、MUX / RTE 规则、配置编辑器 schema 覆盖率。

上板用例（TX 邮箱覆盖、诊断链路、Com 信号层、CAN1 接收、Com 重试、LED 闭环）
已随临时验收脚本清理移除。要恢复台架基线，需先补回对应脚本与 Kvaser 接线。

用法：
	python tools/regress_comm.py                 # 全跑
	python tools/regress_comm.py --only can_table,hardcode

@author binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import io
import os
import re
import subprocess
import sys
import time

ROOT = _ROOT
PY = sys.executable
LOG_DIR = os.path.join(ROOT, "build", "regress")

# (键, 说明, 命令, 超时秒)
CASES = [
	("can_table",     "邮箱表/HTH 对账 + TX 中断语义", [PY, "tools/config/can_table_check.py"], 120),
	("pdu_route",     "PduR 50 条路由静态核对",       [PY, "tools/checks/pdu_route_check.py"], 120),
	("check_pdu",     "PDU 注册一致性",               [PY, "tools/config/config.py", "check-pdu"], 120),
	("config_drift",  "配置漂移（sync --check）",     [PY, "tools/config/config.py", "sync", "--check"], 120),
	("kconfig_gui",   "功能开关 GUI 空转往返",          [PY, "tools/build/kconfig_gui.py", "--self-test"], 120),
	("config_gen_drift", "配置生成物无漂移（真源重渲染）", [PY, "tools/new_config_tool/tool.py", "drift"], 120),
	("license",          "许可边界（证伪自检 + 账本）", [PY, "tools/checks/license_check.py", "--self-test"], 90),
	("hardcode",      "硬编码守卫（12 项）",          [PY, "tools/checks/hardcode_check.py"], 120),
	("tool_boundary", "工具边界 B1~B5",               [PY, "tools/checks/tool_boundary_check.py"], 120),
	("gen_gate",      "生成门禁自测（15 场景）",      [PY, "tools/checks/gen_gate_check.py"], 300),
	("a4_gen",        "生成物一致性（6 项）",         [PY, "tools/checks/a4_gen_check.py"], 300),
	("mux_cfg",       "MUX/ADC 配置规则（26 项）",    [PY, "tools/checks/mux_cfg_check.py"], 120),
	("rte_cfg",       "RTE 端口规则（14 项）",        [PY, "tools/checks/rte_cfg_check.py"], 120),
	("rte_portmap",   "换项目：业务不含下层符号 + 变体可编译", [PY, "tools/checks/rte_portmap_check.py"], 180),
	("rte_sched",     "调度表规则 S1~S4 + 变体运行（16 项）",  [PY, "tools/checks/rte_sched_check.py"], 180),
]

RE_FAIL_CN = re.compile(r"(\d+)\s*项失败")
RE_FAILED = re.compile(r"(\d+)\s*failed")


def verdict(rc, out):
	"""退出码 + 失败计数双重判定。

	@note 本工程的验收脚本退出码不统一：`can_table_check` / `hardcode_check`
	      即使有 FAIL 也返回 0（历史遗留）。只信退出码会把红的说成绿的。
	"""
	if rc != 0:
		return False, "rc=%d" % rc
	if "[FAIL]" in out or "FAIL " in out:
		return False, "输出含 FAIL"
	for m in RE_FAIL_CN.finditer(out):
		if int(m.group(1)):
			return False, "%s 项失败" % m.group(1)
	for m in RE_FAILED.finditer(out):
		if int(m.group(1)):
			return False, "%s failed" % m.group(1)
	return True, "ok"


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--static-only", action="store_true",
	                help="保留兼容：现在全部用例都是静态段，该开关无额外效果")
	ap.add_argument("--only", default="", help="逗号分隔的用例键")
	args = ap.parse_args()

	only = [x.strip() for x in args.only.split(",") if x.strip()]
	cases = [c for c in CASES if not only or c[0] in only]

	stamp = time.strftime("%H%M%S")
	os.makedirs(LOG_DIR, exist_ok=True)
	logdir = os.path.join(LOG_DIR, "run_%s" % stamp)
	os.makedirs(logdir, exist_ok=True)

	print("== 通信栈静态回归基线（%d 例）==" % len(cases))
	print("   日志目录：%s" % logdir)
	print()

	rows = []
	for key, desc, cmd, tmo in cases:
		t0 = time.time()
		try:
			# 子进程统一 UTF-8 模式：本脚本自身可能以 `-X utf8` 启动（验收命令如此），
			# 但 `-X utf8` 不会被 subprocess 继承；子脚本一旦按 GBK 写中文输出，
			# 父进程（UTF-8 模式，text=True）解码会抛 UnicodeDecodeError 把日志吞成空。
			# 显式给子进程 PYTHONUTF8=1，保证"父解码 = 子编码"。
			child_env = dict(os.environ, PYTHONUTF8="1")
			p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
			                   timeout=tmo, stdin=subprocess.DEVNULL, env=child_env)
			out = (p.stdout or "") + (p.stderr or "")
			ok, why = verdict(p.returncode, out)
		except subprocess.TimeoutExpired as e:
			out = (e.stdout or "") if isinstance(e.stdout, str) else ""
			ok, why = False, "超时 %ds" % tmo
		dt = time.time() - t0

		path = os.path.join(logdir, "%s.log" % key)
		with io.open(path, "w", encoding="utf-8") as f:
			f.write(out)
		rows.append((key, desc, ok, why, dt, path))
		print("  [%s] %-13s %-28s %5.1fs  %s"
		      % ("PASS" if ok else "FAIL", key, desc, dt,
		         "" if ok else why))

	bad = [r for r in rows if not r[2]]
	print()
	print("== 汇总：%d 例，通过 %d，失败 %d ==" % (len(rows), len(rows) - len(bad), len(bad)))
	if bad:
		for key, desc, ok, why, dt, path in bad:
			print("  FAIL %s（%s）→ %s" % (key, why, path))
	return 1 if bad else 0


if __name__ == "__main__":
	sys.exit(main())
