# -*- coding: utf-8 -*-
"""新配置工具：Com 层 C 代码渲染（Com_Cfg.h / Com_Cfg.c 整文件生成）。

这里只做文本装配：字段顺序、缩进、条件编译块都按入库旧产物复刻，确保
"除文件头外逐字节一致"这一迁移判据可复验。数据/校验在 `model_com.py`，
反向提取在 `com_legacy.py`。
"""

import io

import model_com


FILE_HEADER_H = (
	"/**\n"
	" * @file    Com_Cfg.h\n"
	" * @brief   Com 模块配置：网络/报文/信号编号与静态配置表\n"
	" *\n"
	" * @generated\n"
	" * 本文件由 tools/new_config_tool 从 com.yaml 自动生成，请勿手工修改。\n"
	" * 改动请改配置源，然后重新生成；一致性由 tool.py 的 com-check/com-compare/drift 校验。\n"
	" */\n"
)

FILE_HEADER_C = (
	"/**\n"
	" * @file    Com_Cfg.c\n"
	" * @brief   Com 模块配置表：报文缓冲、信号配置、I-PDU 配置\n"
	" *\n"
	" * @generated\n"
	" * 本文件由 tools/new_config_tool 从 com.yaml 自动生成，请勿手工修改。\n"
	" * 改动请改配置源，然后重新生成；一致性由 tool.py 的 com-check/com-compare/drift 校验。\n"
	" */\n"
)


def render_h(model):
	out = io.StringIO()
	out.write(FILE_HEADER_H)
	out.write("#ifndef COM_CFG_H\n")
	out.write("#define COM_CFG_H\n")
	out.write("/* ================================ [ INCLUDES  ] ============================================== */\n")
	out.write("/* ================================ [ MACROS    ] ============================================== */\n")
	out.write("#ifndef COM_CONST\n")
	out.write("#define COM_CONST\n")
	out.write("#endif\n\n")
	out.write("#ifndef COM_MAIN_FUNCTION_PERIOD\n")
	out.write("#define COM_MAIN_FUNCTION_PERIOD %du\n" % model.options.main_function_period)
	out.write("#endif\n")
	out.write("#define COM_CONVERT_MS_TO_MAIN_CYCLES(x) \\\n")
	out.write("  ((x + COM_MAIN_FUNCTION_PERIOD - 1u) / COM_MAIN_FUNCTION_PERIOD)\n\n")

	network_types = []
	for network in model.networks:
		if network.type not in network_types:
			network_types.append(network.type)
	for network_type in network_types:
		out.write("#define COM_USE_%s\n" % network_type)
	out.write("#define COM_USE_SIGNAL_CONFIG\n")
	out.write("#define COM_USE_SIGNAL_UPDATE_BIT\n")
	out.write("\n")

	for network in model.networks:
		out.write("#define COM_RX_FOR_%s(id, PduInfoPtr) \\\n" % network.name)
		first = "if"
		for message in network.messages:
			if message.direction != "RX":
				continue
			out.write("  %s (0x%X == id) { \\\n" % (first, message.id))
			out.write("    Com_RxIndication(%s, PduInfoPtr); \\\n"
			          % model_com.com_macro(network.name, message.name))
			out.write("  }")
			first = "else if"
		out.write("\n\n")

	out.write("#ifndef COM_ECUC_PDUID_OFFSET\n")
	out.write("#define COM_ECUC_PDUID_OFFSET 0\n")
	out.write("#endif\n\n")
	last_end = "COM_ECUC_PDUID_OFFSET"
	for network in model.networks:
		out.write("/* NOTE: manually modify to fix it to the right HTH */\n")
		out.write("#define COM_ECUC_%s_PDUID_MIN %s\n" % (network.name, last_end))
		out.write("#define COM_ECUC_%s_PDUID_MAX %s + %s\n"
		          % (network.name, last_end, len(network.messages)))
		last_end = "COM_ECUC_%s_PDUID_MAX" % network.name
		out.write("#define COM_TX_FOR_%s(TxPduId, dlPdu, PduInfoPtr, ret) \\\n"
		          % network.name)
		first = "if"
		for message in network.messages:
			if message.direction != "TX":
				continue
			out.write("  %s ((%s+COM_ECUC_PDUID_OFFSET) == TxPduId) { \\\n"
			          % (first, model_com.com_macro(network.name, message.name)))
			out.write("    dlPdu.id = 0x%X; \\\n" % message.id)
			out.write("    ret = Can_Write(%d, &dlPdu); \\\n" % network.index)
			out.write("  }")
			first = "else if"
		out.write("\n\n")

	pdu_id = 0
	for network in model.networks:
		out.write("/* messages for network %s */\n" % network.name)
		for message in network.messages:
			out.write("#define %s %d\n"
			          % (model_com.com_macro(network.name, message.name), pdu_id))
			pdu_id += 1
		out.write("\n")

	sid = 0
	for network in model.networks:
		out.write("/* signals for network %s */\n" % network.name)
		for message in network.messages:
			out.write("/* signals for network %s message %s:"
			          " id=0x%x dlc=%d, dir=%s */\n"
			          % (network.name, message.name, message.id,
			             message.dlc, message.direction))
			for signal in message.signals:
				out.write("#define %s %d /* %s %d@%d */\n"
				          % (model_com.signal_macro(signal.name), sid,
				             signal.endian, signal.size, signal.start))
				sid += 1
			out.write("\n")
		out.write("\n")

	out.write("/* NOTE: manually modify to create more groups */\n")
	for network in model.networks:
		out.write("#define %s %d\n"
		          % (model_com.group_macro(network.name), network.group_id))
		for message in network.messages:
			out.write("#define %s (1<<%s)\n"
			          % (model_com.group_ref_mask_macro(message.name),
			             model_com.group_macro(network.name)))
	out.write("\n#define COM_GROUP_ID_MAX %s\n" % len(model.networks))
	out.write("\n#define COM_USE_MAIN_FAST\n\n")
	out.write("%s#define COM_USE_PB_CONFIG\n\n"
	          % ("" if model.options.use_pb_config else "// "))
	out.write("/* ================================ [ TYPES     ] ============================================== */\n")
	out.write("/* ================================ [ DECLARES  ] ============================================== */\n")
	out.write("/* ================================ [ DATAS     ] ============================================== */\n")
	out.write("/* ================================ [ LOCALS    ] ============================================== */\n")
	out.write("/* ================================ [ FUNCTIONS ] ============================================== */\n")
	out.write("#endif /* COM_CFG_H */\n")
	return out.getvalue()


def _signal_tx_config(out, signal):
	out.write("static const Com_SignalTxConfigType Com_SignalTxConfig_%s = {\n"
	          % signal.name)
	out.write("  #ifdef COM_USE_SIGNAL_TX_ERROR_NOTIFICATION\n")
	out.write("  NULL, /* ErrorNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_SIGNAL_TX_NOTIFICATION\n")
	out.write("  NULL, /* TxNotification */\n")
	out.write("  #endif\n")
	out.write("  #if !defined(COM_USE_SIGNAL_TX_ERROR_NOTIFICATION)"
	          " && !defined(COM_USE_SIGNAL_TX_NOTIFICATION)\n")
	out.write("  0,\n")
	out.write("  #endif\n")
	out.write("};\n\n")


def _timeout_text(milliseconds, signal_level):
	"""报文级总是换算；信号级 0 保留裸 0（旧模板如此）。"""
	if signal_level and milliseconds == 0:
		return "0"
	return "COM_CONVERT_MS_TO_MAIN_CYCLES(%du)" % milliseconds


def _signal_rx_config(out, signal):
	out.write("static Com_SignalRxContextType Com_SignalRxContext_%s;\n" % signal.name)
	out.write("static const Com_SignalRxConfigType Com_SignalRxConfig_%s = {\n"
	          % signal.name)
	out.write("  &Com_SignalRxContext_%s,\n" % signal.name)
	out.write("  #ifdef COM_USE_SIGNAL_RX_INVALID_NOTIFICATION\n")
	out.write("  NULL, /* InvalidNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_SIGNAL_RX_NOTIFICATION\n")
	out.write("  NULL, /* RxNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_SIGNAL_RX_TIMEOUT\n")
	out.write("  NULL, /* RxTOut */\n")
	out.write("  #endif\n")
	if signal.timeout_action == "SUBSTITUTE":
		out.write("  &%s_TimeoutSubstitutionValue,\n" % signal.name)
	else:
		out.write("  NULL, /* TimeoutSubstitutionValue */\n")
	out.write("  %s, /* FirstTimeout */\n"
	          % _timeout_text(signal.first_timeout, True))
	out.write("  %s, /* Timeout */\n" % _timeout_text(signal.timeout, True))
	out.write("  COM_ACTION_%s, /* DataInvalidAction */\n"
	          % signal.data_invalid_action)
	out.write("  COM_ACTION_%s, /* RxDataTimeoutAction */\n"
	          % signal.timeout_action)
	out.write("};\n\n")


def _signal_entry(out, network, message, signal):
	out.write("  {\n")
	out.write("#ifdef USE_SHELL\n")
	out.write('    "%s",\n' % signal.name)
	out.write("#endif\n")
	out.write("    &Com_PduData_%s[%d], /* ptr */\n"
	          % (message.name, signal.start // 8))
	out.write("    &%s_InitialValue, /* initPtr */\n" % signal.name)
	out.write("#ifdef COM_USE_SIGNAL_CONFIG\n")
	if message.direction == "TX":
		out.write("    NULL, /* rxConfig */\n")
		out.write("    &Com_SignalTxConfig_%s, /* txConfig */\n" % signal.name)
	else:
		out.write("    &Com_SignalRxConfig_%s, /* rxConfig */\n" % signal.name)
		out.write("    NULL, /* txConfig */\n")
	out.write("#endif\n")
	out.write("    %s, /* HandleId */\n" % model_com.signal_macro(signal.name))
	out.write("    %s, /* PduId */\n"
	          % model_com.com_macro(network.name, message.name))
	out.write("    %d, /* BitPosition */\n" % (signal.start & 7))
	out.write("    %d, /* BitSize */\n" % signal.size)
	out.write("#ifdef COM_USE_SIGNAL_UPDATE_BIT\n")
	out.write("    COM_UPDATE_BIT_NOT_USED, /* UpdateBit */\n")
	out.write("#endif\n")
	out.write("    COM_%s, /* type */\n" % model_com.type_macro(signal))
	out.write("    COM_%s_ENDIAN, /* Endianness */\n" % signal.endian.upper())
	out.write("    FALSE,\n")
	out.write("  },\n")


def _ipdu_tx_config(out, network, message):
	out.write("static const Com_IPduTxConfigType Com_IPduTxConfig_%s = {\n"
	          % message.name)
	out.write("  &Com_IPduTxContext_%s,\n" % message.name)
	out.write("  #ifdef COM_USE_TX_ERROR_NOTIFICATION\n")
	out.write("  NULL, /* ErrorNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_TX_NOTIFICATION\n")
	out.write("  NULL, /* TxNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_TX_IPDU_CALLOUT\n")
	out.write("  NULL, /* TxIpduCallout */\n")
	out.write("  #endif\n")
	out.write("  COM_CONVERT_MS_TO_MAIN_CYCLES(%du), /* FirstTime */\n"
	          % message.first_time)
	out.write("  COM_CONVERT_MS_TO_MAIN_CYCLES(%du), /* CycleTime */\n"
	          % message.cycle_time)
	out.write("#ifdef USE_PDUR\n")
	out.write("  %s,\n" % model_com.pdur_macro(network.name, message.name))
	out.write("#else\n")
	out.write("  COM_ECUC_PDUID_OFFSET + %s,\n"
	          % model_com.com_macro(network.name, message.name))
	out.write("#endif\n")
	out.write("};\n\n")


def _ipdu_rx_config(out, message):
	out.write("static const Com_IPduRxConfigType Com_IPduRxConfig_%s = {\n"
	          % message.name)
	out.write("  &Com_IPduRxContext_%s,\n" % message.name)
	out.write("  #ifdef COM_USE_RX_NOTIFICATION\n")
	out.write("  NULL, /* RxNotification */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_RX_TIMEOUT\n")
	out.write("  NULL, /* RxTOut */\n")
	out.write("  #endif\n")
	out.write("  #ifdef COM_USE_RX_IPDU_CALLOUT\n")
	out.write("  NULL, /* RxIpduCallout */\n")
	out.write("  #endif\n")
	out.write("  COM_CONVERT_MS_TO_MAIN_CYCLES(%du), /* FirstTimeout */\n"
	          % message.first_timeout)
	out.write("  COM_CONVERT_MS_TO_MAIN_CYCLES(%du), /* Timeout */\n"
	          % message.timeout)
	out.write("};\n\n")


def _ipdu_entry(out, network, message):
	out.write("  {\n")
	out.write("#ifdef USE_SHELL\n")
	out.write('    "%s",\n' % message.name)
	out.write("#endif\n")
	out.write("    Com_PduData_%s, /* ptr */\n" % message.name)
	out.write("    NULL, /* dynLen */\n")
	out.write("    Com_IPduSignals_%s, /* signals */\n" % message.name)
	if message.direction == "TX":
		out.write("    NULL, /* rxConfig */\n")
		out.write("    &Com_IPduTxConfig_%s, /* txConfig */\n" % message.name)
	else:
		out.write("    &Com_IPduRxConfig_%s, /* rxConfig */\n" % message.name)
		out.write("    NULL, /* txConfig */\n")
	out.write("    %s,\n" % model_com.group_ref_mask_macro(message.name))
	out.write("    sizeof(Com_PduData_%s), /* length */\n" % message.name)
	out.write("    ARRAY_SIZE(Com_IPduSignals_%s), /* numOfSignals */\n"
	          % message.name)
	out.write("  },\n")


def render_c(model):
	out = io.StringIO()
	out.write(FILE_HEADER_C)
	out.write("/* ================================ [ INCLUDES  ] ============================================== */\n")
	out.write('#include "Com_Cfg.h"\n')
	out.write('#include "Com.h"\n')
	out.write('#include "Com_Priv.h"\n')
	out.write("#ifdef USE_PDUR\n")
	out.write('#include "PduR_Cfg.h"\n')
	out.write("#endif\n")
	out.write("/* ================================ [ MACROS    ] ============================================== */\n")
	out.write("/* ================================ [ TYPES     ] ============================================== */\n")
	out.write("/* ================================ [ DECLARES  ] ============================================== */\n")
	out.write("/* ================================ [ DATAS     ] ============================================== */\n")

	for network in model.networks:
		for message in network.messages:
			for signal in message.signals:
				out.write("static const %s %s_InitialValue = %d;\n"
				          % (model_com.ctype(signal), signal.name, signal.initial))
				if (message.direction == "RX"
						and signal.timeout_action == "SUBSTITUTE"):
					out.write("static const %s %s_TimeoutSubstitutionValue = %d;\n"
					          % (model_com.ctype(signal), signal.name,
					             signal.substitution))
	out.write("\n")

	for network in model.networks:
		for message in network.messages:
			out.write("static uint8_t Com_PduData_%s[%d];\n"
			          % (message.name, message.dlc))
	out.write("\n")

	for network in model.networks:
		for message in network.messages:
			if message.direction == "TX":
				out.write("static Com_IPduTxContextType Com_IPduTxContext_%s;\n"
				          % message.name)
			else:
				out.write("static Com_IPduRxContextType Com_IPduRxContext_%s;\n"
				          % message.name)
	out.write("\n")

	out.write("#ifdef COM_USE_SIGNAL_CONFIG\n")
	for network in model.networks:
		for message in network.messages:
			for signal in message.signals:
				if message.direction == "TX":
					_signal_tx_config(out, signal)
				else:
					_signal_rx_config(out, signal)
	out.write("#endif /* COM_USE_SIGNAL_CONFIG */\n")

	out.write("static const Com_SignalConfigType Com_SignalConfigs[] = {\n")
	for network in model.networks:
		for message in network.messages:
			for signal in message.signals:
				_signal_entry(out, network, message, signal)
	out.write("};\n\n")

	for network in model.networks:
		for message in network.messages:
			out.write("static const Com_SignalConfigType* Com_IPduSignals_%s[] = {\n"
			          % message.name)
			for signal in message.signals:
				out.write("  &Com_SignalConfigs[%s],\n"
				          % model_com.signal_macro(signal.name))
			out.write("};\n\n")

	for network in model.networks:
		for message in network.messages:
			if message.direction == "TX":
				_ipdu_tx_config(out, network, message)
			else:
				_ipdu_rx_config(out, message)

	out.write("static const Com_IPduConfigType Com_IPduConfigs[] = {\n")
	for network in model.networks:
		for message in network.messages:
			_ipdu_entry(out, network, message)
	out.write("};\n\n")

	out.write("static Com_GlobalContextType Com_GlobalContext;\n")
	out.write("const Com_ConfigType Com_Config = {\n")
	out.write("  Com_IPduConfigs,\n")
	out.write("  Com_SignalConfigs,\n")
	out.write("  &Com_GlobalContext,\n")
	out.write("  ARRAY_SIZE(Com_IPduConfigs),\n")
	out.write("  ARRAY_SIZE(Com_SignalConfigs),\n")
	out.write("  %d /* numOfGroups */,\n" % len(model.networks))
	out.write("};\n\n")
	out.write("/* ================================ [ LOCALS    ] ============================================== */\n")
	out.write("/* ================================ [ FUNCTIONS ] ============================================== */\n")
	out.write("#ifdef USE_E2E\n")
	out.write('#include "E2E.h"\n')
	out.write('#include "E2E_Cfg.h"\n')
	out.write("#endif /* USE_E2E */\n\n")
	return out.getvalue()
