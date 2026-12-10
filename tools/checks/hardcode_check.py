#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    hardcode_check.py
@brief   02.5 的守卫：项目参数不许再写回通用脚本

@details @section HC_WHY 为什么要专门写个检查
         `PF_TO_MB` / `TX_MAP` / `ID_BASE` / `"BCM"` 这些常量已经从
         `sync_canif.py` / `sync_pdur.py` 搬进 `config/can.yaml`（旧版是
         `Can.json`，P6a-2 已删）。但"搬走"和"不会再搬回来"是两件事：
         下一个人加一条发送报文时，最省事的做法就是在脚本里再写一个 dict。

         这个脚本做两件事：

         1. **字面量守卫**：通用脚本里出现"数字常量表"或写死的节点名 → 失败
         2. **配置与产物对账**：`can.yaml` 里列的每个宏必须在生成头文件里真实存在，
            且 TX 计数与生成头的 HTH 维数一致
            （防止 YAML 与生成物脱节，那比没有配置更糟）

@note    测试脚本（`*_check.py`、`m*.py`）允许出现项目常量：它们本来就是
         针对这个项目的期望值，不是通用工具。

@par     旧 JSON 断言的退役说明（P6a-2）
         - `Can.json` 含 `pdurIdBase`：编号起点不再由"基础值 + 偏移"计算，
           `pduR.yaml` 每条路由显式写 `id`（连续性由 `pdu_route_check` C1/C2 校验）。
           该结构断言退役，换成"can.yaml TX 计数 == CAN_HW_HOH_NUM"。
         - `Can.json` 含 `txPdus`：DBC 短名 → CanIf/PduR 宏的映射不再单列，
           改由 `canif.yaml` 的 `tx` 条目（`dbc`/`short`/`pdurMacro`）与
           `pduR.yaml` 的显式 `dests` 承担；结构断言换成"TX 邮箱必须带 canIfMacro"。
         - `Can.json` 含 `channels`：换成 `can.yaml` 的通道索引/邮箱表结构断言。

@author  binbina
@version V2.0.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：字面量守卫 + 宏存在性对账 |
| V2.0.0 | 2026-12-10 | binbina | P6a-2：Can.json 断言迁移到 can.yaml/canif.yaml + 生成头 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import PROJECT_REL
from tools.new_config_tool import model as can_model
from tools.new_config_tool import model_canif as canif_model
import io
import os
import re
import sys

ROOT = _ROOT
CFG = os.path.join(ROOT, *PROJECT_REL.split("/"), "config")
CAN_YAML = os.path.join(CFG, "can.yaml")
CANIF_YAML = os.path.join(CFG, "canif.yaml")

#: 通用工具：这些文件里不许出现项目常量
GUARDED = [
	"tools/config/sync_canif.py",
	"tools/config/sync_pdur.py",
]

PASS = 0
FAIL = 0


def check(cond, what, detail=""):
	global PASS, FAIL
	if cond:
		PASS += 1
		print("  PASS  %s" % what)
	else:
		FAIL += 1
		print("  FAIL  %s   %s" % (what, detail))


def read(rel):
	with io.open(os.path.join(ROOT, rel), encoding="utf-8") as f:
		return f.read()


def main():
	print("== 02.5 硬编码守卫（真源 YAML + 生成物）==")

	# 1) 字面量守卫
	bad = []
	for rel in GUARDED:
		s = read(rel)
		# 数字键的字典 = 项目映射表（允许从 YAML 推导的推导式）
		if re.search(r"PF_TO_MB\s*=\s*\{\s*(0x[0-9A-Fa-f]+|\d+)\s*:", s):
			bad.append((rel, "PF_TO_MB 数字表"))
		if re.search(r"ID_BASE\s*=\s*\d+", s):
			bad.append((rel, "ID_BASE 数字常量"))
		if re.search(r'"BCM"', s):
			bad.append((rel, "写死节点名 BCM"))
		if re.search(r"CANIF_TX_MAP\s*=\s*\{\s*\"", s):
			bad.append((rel, "CANIF_TX_MAP 字面表"))

	check(not bad, "通用脚本无项目常量",
	      "；".join("%s:%s" % x for x in bad))

	# 2) can.yaml 结构（旧 Can.json 的 channels 断言迁移到这里）
	try:
		can_cfg = can_model.load(CAN_YAML)
		canif_cfg = canif_model.load(CANIF_YAML)
	except Exception as exc:  # noqa: BLE001  YAML 坏了要给出可读失败，而不是栈
		check(False, "can.yaml/canif.yaml 可加载", str(exc))
		print("\n%d passed, %d failed" % (PASS, FAIL))
		return 1

	indexes = [ch.index for ch in can_cfg.channels]
	check(indexes == list(range(len(indexes))),
	      "can.yaml 通道索引 0..N-1（%d 通道）" % len(indexes), str(indexes))

	tx_boxes = [box for ch in can_cfg.channels for box in ch.mailboxes if box.is_tx]
	no_macro = ["CAN%d mb%d" % (box.channel, box.mb) for box in tx_boxes
	            if not box.can_if_macro]
	check(not no_macro, "can.yaml 的 TX 邮箱都带 canIfMacro", ", ".join(no_macro))

	# 3) 计数一致：TX 邮箱数 == 生成头契约定长（旧 pdurIdBase/txPdus 结构断言的替代）
	hw_cfg = read(PROJECT_REL + "/config/Can_HwCfg.h")
	m = re.search(r"#define\s+CAN_HW_HOH_NUM\s+\(?(\d+)u?\)?", hw_cfg)
	check(m is not None and int(m.group(1)) == len(tx_boxes),
	      "can.yaml TX 邮箱数 == CAN_HW_HOH_NUM",
	      "yaml=%d hoh_num=%s" % (len(tx_boxes), m.group(1) if m else "缺失"))

	# 4) 宏存在性：YAML 说的名字必须真在生成头里
	canif_h = read(PROJECT_REL + "/config/CanIf_Cfg.h")
	pdur_h = read(PROJECT_REL + "/config/PduR_Cfg.h")
	miss = []
	# canIfMacro 在 can.yaml 的 TX 条目里；pdurMacro 在 canif.yaml 的 TX 条目里
	for box in tx_boxes:
		if box.can_if_macro and ("#define %s" % box.can_if_macro) not in canif_h:
			miss.append(box.can_if_macro)
	for tx in canif_cfg.tx_pdus:
		if tx.pdur_macro and ("#define %s" % tx.pdur_macro) not in pdur_h:
			miss.append(tx.pdur_macro)
	check(not miss, "can.yaml/canif.yaml 的宏都在生成头里", ", ".join(miss))

	# 5) 邮箱号必须真实存在于 Can_Cfg.c 的邮箱表
	can_c = read(PROJECT_REL + "/config/Can_Cfg.c")
	# PF 标签的邮箱号必须在 Can_Cfg.c 的 CAN1 邮箱表里真实存在
	pf_mbs = [(box.pf, box.mb) for ch in can_cfg.channels if ch.index == 1
	          for box in ch.mailboxes if box.pf is not None]
	miss_mb = ["pf%d->mb%d" % (pf, mb) for pf, mb in pf_mbs
	           if not re.search(r"\{\s*%du,.*?CAN_HW_MB_RX" % mb, can_c)]
	check(not miss_mb, "PF 标签的邮箱号都在 Can_Cfg.c 的 CAN1 表里", ", ".join(miss_mb))
	check(len(pf_mbs) == 7, "CAN1 有 7 个 PF 段邮箱", str(len(pf_mbs)))

	# 6) 波特率唯一来源：Can_Cfg 不许再有自己的一份 define
	can_h = read(PROJECT_REL + "/config/Can_Cfg.h")
	check("#define CAN_CFG_BAUDRATE" not in can_h, "Can_Cfg.h 无重复波特率定义")
	check("BOARD_CAN0_BITRATE" in can_c and "BOARD_CAN1_BITRATE" in can_c,
	      "Can_Cfg.c 使用 board.yaml 生成的波特率")

	# 7) 项目常量必须待在 YAML 真源里，不许回到通用脚本
	#
	# 这几条是 02.6 方案 B 的"防回退"：
	#   - shim 前缀 → canif.yaml 的 tx/rx 条目
	#   - 手工路径 → pduR.yaml 的显式 routes
	#   - DBC 路径 → 已退役（客户 DBC 不入库、导入器已删），这里只守"脚本里不出现 DBC 文件名"
	# 一旦有人图省事又写死回去，这里会立刻失败。
	sync_canif = read("tools/config/sync_canif.py")
	sync_pdur = read("tools/config/sync_pdur.py")
	check("CanIfCfg_RxPduR_CAN1_" not in sync_canif,
	      "sync_canif 不再写死 shim 前缀（应在 canif.yaml）")
	check('"PDUR_CANTEST_TX_TEST"' not in sync_pdur,
	      "sync_pdur 不再写死手工路径（应在 pduR.yaml 的 routes）")
	check('"can1.dbc"' not in sync_pdur,
	      "sync_pdur 不再写死 DBC 文件名（DBC 导入已退役）")

	print("\n%d passed, %d failed" % (PASS, FAIL))
	return 0 if FAIL == 0 else 1


if __name__ == "__main__":
	sys.exit(main())
