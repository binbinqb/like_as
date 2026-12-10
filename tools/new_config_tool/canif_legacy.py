# -*- coding: utf-8 -*-
"""从已入库的 CanIf_Cfg.c/h 反向提取数据模型。

提取范围：头文件全部内容（通道号、RX/TX 编号宏及文档、编译期参数）、
CAN0 的 6 个 PduR shim + 21 条 RX 表项、CAN1 的 34 条 RX（含 shim）、13 条 TX。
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

MACRO_RE = re.compile(r"#define\s+(CAN_HW_ID_\w+)\s+\((0x[0-9A-Fa-f]+)u\)")
PERIOD_RE = re.compile(r"#define\s+CANIF_MAIN_FUNCTION_PERIOD\s+\((\d+)u\)")
RX_MACRO_DEF_RE = re.compile(r"^#define\s+(CANIF_RX_\w+)\s+\((\d+)u\)")
TX_MACRO_DEF_RE = re.compile(r"^#define\s+(CANIF_TX_\w+)\s+\((\d+)u\)")
COMMENT_RE = re.compile(r"/\*.*?\*/", re.S)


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


def _collect_doc(lines, index):
	"""收集宏上方紧邻的注释块，返回 (doc, note)。"""
	block = []
	i = index - 1
	while i >= 0:
		stripped = lines[i].strip()
		if stripped.startswith("/**") or stripped.startswith("*") or stripped.startswith("*/"):
			block.append(stripped)
			i -= 1
			continue
		break
	if not block:
		return None, None

	texts = []
	for line in reversed(block):
		line = re.sub(r"^/\*\*", "", line)
		line = re.sub(r"\*/$", "", line)
		line = re.sub(r"^\*\s?", "", line)
		line = line.strip()
		if line:
			texts.append(line)

	doc = None
	note_lines = []
	for text in texts:
		if text.startswith("@brief"):
			doc = text[len("@brief"):].strip()
		else:
			note_lines.append(text)
	note = "\n".join(note_lines) if note_lines else None
	return doc, note


def _patch_option(header, name):
	matched = re.search(r"#ifndef\s+%s\s*\n#define\s+%s\s+\((\d+)u\)" % (name, name), header)
	return int(matched.group(1)) if matched else None


def extract(cfg_c_path, cfg_h_path, hw_cfg_path):
	with open(cfg_c_path, encoding="utf-8") as stream:
		cfg_c = stream.read()
	with open(cfg_h_path, encoding="utf-8") as stream:
		header = stream.read()
	with open(hw_cfg_path, encoding="utf-8") as stream:
		macros = dict((name, int(value, 16))
		              for name, value in MACRO_RE.findall(stream.read()))

	# ---- 头文件：编号宏 ----
	macros_h = re.findall(r"#define (CANIF_RX_\w+)\s+\((\d+)u\)", header)
	rx_id_of = dict((name, int(num)) for name, num in macros_h)
	rx_total = int(re.search(r"#define CANIF_RX_PDU_NUM\s+\((\d+)u\)", header).group(1))
	# LED 宏是别名（= PDU_NUM - 1），不在数字宏里，单独补进编号表
	rx_id_of["CANIF_RX_LED_CONTROL"] = rx_total - 1
	tx_macros = dict((name, int(num)) for name, num in
	                 re.findall(r"#define (CANIF_TX_\w+)\s+\((\d+)u\)", header))

	# ---- 头文件：生成块范围（CAN1 宏由 RX 表推导，不重复存）----
	lines = header.splitlines()
	block_start = next((i for i, line in enumerate(lines) if canif.MARK_BEGIN in line), -1)
	block_end = next((i for i, line in enumerate(lines) if canif.MARK_END in line), -1)

	rx_macros = []
	for i, line in enumerate(lines):
		matched = RX_MACRO_DEF_RE.match(line.strip())
		if not matched:
			continue
		macro, number = matched.group(1), int(matched.group(2))
		if macro in ("CANIF_RX_PDU_NUM", "CANIF_RX_CAN1_NUM",
		             "CANIF_RX_LED_CONTROL", "CANIF_RX_PACKET_POOL_SIZE",
		             "CANIF_RX_PACKET_DATA_SIZE"):
			continue
		if block_start < i < block_end:
			continue
		if macro.startswith("CANIF_RX_CAN1_"):
			continue
		doc, note = _collect_doc(lines, i)
		rx_macros.append({
			"macro": macro, "pduId": number, "doc": doc, "note": note,
		})

	tx_docs = {}
	for i, line in enumerate(lines):
		matched = TX_MACRO_DEF_RE.match(line.strip())
		if not matched:
			continue
		macro = matched.group(1)
		if macro == "CANIF_TX_PDU_NUM":
			continue
		doc, note = _collect_doc(lines, i)
		tx_docs[macro] = (doc, note)

	options = {
		"rxPoolSize": _patch_option(header, "CANIF_RX_PACKET_POOL_SIZE"),
		"txPoolSize": _patch_option(header, "CANIF_TX_PACKET_POOL_SIZE"),
		"rxDataSize": _patch_option(header, "CANIF_RX_PACKET_DATA_SIZE"),
		"txDataSize": _patch_option(header, "CANIF_TX_PACKET_DATA_SIZE"),
		"mainFunctionPeriod": int(PERIOD_RE.search(header).group(1)),
		"usePbConfig": bool(re.search(r"^\s*#define\s+CANIF_USE_PB_CONFIG\b", header, re.M)),
	}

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
	table_macros = set(entry["macro"] for entry in rx_can1)
	header_order = [macro for macro, _num in
	                re.findall(r"#define (CANIF_RX_CAN1_\w+)\s+\((\d+)u\)", header)
	                if macro in table_macros]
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
		doc, note = tx_docs.get(macro, (None, None))
		tx_entries.append({
			"macro": macro, "pduId": tx_macros[macro],
			"canid": "0x%X" % int(canid, 16),
			"hoh": int(hoh), "controller": int(controller),
			"txConfirm": fn, "pdurMacro": pdur, "dbc": dbc, "short": suffix,
			"doc": doc, "note": note,
		})
	tx_entries.sort(key=lambda item: item["pduId"])

	return {
		"rxPduNum": rx_total,
		"options": options,
		"callbacks": can0_shims,
		"rxMacros": rx_macros,
		"rxCan0": rx_can0,
		"rxCan1": rx_can1,
		"tx": tx_entries,
	}


def to_model(data):
	rx1 = [canif.RxPdu(item, i) for i, item in enumerate(data["rxCan1"])]
	rx0 = [canif.RxPdu(item, i) for i, item in enumerate(data["rxCan0"])]
	tx = [canif.TxPdu(item, i) for i, item in enumerate(data["tx"])]
	cbs = [canif.Callback(item, i) for i, item in enumerate(data["callbacks"])]
	macros = [canif.RxMacro(item, i) for i, item in enumerate(data["rxMacros"])]
	return canif.CanIfModel(rx1, tx, data["rxPduNum"], rx0, cbs, macros,
	                        canif.Options(data.get("options")))
