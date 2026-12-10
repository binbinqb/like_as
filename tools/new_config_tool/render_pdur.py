# -*- coding: utf-8 -*-
"""新配置工具：PduR 层渲染（PduR_Cfg.c/h 整文件生成）。"""

import model_pdur as pdur

# 每个模块暴露给 PduR 的回调集合（固定语义，不用配置）
MODULE_APIS = {
	"CANIF": [
		("StartOfReception", None),
		("CopyRxData", None),
		("TpRxIndication", None),
		("RxIndication", None),
		("Transmit", "CanIf_Transmit"),
		("CopyTxData", None),
		("TxConfirmation", None),
	],
	"CANTP": [
		("StartOfReception", None),
		("CopyRxData", None),
		("TpRxIndication", None),
		("RxIndication", "CanTp_RxIndication"),
		("Transmit", "CanTp_Transmit"),
		("CopyTxData", None),
		("TxConfirmation", "CanTp_TxConfirmation"),
	],
	"CANNM": [
		("StartOfReception", None),
		("CopyRxData", None),
		("TpRxIndication", None),
		("RxIndication", "CanNm_RxIndication"),
		("Transmit", None),
		("CopyTxData", None),
		("TxConfirmation", "CanNm_TxConfirmation"),
	],
	"COM": [
		("StartOfReception", None),
		("CopyRxData", None),
		("TpRxIndication", None),
		("RxIndication", "Com_RxIndication"),
		("Transmit", None),
		("CopyTxData", None),
		("TxConfirmation", "Com_TxConfirmation"),
	],
	"DCM": [
		("StartOfReception", "Dcm_StartOfReception"),
		("CopyRxData", "Dcm_CopyRxData"),
		("TpRxIndication", "Dcm_TpRxIndication"),
		("RxIndication", None),
		("Transmit", None),
		("CopyTxData", "Dcm_CopyTxData"),
		("TxConfirmation", "Dcm_TpTxConfirmation"),
	],
}

API_SUFFIX = {
	"CANIF": "CanIf",
	"CANTP": "CanTp",
	"CANNM": "CanNm",
	"COM": "Com",
	"DCM": "Dcm",
}

MODULE_HEADERS = {
	"CANIF": "CanIf.h",
	"CANTP": "CanTp.h",
	"CANNM": "CanNm.h",
	"COM": "Com.h",
	"DCM": "Dcm.h",
}


def _pdu_text(pdu):
	if isinstance(pdu, int):
		return "0u" if pdu == 0 else "(PduIdType)%du" % pdu
	return "(PduIdType)%s" % pdu


def _header_doc(route):
	return route.doc if route.doc else "路径 %d" % route.id


def render_h(model):
	width = max([len(route.macro) for route in model.routes if route.macro] + [20]) + 2
	lines = [
		"/**",
		" * @file    PduR_Cfg.h",
		" * @brief   PDU Router 的路由路径编号",
		" *",
		" * @generated",
		" *",
		" * @details 由 tools/new_config_tool 从 pduR.yaml 生成，不要手改。",
		" *          编号 = `PduR_Cfg.c` 的 `PduR_RoutingPaths[]` 下标 = `pathId`。",
		" *          前 `PDUR_MANUAL_PATHS` 条是手工段（诊断/NM/测试），其余是矩阵段。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		"#ifndef PDUR_CFG_H",
		"#define PDUR_CFG_H",
		"",
		"/* ============================ [ 手工段路由 ] ============================ */",
		"",
	]
	manual = [r for r in model.routes if r.id < model.manual_paths]
	matrix = [r for r in model.routes if r.id >= model.manual_paths]
	for route in manual:
		if route.doc:
			lines.append("/** @brief %s */" % route.doc)
		lines.append("#define %-*s (%du)" % (width, route.macro, route.id))
		lines.append("")
	lines.append("/** @brief 手工段路径数 */")
	lines.append("#define %-*s (%du)" % (width, pdur.MANUAL_PATHS_MACRO, model.manual_paths))
	lines.append("")
	lines.append("/* ============================ [ 通信矩阵段路由 ] ============================ */")
	lines.append("")
	for route in matrix:
		if route.doc:
			lines.append("/** @brief %s */" % route.doc)
		lines.append("#define %-*s (%du)" % (width, route.macro, route.id))
	lines.append("")
	lines.append("/** @brief 矩阵段路径数 */")
	lines.append("#define %-*s (%du)" % (width, pdur.MATRIX_PATHS_MACRO, len(matrix)))
	lines.append("")
	lines.append("/** @brief 路径总数（= RoutingPaths[] 长度） */")
	lines.append("#define %-*s (%s + %s)"
	             % (width, pdur.TOTAL_PATHS_MACRO, pdur.MANUAL_PATHS_MACRO,
	                pdur.MATRIX_PATHS_MACRO))
	lines.extend(["", "#endif /* PDUR_CFG_H */", ""])
	return "\n".join(lines)


def _api_table(module):
	lines = ["static const PduR_ApiType PduR_%sApi = {" % API_SUFFIX[module]]
	for field, fn in MODULE_APIS[module]:
		fn_text = "NULL" if fn is None else fn
		lines.append("\t%-22s /* %s */" % (fn_text + ",", field))
	lines.append("};")
	return lines


def render_c(model):
	used = model.modules()
	lines = [
		"/**",
		" * @file    PduR_Cfg.c",
		" * @brief   PduR 路由表（由 tools/new_config_tool 从 pduR.yaml 生成）",
		" *",
		" * @generated",
		" *",
		" * @details 三张表一一对应：",
		" *          - `PduR_SrcPdu[i]` / `PduR_DstPdu[i]`：第 i 条路由的端点；",
		" *          - `PduR_RoutingPaths[i]`：把端点组合成一条路径，下标即 pathId。",
		" *          API 表放在本文件，按模块固定：端点只引用 `&PduR_<Module>Api`。",
		" *",
		" * @warning 路由表是**全量初始化**：增删路由必须同时更新三张表与",
		" *          `PduR_Cfg.h` 的编号宏（由同一份 pduR.yaml 生成，勿手改）。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		'#include "PduR.h"',
		'#include "PduR_Priv.h"',
		'#include "PduR_Cfg.h"',
		"",
	]
	for module in sorted(used):
		lines.append('#include "%s"' % MODULE_HEADERS[module])
	needs_canif_cfg = any(isinstance(route.src.pdu, str) and route.src.pdu.startswith("CANIF_")
	                      or any(isinstance(d.pdu, str) and d.pdu.startswith("CANIF_") for d in route.dests)
	                      for route in model.routes)
	needs_com_cfg = any(isinstance(route.src.pdu, str) and route.src.pdu.startswith("COM_")
	                    or any(isinstance(d.pdu, str) and d.pdu.startswith("COM_") for d in route.dests)
	                    for route in model.routes)
	if needs_canif_cfg:
		lines.append('#include "CanIf_Cfg.h"')
	if needs_com_cfg:
		lines.append('#include "Com_Cfg.h"')

	lines.extend(["", "/* ============================ [ API 表 ] ============================ */", ""])
	for module in sorted(used):
		lines.extend(_api_table(module))
		lines.append("")

	lines.extend(["/* ============================ [ 端点 ] ============================ */", ""])
	lines.append("static const PduR_PduType PduR_SrcPdu[PDUR_NUM_ROUTING_PATHS] = {")
	for route in model.routes:
		lines.append("\t/* %d：%s */" % (route.id, _header_doc(route)))
		lines.append("\t{ PDUR_MODULE_%s, %s, &%s },"
		             % (route.src.module, _pdu_text(route.src.pdu), route.src.api()))
	lines.append("};")
	lines.append("")
	lines.append("static const PduR_PduType PduR_DstPdu[PDUR_NUM_ROUTING_PATHS][1] = {")
	for route in model.routes:
		dest = route.dests[0]
		lines.append("\t/* %d：→ %s */" % (route.id, dest.module))
		lines.append("\t{ { PDUR_MODULE_%s, %s, &%s } },"
		             % (dest.module, _pdu_text(dest.pdu), dest.api()))
	lines.append("};")

	lines.extend(["", "/* ============================ [ 路由路径 ] ============================ */", ""])
	lines.append("static const PduR_RoutingPathType PduR_RoutingPaths[PDUR_NUM_ROUTING_PATHS] = {")
	for route in model.routes:
		lines.append("\t{")
		src_ref = route.macro if route.macro else str(route.id)
		lines.append("\t\t&PduR_SrcPdu[%s]," % src_ref)
		lines.append("\t\tPduR_DstPdu[%s]," % src_ref)
		lines.append("\t\tNULL,                             /* DestTxBufferRef：不用内部缓冲 */")
		lines.append("\t\tNULL,                             /* GwBuffer */")
		lines.append("\t\t0u,                               /* GwBufferSize */")
		lines.append("\t\t1u,                               /* numOfDestPdus */")
		lines.append("\t},")
	lines.append("};")

	lines.extend([
		"",
		"/* ============================ [ 总表 ] ============================ */",
		"",
		"const PduR_ConfigType PduR_Config = {",
		"\tPduR_RoutingPaths,",
		"\t(uint16_t)PDUR_NUM_ROUTING_PATHS,",
		"};",
		"",
	])
	return "\n".join(lines)
