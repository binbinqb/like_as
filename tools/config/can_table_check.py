#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    can_table_check.py
@brief   校验 `can.yaml` 与 `Can_Cfg.c` / `CanIf_Cfg.c` 的邮箱表 / HTH 表 / TX 表逐字段等价

@details 这个脚本存在的原因是 **生成器自己说自己对不算证据**。

          迁移要求"与现有手写配置逐项等价"，所以比对必须独立于渲染器：
          它解析的是 `Can_Cfg.c` / `CanIf_Cfg.c` 的**最终文本**（不管这些字节
          怎么写出来的），与 `can.yaml` 真源对账。于是它同时能证明两件事：

          | 阶段 | 跑一次 check 证明 |
          |------|-------------------|
          | 迁移前（C 仍手写） | YAML 忠实反映了现状 —— 迁移没漏条目、没抄错数 |
          | 迁移后（C 由生成器写） | 生成物与 YAML 一致 —— 生成器没写错 |

@note    刻意不做"文本 diff"：手写表用 `CAN_HW_ID_PF_EB` 宏、生成物用 `0x18EB0000u`，
          文本必然不同。**要等价的是字段值，不是字节**。
@note    掩码规则不再从旧生成器 import：统一用新配置工具 `model.Mailbox.hw_mask()`
          （标准帧 `(mask & 0x7FF) << 18`，扩展帧原样，TX 恒 0），与渲染器同源。

@author  binbina
@version V2.0.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：邮箱表 + HTH 表 |
| V2.0.0 | 2026-12-10 | binbina | P4-3：真源切 can.yaml，改用新工具 model 的掩码规则；补 TX 邮箱 canIfMacro 断言 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = _ROOT
sys.path.insert(0, HERE)

from tools.config.can_table_dump import (CANIF_C, CFG, CFG_C, HWCFG_H, load_macros,  # noqa: E402
                            parse_hohs, parse_table, parse_tx_pdus, strip_comments)
from tools.new_config_tool import model as can_model  # noqa: E402

CAN_YAML = os.environ.get("LIKEAS_CAN_YAML") or os.path.join(CFG, "can.yaml")

PASS = 0
FAIL = 0


def check(ok, what, detail=""):
	global PASS, FAIL
	if ok:
		PASS += 1
		print("  [ OK ] %s" % what)
	else:
		FAIL += 1
		print("  [FAIL] %s%s" % (what, ("  <- " + detail) if detail else ""))


def c_side():
	"""解析 `Can_Cfg.c` 的当前内容，返回 (两张邮箱表, HTH 表)。"""
	macros = load_macros(HWCFG_H)
	text = strip_comments(io.open(CFG_C, encoding="utf-8", errors="replace").read())
	return (parse_table(text, "CanHw_MsgCfgs0[", macros),
	        parse_table(text, "CanHw_MsgCfgs1[", macros),
	        parse_hohs(text, macros))


def main():
	can = can_model.load(CAN_YAML)
	by_ch = {channel.index: channel for channel in can.channels}

	c0, c1, hohs_c = c_side()

	print("== 邮箱表：can.yaml vs Can_Cfg.c ==")
	for ch, ctab in ((0, c0), (1, c1)):
		channel = by_ch.get(ch)
		jtab = channel.mailboxes if channel is not None else []
		jmap = {box.mb: box for box in jtab}
		cmap = {e["mb"]: e for e in ctab}

		check(set(jmap) == set(cmap),
		      "CAN%d 邮箱号集合一致" % ch,
		      "仅 YAML %s / 仅 C %s" % (sorted(set(jmap) - set(cmap)),
		                                sorted(set(cmap) - set(jmap))))

		for mb in sorted(set(jmap) & set(cmap)):
			box, c = jmap[mb], cmap[mb]
			# 掩码用硬件布局比较：标准帧在生成时会左移 18 位（与 SDK 的 ID 移位对齐），
			# 直接拿 YAML 语义值比会全部误报。规则唯一来源是新工具 model.hw_mask()。
			want = {
				"id":   box.can_id,
				"ext":  box.ext,
				"dir":  box.dir,
				"len":  box.len,
				"dlc":  box.dlc,
				"int":  box.int_enable,
				"mask": box.hw_mask(),
			}
			bad = {k: (c[k], v) for k, v in want.items() if c[k] != v}
			check(not bad, "CAN%d mb%-2u %-12s 字段一致" % (ch, mb, box.name),
			      "; ".join("%s: C=%r YAML=%r" % (k, a, b) for k, (a, b) in bad.items()))

	print("\n== HTH 表：can.yaml vs Can_Cfg.c ==")
	jh = []
	for channel in can.channels:
		for box in channel.mailboxes:
			if box.is_tx:
				jh.append((box.hth, channel.index, box.mb, box.can_id, box.dlc))
	jh.sort()
	ch_ = [(h["hth"], h["controller"], h["mb"], h["id"], h["dlc"]) for h in hohs_c]

	check(len(jh) == len(ch_), "HTH 条目数一致", "YAML %d / C %d" % (len(jh), len(ch_)))
	for a, b in zip(jh, ch_):
		check(a == b, "HTH%-2u 一致（CAN%u mb%u 0x%X）" % (a[0], a[1], a[2], a[3]),
		      "C=%r" % (b,))

	# ------------------------------------------------------------------
	# 语义断言：TX 邮箱的 intEnable 必须是 true
	#
	# `CanAc.c` 的 `s_txPending[]` 只在 **TX 完成中断** 里释放（另一处是 bus-off
	# 兜底）。TX 邮箱设成 int=false 的症状极隐蔽：**首帧能发出去**，之后
	# `Can_Write()` 永远返回 CAN_BUSY，上层只看到"周期报文不发、bTxRetry=1"。
	# 2026-11-18 在 mb11(NM_TX)/mb13(COM_TX) 上踩过一次（D-CAN-TXINT）。
	#
	# 这条断言与"YAML vs C 一致"是两件事：两边都写 false 也能全绿，
	# 但那样是**一致地错**。
	# ------------------------------------------------------------------
	print("\n== TX 邮箱的发送完成中断（语义断言）==")
	bad = []
	tx_boxes = []
	for channel in can.channels:
		for box in channel.mailboxes:
			if not box.is_tx:
				continue
			tx_boxes.append((channel.index, box))
			if not box.int_enable:
				bad.append("CAN%u mb%u %s" % (channel.index, box.mb, box.name))
	check(not bad,
	      "所有 TX 邮箱 intEnable=true（s_txPending 只在 TX 完成中断里释放）",
	      "关闭中断的 TX 邮箱：%s" % ", ".join(bad))

	macros = [box.can_if_macro for _ch, box in tx_boxes]
	check(all(macros), "所有 TX 邮箱都有 canIfMacro（txPduId 的唯一来源）",
	      "缺失：%s" % [box.name for _ch, box in tx_boxes if not box.can_if_macro])
	check(len(macros) == len(set(macros)), "TX 邮箱的 canIfMacro 唯一",
	      "重复：%s" % sorted({m for m in macros if macros.count(m) > 1}))

	print("\n== CanIf TX 表：can.yaml vs CanIf_Cfg.c ==")
	jt = []
	for channel in can.channels:
		for box in channel.mailboxes:
			if box.is_tx:
				jt.append({
					"hth": box.hth, "ctrl": channel.index,
					"txConfirm": box.tx_confirm,
					"txPduId": box.can_if_macro,
					"canid": box.can_id,
					"name": box.name,
				})
	jt.sort(key=lambda r: r["hth"])

	mac = load_macros(HWCFG_H)
	ct = parse_tx_pdus(strip_comments(io.open(CANIF_C, encoding="utf-8", errors="replace").read()), mac)

	check(len(jt) == len(ct), "TX 条目数一致", "YAML %d / C %d" % (len(jt), len(ct)))
	for a, b in zip(jt, ct):
		bad = []
		if a["txConfirm"] != b["txConfirm"]:
			bad.append("txConfirm: C=%s YAML=%s" % (b["txConfirm"], a["txConfirm"]))
		if a["txPduId"] != b["txPduId"]:
			bad.append("txPduId: C=%s YAML=%s" % (b["txPduId"], a["txPduId"]))
		if a["canid"] != b["canid"]:
			bad.append("canid: C=0x%X YAML=0x%X" % (b["canid"], a["canid"]))
		if a["hth"] != b["hoh"]:
			bad.append("hoh: C=%d YAML=%d" % (b["hoh"], a["hth"]))
		if a["ctrl"] != b["ctrl"]:
			bad.append("ctrl: C=%d YAML=%d" % (b["ctrl"], a["ctrl"]))
		if b["p_canid"] != "NULL":
			bad.append("p_canid 不是 NULL：%s" % b["p_canid"])
		check(not bad, "HTH%-2u %-12s 字段一致" % (a["hth"], a["name"]), "; ".join(bad))

	# txPduId 的编号必须与 hth 顺序一致：CanIf 按 txPduId 索引表，错一位就发错报文
	nums = [b["txPduIdNum"] for b in ct]
	check(nums == list(range(len(ct))), "txPduId 编号 0..N-1 与表序一致", str(nums))

	print("\n== 交叉校验 ==")
	# 1) CAN1 的 RX 段邮箱带的 pf 标签，必须覆盖 CanIf 生成需要的全部 PF
	pfs = {box.pf for channel in can.channels if channel.index == 1
	       for box in channel.mailboxes if box.pf is not None}
	check(len(pfs) == 7, "CAN1 RX 段 PF 标签 7 个", str(sorted(pfs)))

	# 2) Can_HwCfg.h 里仍存在的 ID 宏，值必须与 YAML 对应条目一致
	macros = load_macros(HWCFG_H)
	id_by_name = {}
	for channel in can.channels:
		for box in channel.mailboxes:
			id_by_name[box.name] = box.can_id
	mismatch = []
	for name, cid in id_by_name.items():
		macro = "CAN_HW_ID_" + name
		if macro in macros and macros[macro] != cid:
			mismatch.append("%s: 宏 0x%X / YAML 0x%X" % (macro, macros[macro], cid))
	check(not mismatch, "Can_HwCfg.h 的 ID 宏与 YAML 不冲突", "; ".join(mismatch))

	# 3) CAN_HW_HOH_NUM 必须等于 TX 邮箱条数。偏大不会报错——数组尾部补 0，
	#    而 0 条目正好是 {ctrl0, mb0, id0}，等于把 HTH0 覆盖成空邮箱。
	n_tx = len(tx_boxes)
	hoh = macros.get("CAN_HW_HOH_NUM")
	check(hoh == n_tx,
	      "CAN_HW_HOH_NUM == TX 邮箱数（%d）" % n_tx,
	      "宏里写的是 %s" % hoh)

	print("\n%d passed, %d failed" % (PASS, FAIL))
	return 0 if FAIL == 0 else 1


if __name__ == "__main__":
	sys.exit(main())
