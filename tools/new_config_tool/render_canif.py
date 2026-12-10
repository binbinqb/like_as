# -*- coding: utf-8 -*-
"""新配置工具：CanIf 层 C 代码渲染（三个 @generated 区块）。"""

import model_canif as canif

HEADER_BEGIN = canif.MARK_BEGIN
HEADER_END = canif.MARK_END
TX_BEGIN = canif.TX_BEGIN
TX_END = canif.TX_END


def _hex32(value):
	return "0x%08Xu" % value


def render_header(loaded):
	"""头文件生成块：CAN1 RX 宏 + 总数。"""
	width = max([len(pdu.macro) for pdu in loaded.rx_can1] + [20]) + 2
	base = loaded.rx_can1[0].pdu_id if loaded.rx_can1 else 0
	lines = [
		HEADER_BEGIN,
		"/* 由 tools/new_config_tool 从 canif.yaml 生成，请勿手改。",
		" * 编号从 %d 开始：CAN0 已占用 0~%d。 */" % (base, base - 1),
	]
	for pdu in loaded.rx_can1:
		lines.append("#define %-*s (%du)  /**< 0x%08X */"
		             % (width, pdu.macro, pdu.pdu_id, pdu.can_id))
	lines.append("#define CANIF_RX_CAN1_NUM                           (%du)"
	             % len(loaded.rx_can1))
	lines.append(HEADER_END)
	return "\n".join(lines) + "\n"


def _tx_shims(loaded):
	lines = [
		"/* ---- PduR 回调 shim（CAN1）----",
		" *",
		" * 每条报文一个：`CanIf_TxPduType` 只有函数指针，pathId 只能靠",
		" * 「每条一个函数」带进去。先调 App 统计回调，再进 PduR。",
		" */",
	]
	for pdu in loaded.tx_pdus:
		if (None == pdu.pdur_macro) or (1 != pdu.controller):
			continue
		lines.append("static void CanIfCfg_TxPduR_CAN1_%s(PduIdType TxPduId,"
		             " Std_ReturnType result)" % pdu.short)
		lines.append("{")
		lines.append("\tApp_CanIfTxConfirmation(TxPduId, result);"
		             "      /* `!b` burst 的确认计数 */")
		lines.append("\tPduR_CanIfTxConfirmation((PduIdType)%s, result);"
		             % pdu.pdur_macro)
		lines.append("} /* %s → %s */" % (pdu.dbc_name, pdu.macro))
	return lines


def _rx_shims(loaded):
	lines = [
		"",
		"/* ---- PduR 接收 shim（CAN1）----",
		" * 先喂 `!k` 的 pdu 计数（M19 判据），再交给 PduR。",
		" */",
	]
	for pdu in loaded.rx_can1:
		if None == pdu.pdur_macro:
			continue
		lines.append("static void CanIfCfg_RxPduR_CAN1_%s(PduIdType RxPduId,"
		             " const PduInfoType *PduInfoPtr)" % pdu.name)
		lines.append("{")
		lines.append("\tApp_CanIfRxIndication(RxPduId, PduInfoPtr);"
		             "   /* `!k` 的 pdu 计数（M19 判据） */")
		lines.append("\tPduR_CanIfRxIndication((PduIdType)%s, PduInfoPtr);"
		             % pdu.pdur_macro)
		lines.append("}")
	return lines


def _rx_table(loaded):
	lines = [
		"",
		"static const CanIf_RxPduType CanIf_RxPdus_CAN1[] = {",
	]
	for pdu in loaded.rx_can1:
		pf = (pdu.can_id >> 16) & 0xFF
		lines.append("\t{")
		lines.append("\t\t%s,\t/* rxInd */" % pdu.rx_ind)
		lines.append("\t\t%s," % pdu.macro)
		lines.append("\t\t%s,\t\t\t/* canid：PF=0x%02X */" % (_hex32(pdu.can_id), pf))
		if 0x1FFFFFFF == pdu.mask:
			lines.append("\t\t0x1FFFFFFFu,\t/* mask：精确匹配（29 位全比较，含源地址） */")
		else:
			lines.append("\t\t%s,\t/* mask */" % _hex32(pdu.mask))
		lines.append("\t\t%du,\t\t\t/* hoh：mb%d（PF=0x%02X 段） */" % (pdu.hoh, pdu.hoh, pf))
		lines.append("\t},")
	lines.append("};")
	return lines


def render_c(loaded):
	lines = [HEADER_BEGIN]
	lines.extend(_tx_shims(loaded))
	lines.extend(_rx_shims(loaded))
	lines.extend(_rx_table(loaded))
	lines.append(HEADER_END)
	return "\n".join(lines) + "\n"


def render_tx(loaded, names_by_hoh):
	"""TX PDU 表：注释里的报文名与邮箱号来自 Can 层（names_by_hoh）。"""
	lines = [
		TX_BEGIN,
		"static const CanIf_TxPduType CanIf_TxPdus[] = {",
	]
	for pdu in loaded.tx_pdus:
		mb, name = names_by_hoh.get(pdu.hoh, (0, pdu.macro))
		lines.append("\t/* HTH%-2d · CAN%d mb%-2d · 0x%X %s */"
		             % (pdu.hoh, pdu.controller, mb, pdu.can_id, name))
		lines.append("\t{")
		lines.append("\t\t%s,      /* txConfirm */" % pdu.confirm)
		lines.append("\t\t%s,   /* txPduId（canIfMacro） */" % pdu.macro)
		lines.append("\t\t0x%Xu,      /* canid */" % pdu.can_id)
		lines.append("\t\tNULL,        /* p_canid：固定 ID */")
		lines.append("\t\t%du,         /* hoh：HTH %d */" % (pdu.hoh, pdu.hoh))
		lines.append("\t\tCANIF_CHL_CAN%d,                 /* ControllerId */"
		             % pdu.controller)
		lines.append("\t},")
	lines.append("};")
	lines.append(TX_END)
	return "\n".join(lines) + "\n"


CAN0_BEGIN = canif.CAN0_BEGIN
CAN0_END = canif.CAN0_END


def render_can0(loaded, mailbox_names):
	"""CAN0 区块：PduR 转发 shim + RX 过滤表。"""
	lines = [
		CAN0_BEGIN,
		"/* ---- PduR 转发 shim（CAN0）----",
		" * 诊断 / Com / NM 是协议报文，交给 PduR；应用只看信号与统计。",
		" * CanIf 的 pduId 与 PduR 的 pathId 是两套编号，这里显式换算。",
		" */",
	]
	for cb in loaded.callbacks:
		if "rx" == cb.kind:
			lines.append("static void %s(PduIdType RxPduId, const PduInfoType *PduInfoPtr)"
			             % cb.name)
			lines.append("{")
			lines.append("\t(void)RxPduId;   /* 每条链路只有一个 PDU，不需要区分 */")
			lines.append("\tPduR_CanIfRxIndication((PduIdType)%s, PduInfoPtr);"
			             % cb.pdur_macro)
			lines.append("}")
		else:
			lines.append("static void %s(PduIdType TxPduId, Std_ReturnType result)"
			             % cb.name)
			lines.append("{")
			lines.append("\t(void)TxPduId;")
			lines.append("\tPduR_CanIfTxConfirmation((PduIdType)%s, result);"
			             % cb.pdur_macro)
			lines.append("}")

	lines.extend([
		"",
		"/**",
		" * @brief CAN0 接收过滤表（按 canid 升序，二分查找依赖它）",
		" * @warning 掩码项覆盖的区间之间不能重叠；重叠时命中哪一项取决于二分走向。",
		" *          软件掩码是 11/29 位原值，不是硬件移位值（硬件掩码在 Can_Cfg.c）。",
		" */",
		"static const CanIf_RxPduType CanIf_RxPdus_CAN0[] = {",
	])
	for pdu in loaded.rx_can0:
		mb_name = mailbox_names.get((0, pdu.hoh), "")
		lines.append("\t{")
		lines.append("\t\t%s,\t/* rxInd */" % pdu.rx_ind)
		lines.append("\t\t%s," % pdu.macro)
		lines.append("\t\t0x%08Xu,\t\t\t/* canid */" % pdu.can_id)
		if 0x1FFFFFFF == pdu.mask:
			lines.append("\t\t0x1FFFFFFFu,\t/* mask：精确匹配 */")
		else:
			lines.append("\t\t0x%08Xu,\t/* mask：区间 */" % pdu.mask)
		lines.append("\t\t%du,\t\t\t/* hoh：mb%d%s */"
		             % (pdu.hoh, pdu.hoh, ("（%s）" % mb_name) if mb_name else ""))
		lines.append("\t},")
	lines.append("};")
	lines.append(CAN0_END)
	return "\n".join(lines) + "\n"
