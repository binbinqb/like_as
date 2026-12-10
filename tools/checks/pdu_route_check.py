#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""PduR 路由表逐项核对：50 条路径的模块 / 句柄 / API / 索引。

## 为什么需要它

`PduR_Cfg.c` 的三张表是**按宏值下标对齐**的扁平数组：

	PduR_SrcPdu[PDUR_xxx]       发起方端点
	PduR_DstPdu[PDUR_xxx][1]    目的方端点（1 对 1）
	PduR_RoutingPaths[PDUR_xxx] 把上面两组指针绑在一起

`config.py check-pdu` 只保证"宏值不重复、索引不越界"。但**语义**仍然靠人：

- Src 的 `module` 与 `api` 表是否一致（写成 `PDUR_MODULE_COM` 却挂 `&PduR_CanIfApi`，
  编得过、跑起来调错函数）；
- TX 路径的 **Dest 句柄必须是 CanIf 的 PDU 号**，RX 路径的 **Dest 句柄必须是
  Com 的 IPdu 下标** —— 两套编号同形不同义，填错不报错、只表现为"发不出/解错包"。

本脚本把这三件事变成断言。它只读源码与配置，不编译、不上板。

## 数据源

P6a-2 起不再读旧 `Can.json` / `PduR.json`：真源是 `config/can.yaml` +
`config/pduR.yaml`（用 `tools/new_config_tool` 的 `model*.py` 加载，与生成器
同一份模型），断言的另一端仍是生成物 `PduR_Cfg.c/h`、`CanIf_Cfg.h`、`Com_Cfg.h`。

## 检查项

| # | 断言 |
|---|---|
| C1 | 三张表条目数 == `PDUR_NUM_ROUTING_PATHS` == 宏个数 |
| C2 | 宏值覆盖 0..N-1，无空洞、无重复 |
| C3 | 每条路径 Src/Dst 的 `module` 与所挂 `&PduR_*Api` 一致 |
| C4 | 诊断/NM 前 6 条（0~5）的 Src/Dst 模块与句柄固定语义 |
| C5 | TX 路径：Src == Com 的 `COM_<suffix>`；Dest == can.yaml CAN1 TX 清单里的 CanIf PDU 号 |
| C6 | RX 路径：Dest == Com 的 `COM_<suffix>` |
| C7 | `pduR.yaml` 手工段计数与两条测试路径（`PDUR_CANTEST_TX/RX_TEST`）的端点语义 |
| C8 | `RoutingPaths[i]` 引用的两个宏值都等于 i |

用法：
	python tools/checks/pdu_route_check.py
	python tools/checks/pdu_route_check.py --verbose

@author binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import PROJECT_REL
from tools.new_config_tool import model as can_model
from tools.new_config_tool import model_pdur as pdur_model
import argparse
import io
import os
import re
import sys

ROOT = _ROOT
CFG = os.path.join(ROOT, *PROJECT_REL.split("/"), "config")
PDUR_C = os.path.join(CFG, "PduR_Cfg.c")
PDUR_H = os.path.join(CFG, "PduR_Cfg.h")
COM_H = os.path.join(CFG, "Com_Cfg.h")
CANIF_H = os.path.join(CFG, "CanIf_Cfg.h")
CAN_YAML = os.path.join(CFG, "can.yaml")
PDUR_YAML = os.path.join(CFG, "pduR.yaml")

# module 枚举 → 该模块必须挂的 API 表名
API_OF_MODULE = {
	"PDUR_MODULE_CANTP": "PduR_CanTpApi",
	"PDUR_MODULE_DCM": "PduR_DcmApi",
	"PDUR_MODULE_CANIF": "PduR_CanIfApi",
	"PDUR_MODULE_CANNM": "PduR_CanNmApi",
	"PDUR_MODULE_COM": "PduR_ComApi",
}

# 诊断/NM 固定语义：(src_module, src_h, dst_module, dst_h)
FIXED_PATHS = {
	0: ("PDUR_MODULE_CANTP", 0, "PDUR_MODULE_DCM", 0),
	1: ("PDUR_MODULE_DCM", 0, "PDUR_MODULE_CANTP", 0),
	2: ("PDUR_MODULE_CANIF", 0, "PDUR_MODULE_CANTP", 0),
	3: ("PDUR_MODULE_CANTP", 0, "PDUR_MODULE_CANIF", 0),
	4: ("PDUR_MODULE_CANIF", 0, "PDUR_MODULE_CANNM", 0),
	5: ("PDUR_MODULE_CANNM", 0, "PDUR_MODULE_CANIF", 0),
}

# 手工测试路径（旧 PduR.json `manualPaths.tx/rx` 的两条，迁到 pduR.yaml 的显式路由）：
# (路径宏, 期望 pathId, src 模块, src 宏, dst 模块, dst 宏)。src/dst 为 None 表示数字句柄。
MANUAL_TEST_PATHS = [
	("PDUR_CANTEST_TX_TEST", 48, "COM", "COM_CANTEST_TX_TEST", "CANIF", "CANIF_TX_COM_TEST"),
	("PDUR_CANTEST_RX_TEST", 49, "CANIF", None, "COM", "COM_CANTEST_RX_TEST"),
]

results = []


def check(name, ok, detail=""):
	results.append((name, ok, detail))


def read(path):
	with io.open(path, encoding="utf-8") as f:
		return f.read()


def macros(path, prefix):
	"""读 `#define NAME (12u)` / `(12u)` / `12` 两种写法。"""
	out = {}
	pat = re.compile(r"^#define\s+(%s\w*)\s+\(?(\d+)u?\)?\s*$" % re.escape(prefix), re.M)
	for m in pat.finditer(read(path)):
		out[m.group(1)] = int(m.group(2))
	return out


def region(text, anchor):
	"""取 `anchor` 起始到下一个 `};` 之间的文本。"""
	i = text.index(anchor)
	j = text.index("\n};", i)
	return text[i:j]


def parse_src(text):
	"""SrcPdu：每项三个字段（module, handle, api）。"""
	reg = region(text, "static const PduR_PduType PduR_SrcPdu[")
	pat = re.compile(
		r"\{\s*(PDUR_MODULE_\w+)\s*,\s*(\(PduIdType\))?\s*([A-Za-z_]\w*|\d+u?)\s*,"
		r"\s*&(PduR_\w+Api)\s*\}")
	return [(m.group(1), m.group(3), m.group(4)) for m in pat.finditer(reg)]


def parse_dst(text):
	"""DstPdu：`{ { module, handle, api } },`"""
	reg = region(text, "static const PduR_PduType PduR_DstPdu[")
	pat = re.compile(
		r"\{\s*\{\s*(PDUR_MODULE_\w+)\s*,\s*(\(PduIdType\))?\s*([A-Za-z_]\w*|\d+u?)\s*,"
		r"\s*&(PduR_\w+Api)\s*\}\s*\}")
	return [(m.group(1), m.group(3), m.group(4)) for m in pat.finditer(reg)]


def parse_paths(text):
	"""RoutingPaths：每项里的 SrcPdu[...] / DstPdu[...] 宏名。"""
	reg = region(text, "static const PduR_RoutingPathType PduR_RoutingPaths[")
	blocks = reg.split("\t{")[1:]
	out = []
	for b in blocks:
		ms = re.search(r"&PduR_SrcPdu\[(\w+)\]", b)
		md = re.search(r"PduR_DstPdu\[(\w+)\]", b)
		if ms and md:
			out.append((ms.group(1), md.group(1)))
	return out


def resolve(expr, tables):
	"""把句柄表达式解析成整数。"""
	expr = expr.strip()
	if expr.endswith("u"):
		expr = expr[:-1]
	if expr.isdigit():
		return int(expr)
	for t in tables:
		if expr in t:
			return t[expr]
	return None


def load_truth():
	"""加载 YAML 真源（can.yaml + pduR.yaml），复用生成器的数据模型。"""
	can = can_model.load(CAN_YAML)
	pdur = pdur_model.load(PDUR_YAML)
	pdur.validate()
	# CAN1 的 TX 邮箱表：canIfMacro → 邮箱名。PduR 的 TX Dest 必须落在这一组里。
	can1_tx = {}
	for ch in can.channels:
		if ch.index != 1:
			continue
		for box in ch.mailboxes:
			if box.is_tx and box.can_if_macro:
				can1_tx[box.can_if_macro] = box.name
	return can, pdur, can1_tx


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--verbose", action="store_true", help="打印每条路径")
	a = ap.parse_args()

	try:
		_can, pdur, can1_tx = load_truth()
	except Exception as exc:  # noqa: BLE001  YAML 坏了要给出可读失败，而不是栈
		print("== PduR 路由表核对 ==")
		print("  [FAIL] 加载 YAML 真源：%s" % exc)
		print("-- 1 项断言，1 项失败")
		return 1

	text = read(PDUR_C)
	hdr = macros(PDUR_H, "PDUR_")
	com = macros(COM_H, "COM_")
	canif = macros(CANIF_H, "CANIF_")
	tables = (hdr, com, canif)

	src = parse_src(text)
	dst = parse_dst(text)
	paths = parse_paths(text)

	# 路径宏 = 除三个"计数/汇总"宏以外的 PDUR_*。
	# ⚠ 不能只按前缀筛：`PDUR_MANUAL_PATHS` 的值恰好也是 8，会把路径 8
	# （`PDUR_CAN1_BCM_LCSF_TX`）从反查表里挤掉，表现为"6 条 TX 只查到 5 条"。
	COUNTERS = ("PDUR_MANUAL_PATHS", "PDUR_CAN1_PATHS", "PDUR_NUM_ROUTING_PATHS")
	path_macros = {k: v for k, v in hdr.items()
	               if k.startswith("PDUR_") and k not in COUNTERS}
	n_macro = len(path_macros)
	n_total = hdr.get("PDUR_NUM_ROUTING_PATHS")
	if n_total is None:
		n_total = hdr.get("PDUR_MANUAL_PATHS", 0) + hdr.get("PDUR_CAN1_PATHS", 0)

	routes = {route.id: route for route in pdur.routes}

	print("== PduR 路由表核对 ==")
	print("  宏 %d 个 / SrcPdu %d / DstPdu %d / RoutingPaths %d / 总数宏 %d"
	      % (n_macro, len(src), len(dst), len(paths), n_total))
	print("  真源 pduR.yaml：%d 条路由（手工段 %d 条）"
	      % (len(pdur.routes), pdur.manual_paths))

	check("C1 三张表条目数与总数宏一致",
	      len(src) == len(dst) == len(paths) == n_total == n_macro,
	      "src=%d dst=%d paths=%d num=%s macro=%d"
	      % (len(src), len(dst), len(paths), n_total, n_macro))

	# 条目数不对时，后面的逐条断言没有意义：直接收工。
	# 曾在这里吃过 IndexError（注入缺陷把一条记录改坏），栈会盖掉"到底哪条坏了"的信息。
	if len(src) != len(dst):
		print("\n  表长不一致，跳过逐条核对")
		for name, ok, detail in results:
			print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
		print("-- %d 项断言，1 项失败" % (len(results) + 1))
		return 1

	# C2：路径宏值覆盖 0..N-1
	path_ids = sorted(path_macros.values())
	check("C2 宏值覆盖 0..N-1 无空洞无重复",
	      path_ids == list(range(n_total)),
	      "缺失=%s 重复=%s"
	      % ([i for i in range(n_total) if i not in path_ids],
	         [v for v in set(path_ids) if path_ids.count(v) > 1]))

	# 反查：宏值 → 名字（只用路径宏，避免计数宏撞值）
	id2name = {}
	for k, v in path_macros.items():
		id2name.setdefault(v, []).append(k)

	# C3：module ↔ api
	bad = []
	for i, (mod, h, api) in enumerate(src):
		if API_OF_MODULE.get(mod) != api:
			bad.append("path%d src %s/%s" % (i, mod, api))
	for i, (mod, h, api) in enumerate(dst):
		if API_OF_MODULE.get(mod) != api:
			bad.append("path%d dst %s/%s" % (i, mod, api))
	check("C3 每条路径 module 与 &PduR_*Api 一致", not bad, "; ".join(bad[:4]))

	# C4：前 6 条固定语义
	bad = []
	for i, exp in FIXED_PATHS.items():
		if i >= len(src):
			bad.append("path%d 缺失" % i)
			continue
		smod, sh, dmod, dh = exp
		if src[i][0] != smod or resolve(src[i][1], tables) != sh:
			bad.append("path%d src %s/%s ≠ %s/%d"
			           % (i, src[i][0], src[i][1], smod, sh))
		if dst[i][0] != dmod or resolve(dst[i][1], tables) != dh:
			bad.append("path%d dst %s/%s ≠ %s/%d"
			           % (i, dst[i][0], dst[i][1], dmod, dh))
	check("C4 诊断/NM 六条路径语义固定", not bad, "; ".join(bad[:4]))

	# C5/C6：YAML 真源（pduR.yaml 端点 + can.yaml TX 清单）与生成物对账。
	# 口径沿用旧 JSON 版：TX 的 Src 必须是 Com 的 `COM_<suffix>`，Dest 必须是
	# CanIf 的 TX PDU；RX 的 Dest 必须是 Com 的 `COM_<suffix>`。字段来源换成 YAML 后，
	# 还要断言 YAML 写的宏在生成头里真实存在 —— 这是旧版"宏必须存在"的保留。
	bad_tx, bad_rx, checked_tx, checked_rx = [], [], 0, 0
	for i in range(n_total):
		name = id2name.get(i, ["?"])[0]
		if not name.startswith("PDUR_CAN1_"):
			continue
		suffix = name[len("PDUR_"):]          # CAN1_XXX_TX / CAN1_XXX_RX
		want_com = com.get("COM_" + suffix)
		route = routes.get(i)
		if route is None or route.macro != name:
			bad_tx.append("%d pduR.yaml 缺路由或宏与 PduR_Cfg.h 不一致" % i)
			continue
		src_ep, dst_ep = route.src, route.dests[0]
		if name.endswith("_TX"):
			checked_tx += 1
			# Src：Com 的该 IPdu（YAML 写宏、宏在 Com_Cfg.h、生成值一致）
			if src_ep.module != "COM" or src_ep.pdu != "COM_" + suffix:
				bad_tx.append("%d Src yaml=%s/%s ≠ COM/COM_%s"
				              % (i, src_ep.module, src_ep.pdu, suffix))
			elif want_com is None:
				bad_tx.append("%d COM_%s 未在 Com_Cfg.h 定义" % (i, suffix))
			elif src[i][0] != "PDUR_MODULE_COM" or resolve(src[i][1], tables) != want_com:
				bad_tx.append("%d Src %s/%s ≠ COM/%s"
				              % (i, src[i][0], src[i][1], want_com))
			# Dest：CanIf 的 TX PDU（can.yaml CAN1 TX 清单 → 生成头 → 生成 C）
			canif_macro = dst_ep.pdu if isinstance(dst_ep.pdu, str) else None
			if dst_ep.module != "CANIF" or canif_macro is None:
				bad_tx.append("%d Dest yaml=%s/%s 不是 CanIf PDU 宏"
				              % (i, dst_ep.module, dst_ep.pdu))
			elif canif_macro not in can1_tx:
				bad_tx.append("%d %s 不在 can.yaml 的 CAN1 TX 清单" % (i, canif_macro))
			elif canif_macro not in canif:
				bad_tx.append("%d %s 未在 CanIf_Cfg.h 定义" % (i, canif_macro))
			elif dst[i][0] != "PDUR_MODULE_CANIF" or resolve(dst[i][1], tables) != canif[canif_macro]:
				bad_tx.append("%d Dst %s/%s ≠ %s(%s)"
				              % (i, dst[i][0], dst[i][1], canif_macro, canif[canif_macro]))
		else:
			checked_rx += 1
			if dst_ep.module != "COM" or dst_ep.pdu != "COM_" + suffix:
				bad_rx.append("%d Dst yaml=%s/%s ≠ COM/COM_%s"
				              % (i, dst_ep.module, dst_ep.pdu, suffix))
			elif want_com is None:
				bad_rx.append("%d COM_%s 未在 Com_Cfg.h 定义" % (i, suffix))
			elif dst[i][0] != "PDUR_MODULE_COM" or resolve(dst[i][1], tables) != want_com:
				bad_rx.append("%d Dst %s/%s ≠ COM/%s"
				              % (i, dst[i][0], dst[i][1], want_com))
		if a.verbose:
			print("  %2d %-40s src=%s/%-24s dst=%s/%s"
			      % (i, name, src[i][0], src[i][1], dst[i][0], dst[i][1]))

	check("C5 CAN1 TX 路径：Src=Com 句柄、Dest=CanIf PDU 号（%d 条）" % checked_tx,
	      not bad_tx, "; ".join(bad_tx[:4]))
	check("C6 CAN1 RX 路径：Dest=Com IPdu 下标（%d 条）" % checked_rx,
	      not bad_rx, "; ".join(bad_rx[:4]))

	# C7：手工段。pduR.yaml 的 `manualPaths` 是手工段条数（诊断/NM），两条测试路径
	# （PDUR_CANTEST_TX/RX_TEST）在 YAML 里是显式路由；旧 PduR.json 的
	# manualPaths.tx/rx 就是这两条，断言口径不变：句柄与配置里写的宏一致。
	bad = []
	if pdur.manual_paths != hdr.get("PDUR_MANUAL_PATHS"):
		bad.append("pduR.yaml manualPaths=%d ≠ PDUR_MANUAL_PATHS=%s"
		           % (pdur.manual_paths, hdr.get("PDUR_MANUAL_PATHS")))
	for macro, want_id, smod, spdu, dmod, dpdu in MANUAL_TEST_PATHS:
		route = next((r for r in pdur.routes if r.macro == macro), None)
		if route is None:
			bad.append("%s 不在 pduR.yaml" % macro)
			continue
		mid = hdr.get(macro)
		if mid is None:
			bad.append("%s 未在 PduR_Cfg.h 定义" % macro)
			continue
		if route.id != want_id or mid != want_id:
			bad.append("%s id yaml=%d hdr=%d ≠ %d" % (macro, route.id, mid, want_id))
			continue
		got_src, got_dst = route.src, route.dests[0]
		if got_src.module != smod or _expect_pdu(got_src.pdu, spdu) is False:
			bad.append("%s Src yaml=%s/%s" % (macro, got_src.module, got_src.pdu))
		if got_dst.module != dmod or _expect_pdu(got_dst.pdu, dpdu) is False:
			bad.append("%s Dst yaml=%s/%s" % (macro, got_dst.module, got_dst.pdu))
		# 生成物与 YAML 一致（句柄按端点模块查对应宏表）
		ok_src = (src[mid][0] == "PDUR_MODULE_" + smod
		          and resolve(src[mid][1], tables) == _macro_value(smod, spdu, com, canif))
		ok_dst = (dst[mid][0] == "PDUR_MODULE_" + dmod
		          and resolve(dst[mid][1], tables) == _macro_value(dmod, dpdu, com, canif))
		if not ok_src:
			bad.append("%s 生成 Src ≠ yaml" % macro)
		if not ok_dst:
			bad.append("%s 生成 Dst ≠ yaml" % macro)
	check("C7 手工段计数与两条测试路径（%d 条）" % len(MANUAL_TEST_PATHS),
	      not bad, "; ".join(bad[:4]))

	# C8：RoutingPaths[i] 引用的宏值 == i
	bad = []
	for i, (ms, md) in enumerate(paths):
		vs = hdr.get(ms)
		vd = hdr.get(md)
		if vs != i or vd != i:
			bad.append("paths[%d] → %s(%s)/%s(%s)" % (i, ms, vs, md, vd))
	check("C8 RoutingPaths 下标与引用宏值一致", not bad, "; ".join(bad[:4]))

	# ---- 汇总 ----
	print()
	fail = 0
	for name, ok, detail in results:
		print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
		if not ok:
			print("         %s" % detail)
			fail += 1
	print("-- %d 项断言，%d 项失败" % (len(results), fail))
	return 1 if fail else 0


def _expect_pdu(got, want):
	"""YAML 端点 pdu 与期望值比较（None 表示数字句柄 0）。"""
	if want is None:
		return isinstance(got, int) and got == 0
	return got == want


def _macro_value(module, macro, com, canif):
	"""端点模块 + 宏名 → 生成头里的数值；数字端点返回 0。"""
	if macro is None:
		return 0
	if module == "COM":
		return com.get(macro)
	if module == "CANIF":
		return canif.get(macro)
	return None


if __name__ == "__main__":
	sys.exit(main())
