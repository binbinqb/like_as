# -*- coding: utf-8 -*-
"""新配置工具：CanIf 层 C 代码渲染。

- `render_header_full`：整文件生成 CanIf_Cfg.h（编号宏/文档/开关/包池/自检声明）；
- `render_can0`：CAN0 的 shim + 过滤表（注入块）；
- `render_c`：CAN1 的 shim + 过滤表（注入块）；
- `render_tx`：TX PDU 表（注入块）。
"""

import model_canif as canif


def _hex32(value):
	return "0x%08Xu" % value


def _doc_lines(doc, note, indent=""):
	"""把 doc/note 渲染成 Doxygen 注释块；note 支持多行。"""
	lines = [indent + "/**"]
	if doc:
		lines.append(indent + " * @brief %s" % doc)
	for text in (note or "").split("\n"):
		text = text.strip()
		if text:
			lines.append(indent + " * %s" % text)
	lines.append(indent + " */")
	return lines


def render_header_full(model, tx_names, channel_count):
	"""整文件生成 CanIf_Cfg.h。"""
	lines = [
		"/**",
		" * @file    CanIf_Cfg.h",
		" * @brief   CAN Interface 的 PDU 编号、编译期开关与配置自检声明",
		" *",
		" * @generated",
		" *",
		" * @details 由 tools/new_config_tool 从 canif.yaml 生成，不要手改。",
		" *          改编号/开关/包池请改 canif.yaml，然后执行",
		" *          python tools/new_config_tool/tool.py canif-generate --write",
		" *",
		" *          @section CANIFCFG_ID PDU 编号约定",
		" *          - TX：`CanIf_Transmit()` 把 `TxPduId` 直接当 `txPdus[]` 下标，必须 0..N-1 连续；",
		" *          - RX：`rxPduId` 原样传给回调（PduR 的 pathId 是另一套编号，由 shim 换算）；",
		" *          - 未入表的保留编号也保留在头文件里，删除前先确认没有调用方。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		"#ifndef CANIF_CFG_H",
		"#define CANIF_CFG_H",
		"",
		"#include <stdbool.h>",
		"",
		"/* ============================ [ 通道 ] ============================ */",
		"/** @brief 逻辑通道号（与 Can_Cfg.h 的 CAN_CHL_CANx 一致） */",
	]
	for index in range(channel_count):
		lines.append("#define CANIF_CHL_CAN%-2d            (%du)" % (index, index))

	lines.extend(["", "/* ============================ [ RX PDU 编号 ] ============================ */"])
	width = max([len(macro.macro) for macro in model.rx_macros] + [20]) + 10
	for macro in model.rx_macros:
		lines.extend(_doc_lines(macro.doc, macro.note))
		lines.append("#define %-*s (%du)" % (width, macro.macro, macro.pdu_id))
	lines.append("")
	lines.append("/** @brief RX PDU 总数（配表时用于自检） */")
	lines.append("#define CANIF_RX_PDU_NUM            (%du)" % model.rx_num)
	lines.append("/** @brief Bench LED control uses the first ID after the generated CAN1 RX IDs. */")
	lines.append("#define CANIF_RX_LED_CONTROL        (CANIF_RX_PDU_NUM - 1u)")

	if model.rx_can1:
		base = model.rx_can1[0].pdu_id
		lines.extend([
			"",
			"/* CAN1 通信矩阵（编号从 %d 开始：CAN0 已占用 0~%d） */" % (base, base - 1),
		])
		can1_width = max([len(pdu.macro) for pdu in model.rx_can1] + [20]) + 2
		for pdu in model.rx_can1:
			lines.append("#define %-*s (%du)  /**< 0x%08X */"
			             % (can1_width, pdu.macro, pdu.pdu_id, pdu.can_id))
		lines.append("#define CANIF_RX_CAN1_NUM           (%du)" % len(model.rx_can1))

	lines.extend([
		"",
		"/* ============================ [ TX PDU 编号 ] ============================ */",
		"/*",
		" * TX 编号是 `txPdus[]` 下标，必须 0..N-1 连续。",
		" * NM/Com/诊断帧由对应模块发送，应用不要自己调 `CanIf_Transmit()`。",
		" */",
	])
	tx_width = max([len(pdu.macro) for pdu in model.tx_pdus] + [20]) + 6
	for pdu in model.tx_pdus:
		doc = pdu.doc
		if not doc:
			mb, name = tx_names.get(pdu.hoh, (0, pdu.macro))
			doc = "CAN%d：0x%X %s" % (pdu.controller, pdu.can_id, name)
		lines.extend(_doc_lines(doc, pdu.note))
		lines.append("#define %-*s (%du)" % (tx_width, pdu.macro, pdu.pdu_id))
	lines.append("")
	lines.append("/** @brief TX PDU 总数 */")
	lines.append("#define CANIF_TX_PDU_NUM            (%du)" % len(model.tx_pdus))

	options = model.options
	lines.extend([
		"",
		"/* ============================ [ 周期 ] ============================ */",
		"/**",
		" * @brief `CanIf_MainFunction()` 的调用周期（ms）",
		" * @note  当前只用它算 TxTimeout 的 tick 数；没开 `CANIF_USE_TX_TIMEOUT` 时不影响运行。",
		" */",
		"#define CANIF_MAIN_FUNCTION_PERIOD  (%du)" % options.main_function_period,
		"",
		"#define CANIF_CONVERT_MS_TO_MAIN_CYCLES(x)                                         \\",
		"\t(((x) + CANIF_MAIN_FUNCTION_PERIOD - 1u) / CANIF_MAIN_FUNCTION_PERIOD)",
		"",
		"/* ============================ [ 编译期开关 ] ============================ */",
		"/* 以下不定义即为关闭：",
		" *   CANIF_USE_PB_CONFIG     —— Post-Build 配置，RAM 里放指针，支持运行期换表",
		" *   CANIF_USE_TX_CALLOUT    —— 发送前回调，可用于 E2E 保护",
		" *   CANIF_USE_TX_TIMEOUT    —— 发送超时监控，依赖 CanSM",
		" */",
	])
	if options.use_pb_config:
		lines.append("#define CANIF_USE_PB_CONFIG")
	else:
		lines.append("/* #define CANIF_USE_PB_CONFIG */")

	lines.extend([
		"",
		"/* ============================ [ 包池 ] ============================ */",
		"",
		"#ifndef CANIF_RX_PACKET_POOL_SIZE",
		"#define CANIF_RX_PACKET_POOL_SIZE   (%du)" % options.rx_pool_size,
		"#endif",
		"",
		"#ifndef CANIF_TX_PACKET_POOL_SIZE",
		"#define CANIF_TX_PACKET_POOL_SIZE   (%du)" % options.tx_pool_size,
		"#endif",
		"",
		"/**",
		" * @brief 单个包的净荷上限（字节）",
		" * @note  `CanIf.c` 的 `CanIf_RxPacketType` **无条件**使用这个宏（不受池大小保护），",
		" *        所以即使池为 0 也必须定义，否则编译报未定义标识符。",
		" */",
		"#ifndef CANIF_RX_PACKET_DATA_SIZE",
		"#define CANIF_RX_PACKET_DATA_SIZE   (%du)" % options.rx_data_size,
		"#endif",
		"",
		"#ifndef CANIF_TX_PACKET_DATA_SIZE",
		"#define CANIF_TX_PACKET_DATA_SIZE   (%du)" % options.tx_data_size,
		"#endif",
		"",
		"/* ============================ [ 配置自检 ] ============================ */",
		"",
		"/**",
		" * @brief 检查接收过滤表是否满足二分查找的前置条件（升序 + 掩码自洽）",
		" * @retval true  合法",
		" * @retval false 有乱序",
		" * @note  由 `main.c` 的 `CanTest_Init()` 调用，失败只打串口不阻断启动。",
		" */",
		"bool CanIfCfg_CheckRxOrder(void);",
		"",
		"#endif /* CANIF_CFG_H */",
		"",
	])
	return "\n".join(lines)


def _tx_shims(model):
	lines = [
		"/* ---- PduR 回调 shim（CAN1）----",
		" *",
		" * 每条报文一个：`CanIf_TxPduType` 只有函数指针，pathId 只能靠",
		" * 「每条一个函数」带进去。先调 App 统计回调，再进 PduR。",
		" */",
	]
	for pdu in model.tx_pdus:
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


def _rx_shims(model):
	lines = [
		"",
		"/* ---- PduR 接收 shim（CAN1）----",
		" * 先喂 `!k` 的 pdu 计数（M19 判据），再交给 PduR。",
		" */",
	]
	for pdu in model.rx_can1:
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


def _rx_table(model):
	lines = [
		"",
		"static const CanIf_RxPduType CanIf_RxPdus_CAN1[] = {",
	]
	for pdu in model.rx_can1:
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


def render_c(model):
	lines = [canif.MARK_BEGIN]
	lines.extend(_tx_shims(model))
	lines.extend(_rx_shims(model))
	lines.extend(_rx_table(model))
	lines.append(canif.MARK_END)
	return "\n".join(lines) + "\n"


def render_can0(model, mailbox_names):
	"""CAN0 区块：PduR 转发 shim + RX 过滤表。"""
	lines = [
		canif.CAN0_BEGIN,
		"/* ---- PduR 转发 shim（CAN0）----",
		" * 诊断 / Com / NM 是协议报文，交给 PduR；应用只看信号与统计。",
		" * CanIf 的 pduId 与 PduR 的 pathId 是两套编号，这里显式换算。",
		" */",
	]
	for cb in model.callbacks:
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
	for pdu in model.rx_can0:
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
	lines.append(canif.CAN0_END)
	return "\n".join(lines) + "\n"


def render_tx(model, names_by_hoh):
	lines = [
		canif.TX_BEGIN,
		"static const CanIf_TxPduType CanIf_TxPdus[] = {",
	]
	for pdu in model.tx_pdus:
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
	lines.append(canif.TX_END)
	return "\n".join(lines) + "\n"
