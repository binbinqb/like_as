# -*- coding: utf-8 -*-
"""从已入库的 CanIf_Cfg.c/h 反向提取数据模型。

为什么从注释/表格里抠：CAN1 的 34 条 RX 原本由 can1.dbc 生成，DBC 已不在库，
旧生成器无法重跑；入库的 C 文件是当前唯一可信事实。提取完成后，新工具用
canif.yaml 渲染同样的表，再用数据级比对证明"迁移无损"。
"""

import re

import model_canif as canif

RX_SHIM_RE = re.compile(
	r"static void (CanIfCfg_RxPduR_CAN1_(\w+))\(PduIdType RxPduId,"
	r" const PduInfoType \*PduInfoPtr\)\s*\{[^}]*?"
	r"PduR_CanIfRxIndication\(\(PduIdType\)(\w+), PduInfoPtr\);", re.S)

TX_SHIM_RE = re.compile(
	r"static void (CanIfCfg_TxPduR_CAN1_(\w+))\(PduIdType TxPduId,"
	r" Std_ReturnType result\)\s*\{[^}]*?"
	r"PduR_CanIfTxConfirmation\(\(PduIdType\)(\w+), result\);[^}]*?\}"
	r"\s*/\* (\S+) → (\w+) \*/", re.S)

RX_ENTRY_RE = re.compile(
	r"\{\s*(\w+),\s*(CANIF_RX_\w+),\s*0x([0-9A-Fa-f]+)u,"
	r"\s*0x([0-9A-Fa-f]+)u,\s*(\d+)u\s*,?\s*\}")

TX_ENTRY_RE = re.compile(
	r"\{\s*(\w+),\s*(CANIF_TX_\w+),\s*0x([0-9A-Fa-f]+)u,"
	r"\s*(NULL|[^,]+?),\s*(\d+)u,\s*CANIF_CHL_CAN(\d)\s*,?\s*\}")

COMMENT_RE = re.compile(r"/\*.*?\*/", re.S)


def strip_comments(text):
	return COMMENT_RE.sub("", text)


def extract(cfg_c_path, cfg_h_path):
	with open(cfg_c_path, encoding="utf-8") as stream:
		cfg_c = stream.read()
	with open(cfg_h_path, encoding="utf-8") as stream:
		cfg_h = stream.read()

	# ---- 头文件：生成块里的 RX 宏 + 总数；全文里的 TX 宏 ----
	block_h = _block(cfg_h, canif.MARK_BEGIN, canif.MARK_END)
	macros = re.findall(r"#define (CANIF_RX_CAN1_\w+)\s+\((\d+)u\)\s+/\*\*< (0x[0-9A-Fa-f]+) \*/",
	                    block_h)
	rx_num = int(re.search(r"#define CANIF_RX_CAN1_NUM\s+\((\d+)u\)", block_h).group(1))
	rx_total = int(re.search(r"#define CANIF_RX_PDU_NUM\s+\((\d+)u\)", cfg_h).group(1))
	tx_macros = dict((name, int(num)) for name, num in
	                 re.findall(r"#define (CANIF_TX_\w+)\s+\((\d+)u\)", cfg_h))

	# ---- C 文件：shim 映射 + 两张表 ----
	block_c = _block(cfg_c, canif.MARK_BEGIN, canif.MARK_END)
	rx_shims = {}
	for whole, suffix, pdur in RX_SHIM_RE.findall(block_c):
		rx_shims[whole] = (suffix, pdur)

	tx_shims = {}
	for whole, suffix, pdur, dbc, macro in TX_SHIM_RE.findall(block_c):
		tx_shims[macro] = (suffix, pdur, dbc)

	rx_entries = []
	for fn, macro, canid, mask, hoh in RX_ENTRY_RE.findall(strip_comments(block_c)):
		suffix, pdur = rx_shims.get(fn, ("", None))
		rx_entries.append({
			"macro": macro, "name": suffix, "pduId": None,
			"canid": "0x%08X" % int(canid, 16), "mask": "0x%08X" % int(mask, 16),
			"hoh": int(hoh), "rxInd": fn, "pdurMacro": pdur,
		})

	rx_id_of = dict((macro, int(num)) for macro, num, _cid in macros)
	rx_canid_of = dict((macro, int(cid, 16)) for macro, _num, cid in macros)
	for entry in rx_entries:
		entry["pduId"] = rx_id_of[entry["macro"]]

	# 头文件里的宏顺序即编号顺序；用它兜底校验表格顺序
	header_order = [macro for macro, _num, _cid in macros]
	if [entry["macro"] for entry in rx_entries] != header_order:
		raise SystemExit("CAN1 RX：表格顺序与头文件宏顺序不一致")

	# ---- TX 表 ----
	tx_block = _block(cfg_c, canif.TX_BEGIN, canif.TX_END)
	tx_entries = []
	for fn, macro, canid, p_canid, hoh, controller in TX_ENTRY_RE.findall(
			strip_comments(tx_block)):
		if macro not in tx_macros:
			raise SystemExit("TX %s 在头文件里没有编号" % macro)
		if p_canid.strip() != "NULL":
			raise SystemExit("TX %s 使用了动态 ID，当前模型未支持" % macro)
		suffix, pdur, dbc = tx_shims.get(macro, (None, None, None))
		entry = {
			"macro": macro, "pduId": tx_macros[macro], "canid": "0x%X" % int(canid, 16),
			"hoh": int(hoh), "controller": int(controller),
			"txConfirm": fn, "pdurMacro": pdur, "dbc": dbc, "short": suffix,
		}
		tx_entries.append(entry)

	tx_entries.sort(key=lambda item: item["pduId"])
	return {
		"rxPduNum": rx_total,
		"rxCan1": rx_entries,
		"tx": tx_entries,
		"rxCan1Num": rx_num,
		"rxPduIdBase": rx_entries[0]["pduId"],
	}


def _block(text, begin, end):
	a = text.index(begin) + len(begin)
	b = text.index(end)
	return text[a:b]


def to_model(data):
	rx = [canif.RxPdu(item, i) for i, item in enumerate(data["rxCan1"])]
	tx = [canif.TxPdu(item, i) for i, item in enumerate(data["tx"])]
	return canif.CanIfModel(rx, tx, data["rxPduNum"])
