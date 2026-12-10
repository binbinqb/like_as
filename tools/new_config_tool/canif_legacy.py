# -*- coding: utf-8 -*-
"""从已入库的 CanIf_Cfg.c/h 反向提取数据模型。

提取范围：CAN0 的 6 个 PduR shim + 21 条 RX 表项、CAN1 的 34 条 RX（含 shim）、
13 条 TX。canid/mask 在表里可能是 `CAN_HW_ID_*` 宏，按 `Can_HwCfg.h` 解析成数值。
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

CAN0_SHIM_RE = re.compile(
	r"static void (CanIfCfg_\w+?)\(PduIdType \w+,"
	r" (const PduInfoType \*PduInfoPtr|Std_ReturnType result)\)\s*\{[^}]*?"
	r"PduR_CanIf(RxIndication|TxConfirmation)\(\(PduIdType\)(\w+), \w+\);", re.S)

RX_ENTRY_RE = re.compile(
	r"\{\s*(\w+),\s*(CANIF_RX_\w+),\s*([^,]+?),\s*([^,]+?),\s*(\d+)u\s*,?\s*\}")

TX_ENTRY_RE = re.compile(
	r"\{\s*(\w+),\s*(CANIF_TX_\w+),\s*0x([0-9A-Fa-f]+)u,"
	r"\s*(NULL|[^,]+?),\s*(\d+)u,\s*CANIF_CHL_CAN(\d)\s*,?\s*\}")

COMMENT_RE = re.compile(r"/\*.*?\*/", re.S)
MACRO_RE = re.compile(r"#define\s+(CAN_HW_ID_\w+)\s+\((0x[0-9A-Fa-f]+)u\)")


def strip_comments(text):
	return COMMENT_RE.sub("", text)


def _block(text, begin, end):
	a = text.index(begin) + len(begin)
	b = text.index(end)
	return text[a:b]


def _resolve_token(token, macros, where):
	token = token.strip()
	if token.endswith("u"):
		token = token[:-1]
	try:
		return int(token, 0)
	except ValueError:
		pass
	if token in macros:
		return macros[token]
	raise canif.CanIfError("%s: 无法解析宏 %s" % (where, token))


def extract(cfg_c_path, cfg_h_path, hw_cfg_path):
	with open(cfg_c_path, encoding="utf-8") as stream:
		cfg_c = stream.read()
	with open(cfg_h_path, encoding="utf-8") as stream:
		cfg_h = stream.read()
	with open(hw_cfg_path, encoding="utf-8") as stream:
		macros = dict((name, int(value, 16))
		              for name, value in MACRO_RE.findall(stream.read()))

	# ---- 头文件：RX 宏编号 + 总数；TX 宏 ----
	macros_h = re.findall(r"#define (CANIF_RX_\w+)\s+\((\d+)u\)", cfg_h)
	rx_id_of = dict((name, int(num)) for name, num in macros_h)
	rx_total = int(re.search(r"#define CANIF_RX_PDU_NUM\s+\((\d+)u\)", cfg_h).group(1))
	rx_id_of["CANIF_RX_LED_CONTROL"] = rx_total - 1
	tx_macros = dict((name, int(num)) for name, num in
	                 re.findall(r"#define (CANIF_TX_\w+)\s+\((\d+)u\)", cfg_h))

	# ---- CAN0 shim（6 个，名字里不含 _CAN1_）----
	can0_shims = []
	for name, _sig, kind, pdur in CAN0_SHIM_RE.findall(cfg_c):
		if "_CAN1_" in name:
			continue
		can0_shims.append({
			"name": name,
			"kind": "rx" if kind == "RxIndication" else "tx",
			"pdurMacro": pdur,
		})
	if len(can0_shims) != 6:
		raise canif.CanIfError("CAN0 期望 6 个 shim，实际提取到 %d 个" % len(can0_shims))

	# ---- CAN1：shim 映射 ----
	block_c1 = _block(cfg_c, canif.MARK_BEGIN, canif.MARK_END)
	rx_shims = {}
	for whole, suffix, pdur in RX_SHIM_RE.findall(block_c1):
		rx_shims[whole] = (suffix, pdur)
	tx_shims = {}
	for whole, suffix, pdur, dbc, macro in TX_SHIM_RE.findall(block_c1):
		tx_shims[macro] = (suffix, pdur, dbc)

	# ---- CAN0 RX 表 ----
	start = cfg_c.index("static const CanIf_RxPduType CanIf_RxPdus_CAN0[] = {")
	end = cfg_c.index("\n};", start) + 3
	can0_text = strip_comments(cfg_c[start:end])
	rx_can0 = []
	for fn, macro, canid, mask, hoh in RX_ENTRY_RE.findall(can0_text):
		where = "CAN0 %s" % macro
		rx_can0.append({
			"macro": macro, "pduId": rx_id_of[macro],
			"canid": _resolve_token(canid, macros, where),
			"mask": _resolve_token(mask, macros, where),
			"hoh": int(hoh), "rxInd": fn,
		})

	# ---- CAN1 RX 表 ----
	rx_can1 = []
	for fn, macro, canid, mask, hoh in RX_ENTRY_RE.findall(strip_comments(block_c1)):
		suffix, pdur = rx_shims.get(fn, ("", None))
		where = "CAN1 %s" % macro
		rx_can1.append({
			"macro": macro, "name": suffix, "pduId": rx_id_of[macro],
			"canid": "0x%08X" % _resolve_token(canid, macros, where),
			"mask": "0x%08X" % _resolve_token(mask, macros, where),
			"hoh": int(hoh), "rxInd": fn, "pdurMacro": pdur,
		})
	block_h = _block(cfg_h, canif.MARK_BEGIN, canif.MARK_END)
	header_order = [macro for macro, _num in
	                re.findall(r"#define (CANIF_RX_CAN1_\w+)\s+\((\d+)u\)", block_h)
	                if macro != "CANIF_RX_CAN1_NUM"]
	if [entry["macro"] for entry in rx_can1] != header_order:
		raise canif.CanIfError("CAN1 RX：表格顺序与头文件宏顺序不一致")

	# ---- TX 表 ----
	tx_block = _block(cfg_c, canif.TX_BEGIN, canif.TX_END)
	tx_entries = []
	for fn, macro, canid, p_canid, hoh, controller in TX_ENTRY_RE.findall(
			strip_comments(tx_block)):
		if macro not in tx_macros:
			raise canif.CanIfError("TX %s 在头文件里没有编号" % macro)
		if p_canid.strip() != "NULL":
			raise canif.CanIfError("TX %s 使用了动态 ID，当前模型未支持" % macro)
		suffix, pdur, dbc = tx_shims.get(macro, (None, None, None))
		tx_entries.append({
			"macro": macro, "pduId": tx_macros[macro],
			"canid": "0x%X" % int(canid, 16),
			"hoh": int(hoh), "controller": int(controller),
			"txConfirm": fn, "pdurMacro": pdur, "dbc": dbc, "short": suffix,
		})
	tx_entries.sort(key=lambda item: item["pduId"])

	return {
		"rxPduNum": rx_total,
		"callbacks": can0_shims,
		"rxCan0": rx_can0,
		"rxCan1": rx_can1,
		"tx": tx_entries,
	}


def to_model(data):
	rx1 = [canif.RxPdu(item, i) for i, item in enumerate(data["rxCan1"])]
	rx0 = [canif.RxPdu(item, i) for i, item in enumerate(data["rxCan0"])]
	tx = [canif.TxPdu(item, i) for i, item in enumerate(data["tx"])]
	cbs = [canif.Callback(item, i) for i, item in enumerate(data["callbacks"])]
	return canif.CanIfModel(rx1, tx, data["rxPduNum"], rx0, cbs)
