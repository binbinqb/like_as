#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    config.py
@brief   配置工具链统一入口：generate / sync / check-pdu（validate、import-dbc 已停用）

@details @section CFGTOOL_WHY 为什么要有这个入口
         V1 时代配置链是散的：矩阵导入、注入脚本、幂等校验、对账各一套参数，
         新人要读五个文件才知道"改一条报文到底要跑什么"。这里把常用命令收成
         一条入口，其余脚本保持原样可单独调用：

         | 子命令 | 做什么 | 会不会写文件 |
         |--------|--------|--------------|
         | `generate` | 按依赖顺序调 `tools/new_config_tool` 生成七层配置，再用 a4 静态断言复核 | **会写** |
         | `sync` | 先算指纹：配置变了才跑 `generate` | 按需写 |
         | `check-pdu` | 三方 PDU 注册一致性：重复 / 悬空引用 / ID 冲突 / 路由索引错位 | 只读 |
         | `validate` | **已退役**：客户 DBC 不随仓库分发，DBC 解析器已随旧生成器删除 | 不写 |
         | `import-dbc` | **已退役**：同上，DBC 导入需另立任务（补客户 DBC 导入器） | 不写 |

         @section CFGTOOL_GEN 生成链
         真源全部是 YAML（`config/*.yaml` + `app/config/Shell/Shell.json`），
         渲染由新配置工具完成；本文件只负责"按依赖顺序调子进程"与收尾复核：

             Can → CanTrcv → CanIf → PduR → CanTp → CanSM → Com

         顺序不能换：CanIf 的 TX 表引用 Can 的 HTH；CanTp 引用 CanIf/PduR 编号；
         Com 引用 PduR_Cfg.h 的 pathId。旧链路里"GEN/ 拷入 config/"这一步已经
         不存在——新工具直接写入库路径，产物就是生成物本身。

         @note @section CFGTOOL_GAPS check-pdu 判据的来源
         判定逻辑**不在本文件**，而是复用 `mat_report` 的解析函数：
         报告和校验必须是同一套规则，否则会出现"报告说没问题、校验说有缺口"。

@warning 生成真源是 **YAML**（`config/*.yaml`）。客户 DBC 不随仓库分发（见
         `.gitignore`），DBC 导入已退役；`validate` / `import-dbc` 以前依赖旧
         生成器里的 DBC 解析器，该解析器已随旧生成器目录删除，两条命令现在明确
         返回非 0（退役 ≠ 通过），不会伪造绿色。如需 DBC 导入，需另立任务补
         客户 DBC 导入器（不是本入口的后续小改）。

@author  binbina
@version V2.0.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：validate / generate / import-dbc |
| V1.1.0 | 2026-11-17 | binbina | 加 sync：构建前置的生成门禁（见 gen_gate.py） |
| V2.0.0 | 2026-12-10 | binbina | P4-3：生成链切 tools/new_config_tool；删除 GEN 拷贝；validate/import-dbc 停用 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import PROJECT_REL
import argparse
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = _ROOT
# 允许指向别处：自测脚本用临时目录构造"有缺陷的配置"来证明判据能抓到问题。
CFG = os.environ.get("LIKEAS_CFG_DIR") or os.path.join(
	ROOT, *PROJECT_REL.split("/"), "config")

sys.path.insert(0, HERE)
from tools.config import mat_report as mr  # noqa: E402  （同一目录下的对账实现，复用而不是复制）

PYTHON = sys.executable

# 新配置工具入口与各层子命令（顺序 = 依赖顺序，不能换）
TOOL = os.path.join(ROOT, "tools", "new_config_tool", "tool.py")
GEN_STEPS = [
	("Can", ["generate", "--out", os.path.join(CFG, "Can_Cfg.c")]),
	("CanTrcv", ["cantrcv-generate", "--write"]),
	("CanIf", ["canif-generate", "--write"]),
	("PduR", ["pdur-generate", "--write"]),
	("CanTp", ["cantp-generate", "--write"]),
	("CanSM", ["cansm-generate", "--write"]),
	("Com", ["com-generate", "--write"]),
]


def rel(p):
	"""把绝对路径显示成相对仓库根的路径（输出稳定，便于比对）。"""
	try:
		return os.path.relpath(p, ROOT).replace(os.sep, "/")
	except ValueError:
		return p


# ============================== [ 停用子命令 ] ==============================


def cmd_validate(args):
	"""已退役：客户 DBC 不随仓库分发，DBC 解析器随旧生成器删除。"""
	print("== 配置校验：已退役 ==")
	print("[RETIRED] 客户 DBC 不随仓库分发；DBC 导入（含 DBC 解析器）已退役，")
	print("          解析器随旧生成器（P4-3 已删除）移除，validate 不再可用。")
	print("          生成真源是 YAML：can.yaml / canif.yaml / pduR.yaml / com.yaml 等。")
	print("          需要矩阵对账时：用 tool.py drift（真源 vs 生成物）与")
	print("          config.py check-pdu（三方 PDU 一致性）；如需 DBC 导入需另立任务。")
	print("\n注意：退役**不等于**校验通过。本命令按失败返回（exit 2）。")
	return 2


def cmd_import(args):
	"""已退役：客户 DBC 不随仓库分发，DBC 解析器随旧生成器删除。"""
	print("== DBC 导入：已退役 ==")
	print("[RETIRED] 客户 DBC 不随仓库分发；DBC 导入已退役，解析器随旧生成器")
	print("          （P4-3 已删除）移除，import-dbc 不再可用。")
	print("          生成真源是 YAML；如需 DBC 导入需另立任务（先补客户 DBC 导入器）。")
	print("\n注意：退役**不等于**校验通过。本命令按失败返回（exit 2）。")
	return 2


# ============================== [ generate ] ==============================


def cmd_generate(args):
	print("== 配置生成：YAML 真源 → C ==")
	from tools.config import gen_gate

	missing = [p for p in gen_gate.INPUT_SRC
	           if not os.path.isfile(gen_gate.project_path(ROOT, p))]
	if missing:
		print("[ERROR] 缺少配置源（真源或工具源码）：")
		for p in missing:
			print("  - %s" % p)
		return 2

	print("\n[1/5] 生成 CAN 层（can.yaml → Can_Cfg.c）")
	print("\n[2/5] 生成其余六层：CanTrcv → CanIf → PduR → CanTp → CanSM → Com")
	for label, argv in GEN_STEPS:
		cmd = [PYTHON, "-X", "utf8", TOOL] + argv
		rc = subprocess.run(cmd, cwd=ROOT).returncode
		if rc != 0:
			print("[ERROR] %s 层生成失败（rc=%d），停止" % (label, rc))
			return 3

	print("\n[3/5] 产物入库确认")
	print("  新工具直接写 config/ 与 app|boot/config/，不再有 GEN/ → config/ 的拷贝步骤。")

	print("\n[4/5] 静态复核（幂等标记 / 无时间戳 / 注入区块 / 手写文件洁净）")
	chk = os.path.join(ROOT, "tools", "checks", "a4_gen_check.py")
	rc = subprocess.run([PYTHON, "-X", "utf8", chk, "--static"], cwd=ROOT).returncode
	if rc != 0:
		print("[FAIL] a4 静态断言未通过，产物不可信")
		return 1

	print("\n[5/5] 邮箱表 / HTH 表逐字段对账（can.yaml ↔ Can_Cfg.c）")
	# 这一条不能省：a4 只检查"生成物看起来像生成物"（标记、无时间戳），
	# 不知道表里的字段值对不对。can_table_check 才验语义。
	chk = os.path.join(HERE, "can_table_check.py")
	rc = subprocess.run([PYTHON, "-X", "utf8", chk], cwd=ROOT).returncode
	if rc != 0:
		print("[FAIL] 邮箱表与 can.yaml 不一致")
		return 1

	print("\n[PASS] 生成完成且通过静态断言。下一步：python -X utf8 tools/build/build.py --app=App")
	return 0


# ================================ [ sync ] ================================


def cmd_sync(args):
	"""构建前置门禁：配置没变就跳过，变了就生成。

	@details 与 `generate` 的分工：`generate` 是"无条件跑五步"，
	          `sync` 是"先算指纹，该跑才跑"。构建链（`build.py`）调的是后者，
	          所以日常构建不会为没改过的配置白花时间。

	          判定逻辑全在 `gen_gate.check()`，本函数只负责输出与加锁 ——
	          判据只有一处实现，自测脚本才能证伪它。
	"""
	from tools.config import gen_gate

	action, reason, detail = gen_gate.check(ROOT, force=args.force)
	if args.check:
		# 只读漂移判定：不生成、不加锁、不写文件。
		status, drift_reason, drift_detail = gen_gate.drift(ROOT)
		if status == "ok":
			print("[OK] %s" % drift_reason)
			return 0
		if status == "unknown":
			print("[UNKNOWN] %s" % drift_reason)
			return 0
		print("[DRIFT] %s" % drift_reason)
		for item in drift_detail[:6]:
			print("  - %s" % item)
		print("修法：python -X utf8 tools/config/config.py sync，然后把产物一起提交。")
		return 2

	if action == "skip":
		print("[SKIP] %s" % reason)
		if detail:
			print("       %s" % "、".join(detail))
		return 0

	if action == "blocked":
		print("[BLOCKED] %s" % reason)
		for d in detail:
			print("  - %s" % d)
		print("\n修法：把缺失的真源 / 工具源码补回仓库（见 tools/new_config_tool/README.md）。")
		print("      缺输入时**不会**退回\"跳过=通过\"——那正是本工程禁止的假绿。")
		return 2

	# action == "run"
	print("[GEN] %s" % reason)
	if not gen_gate.acquire_lock(ROOT):
		print("[ERROR] 等生成锁超时：%s 被另一个构建占用超过 %d s。"
		      % (gen_gate.LOCK_REL, gen_gate.LOCK_STALE_SEC))
		return 3
	try:
		# 拿到锁后再判一次：等锁期间另一个进程可能已经把生成做完了。
		# 不加这一判，App / AppB 并发时会白跑两遍，还会互相覆盖产物。
		if not args.force:
			action2, reason2, _ = gen_gate.check(ROOT)
			if action2 == "skip":
				print("[SKIP] 另一个构建已完成生成（%s）" % reason2)
				return 0
		rc = cmd_generate(argparse.Namespace(force=args.force))
		if rc == 0:
			gen_gate.save_state(ROOT)
		return rc
	finally:
		gen_gate.release_lock(ROOT)


# ============================== [ check-pdu ] ==============================

def _defines(path, prefix):
	"""收集 `#define <prefix>xxx <number>` 形式的符号（用于判断引用是否存在）。"""
	import re
	out = {}
	if not os.path.isfile(path):
		return out
	text = mr.strip_comments(io_read(path))
	for m in re.finditer(r"#define\s+(%s\w+)\s+\(?(\d+)u?\)?" % prefix, text):
		out[m.group(1)] = int(m.group(2))
	return out


def io_read(path):
	with open(path, encoding="utf-8", errors="replace") as f:
		return f.read()


def _pdu_macro(path, name):
	"""读一个 `#define NAME (N)` 的数值（PDUR_MANUAL_PATHS 这类）。"""
	import re
	text = io_read(path)
	m = re.search(r"#define\s+%s\s+\(?(\d+)\)?" % re.escape(name), text)
	return int(m.group(1)) if m else None


def _canif_rx_rows():
	"""解析 CanIf_Cfg.c 的 RX 表：[(ch, rxInd, symbol, canid, mask, hoh)]。"""
	import re
	path = os.path.join(CFG, "CanIf_Cfg.c")
	text = mr.strip_comments(io_read(path))
	rows = []
	for m in re.finditer(r"CanIf_RxPdus_(CAN\d+)\[\]\s*=\s*\{(.*?)\n\};", text, re.S):
		ch = int(m.group(1)[-1])
		for ent in re.finditer(r"\{([^{}]+)\}", m.group(2)):
			f = [x.strip() for x in ent.group(1).split(",") if x.strip()]
			if len(f) < 4:
				continue
			try:
				canid = int(f[2].rstrip("uU"), 0)
				mask = int(f[3].rstrip("uU"), 0)
			except ValueError:
				continue
			rows.append({"ch": ch, "rxInd": f[0], "symbol": f[1],
			             "canid": canid, "mask": mask,
			             "hoh": f[4] if len(f) > 4 else "?"})
	return rows


def cmd_check_pdu(args):
	"""三方 PDU 注册一致性。

	"共享注册表"在当前架构里还不存在（三份 YAML 各自声明），
	所以这里做的是它的**验收判据**：如果三份产物之间出现重复、悬空引用、
	ID 冲突或路由索引错位，必须能报出来，而不是等链接/上板才发现。
	"""
	print("== PDU 注册一致性：Com / CanIf / PduR ==")

	com_syms = _defines(os.path.join(CFG, "Com_Cfg.h"), "COM_")
	canif_syms = _defines(os.path.join(CFG, "CanIf_Cfg.h"), "CANIF_")
	problems = []

	# 1) 悬空引用：PduR 引用的符号必须在对应头里定义
	pdur_text = mr.strip_comments(io_read(os.path.join(CFG, "PduR_Cfg.c")))
	refs_com = set(re.findall(r"\bCOM_[A-Z0-9_]+\b", pdur_text))
	refs_canif = set(re.findall(r"\bCANIF_[A-Z0-9_]+\b", pdur_text))
	for sym in sorted(refs_com):
		if sym not in com_syms:
			problems.append(("dangling", "PduR → Com", sym, "Com_Cfg.h 没有这个宏"))
	for sym in sorted(refs_canif):
		if sym not in canif_syms:
			problems.append(("dangling", "PduR → CanIf", sym, "CanIf_Cfg.h 没有这个宏"))

	# 2) 路由索引错位：Src / Dst 条目数必须等于 PDUR_NUM_ROUTING_PATHS
	manual = _pdu_macro(os.path.join(CFG, "PduR_Cfg.h"), "PDUR_MANUAL_PATHS")
	gen = _pdu_macro(os.path.join(CFG, "PduR_Cfg.h"), "PDUR_CAN1_PATHS")
	total = (manual or 0) + (gen or 0)
	n_src = pdur_text.count("PDUR_MODULE_", 0, pdur_text.find("PduR_DstPdu"))
	n_dst = pdur_text.count("PDUR_MODULE_", pdur_text.find("PduR_DstPdu"))
	if (n_src != total) or (n_dst != total):
		problems.append(("index-mismatch", "PduR", "PDUR_NUM_ROUTING_PATHS",
		                 "声明的路径数 %d，Src 条目 %d / Dst 条目 %d" % (total, n_src, n_dst)))

	# 3) 重复与 ID 冲突：同一通道内 (canid & mask) 不能出现两次
	rows = _canif_rx_rows()
	seen_sym, seen_id = {}, {}
	for r in rows:
		key = (r["ch"], r["canid"] & r["mask"])
		if r["symbol"] in seen_sym:
			problems.append(("duplicate", "CanIf RX", r["symbol"],
			                 "同一 PDU 在表里出现两次（通道 %d）" % r["ch"]))
		seen_sym[r["symbol"]] = True
		if key in seen_id:
			problems.append(("id-conflict", "CanIf RX", r["symbol"],
			                 "与 %s 撞 ID/掩码（ch%d 0x%08X/0x%08X）"
			                 % (seen_id[key], r["ch"], r["canid"], r["mask"])))
		else:
			seen_id[key] = r["symbol"]

	# 注：不做"CanIf 每条报文是否在 PduR 有路径"的符号级检查 —— PduR 只有
	# 少数几条**共享路径**（如 PDUR_CANIF_TO_COM_RX=7），48 条 RX 报文复用
	# 同一条路径、靠 PDU id 区分。按符号查会得到 48 个假阳性。

	print("Com 宏 %d 个 / CanIf 宏 %d 个 / CanIf RX 表 %d 条 / PduR 路径 %d 条"
	      % (len(com_syms), len(canif_syms), len(rows), total))

	if problems:
		print("\n| 类型 | 位置 | 符号 | 说明 |")
		print("|---|---|---|---|")
		for kind, where, sym, detail in problems:
			print("| %s | %s | %s | %s |" % (kind, where, sym, detail))
		print("\n[FAIL] 共 %d 处不一致。" % len(problems))
		return 0 if args.warn else 1

	print("\n[PASS] 无重复、无悬空引用、无 ID 冲突、路由索引一致。")
	return 0


# ================================ [ 入口 ] ================================


def main():
	ap = argparse.ArgumentParser(
		description="like_as 配置工具链入口（generate 会写文件，其余只读）")
	sub = ap.add_subparsers(dest="cmd", required=True)

	v = sub.add_parser("validate", help="已退役：客户 DBC 不随仓库分发，DBC 导入已退役；真源为 YAML")
	v.add_argument("--warn", action="store_true", help="（保留参数，已退役）")
	v.set_defaults(func=cmd_validate)

	g = sub.add_parser("generate", help="调新工具生成七层配置 + 静态复核")
	g.add_argument("--force", action="store_true", help="（保留参数）忽略缓存强制重新生成")
	g.set_defaults(func=cmd_generate)

	s = sub.add_parser("sync", help="构建前置门禁：配置未变则跳过生成")
	s.add_argument("--force", action="store_true", help="忽略指纹强制重新生成")
	s.add_argument("--check", action="store_true", help="只报告判定，不生成、不写状态")
	s.set_defaults(func=cmd_sync)

	c = sub.add_parser("check-pdu", help="三方 PDU 注册一致性（只读）")
	c.add_argument("--warn", action="store_true", help="有不一致也返回 0")
	c.set_defaults(func=cmd_check_pdu)

	i = sub.add_parser("import-dbc", help="已退役：客户 DBC 不随仓库分发；如需 DBC 导入需另立任务")
	i.add_argument("--dbc", default=None, help="（保留参数，已退役）")
	i.set_defaults(func=cmd_import)

	a = ap.parse_args()
	return a.func(a)


if __name__ == "__main__":
	sys.exit(main())
