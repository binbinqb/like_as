# -*- coding: utf-8 -*-
"""新配置工具：CanSM 层渲染（app/config/CanSM_Cfg.c/h 整文件生成）。"""

import model_cansm as cansm


def _ms(value):
	return "CANSM_CONVERT_MS_TO_MAIN_CYCLES(%du)" % value


def _bool(value):
	return "TRUE" if value else "FALSE"


def render_h(model):
	lines = [
		"/**",
		" * @file    CanSM_Cfg.h",
		" * @brief   CanSM 的时基换算",
		" *",
		" * @generated",
		" *",
		" * @details 由 tools/new_config_tool 从 cansm.yaml 生成，不要手改。",
		" *          所有 Bor* 时间在配置里写毫秒，这里换算成主函数拍数。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		"#ifndef CANSM_CFG_H",
		"#define CANSM_CFG_H",
		"",
		"#ifndef CANSM_MAIN_FUNCTION_PERIOD",
		"#define CANSM_MAIN_FUNCTION_PERIOD  (%du)" % model.options.main_function_period,
		"#endif",
		"",
		"#define CANSM_CONVERT_MS_TO_MAIN_CYCLES(x)                                         \\",
		"\t(((x) + CANSM_MAIN_FUNCTION_PERIOD - 1u) / CANSM_MAIN_FUNCTION_PERIOD)",
		"",
		"/* 不定义 CANSM_USE_PB_CONFIG：本工程是编译前固定配置。 */",
	]
	if model.options.use_pb_config:
		lines.append("#define CANSM_USE_PB_CONFIG")
	lines.extend(["", "#endif /* CANSM_CFG_H */", ""])
	return "\n".join(lines)


def render_c(model):
	options = model.options
	lines = [
		"/**",
		" * @file    CanSM_Cfg.c",
		" * @brief   CanSM 的网络配置（bus-off 两级恢复）",
		" *",
		" * @generated",
		" *",
		" * @details 由 tools/new_config_tool 从 cansm.yaml 生成，不要手改。",
		" *          两级恢复：L1 快速重试，连续失败超过 BorCounterL1ToL2 次后升级到 L2。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		'#include "CanSM.h"',
		'#include "CanSM_Cfg.h"',
		'#include "CanSM_Priv.h"',
		"",
		"/* ============================ [ 网络配置 ] ============================ */",
		"",
		"static const CanSM_NetworkConfigType CanSM_NetworkConfigs[] = {",
	]
	for net in model.networks:
		lines.append("\t{")
		lines.append("\t\t/** @brief 用户自定义的 bus-off 退避时间回调；NULL = 用固定 BorTime */")
		lines.append("\t\t.UserGetBusOffDelayFnc    = NULL,")
		lines.append("\t\t/** @brief L1（快速恢复）等待时间 */")
		lines.append("\t\t.BorTimeL1                = %s," % _ms(net.bor_time_l1_ms))
		lines.append("\t\t/** @brief L2（慢速恢复）等待时间 */")
		lines.append("\t\t.BorTimeL2                = %s," % _ms(net.bor_time_l2_ms))
		lines.append("\t\t/** @brief 重启后等\"发送已确保\"的时间 */")
		lines.append("\t\t.BorTimeTxEnsured         = %s," % _ms(net.bor_time_tx_ensured_ms))
		lines.append("\t\t/** @brief Tx 超时恢复窗口 */")
		lines.append("\t\t.TxRecoveryTime           = %s," % _ms(net.tx_recovery_time_ms))
		lines.append("\t\t/** @brief 连续 bus-off 超过这个次数就从 L1 升级到 L2 */")
		lines.append("\t\t.BorCounterL1ToL2         = %du," % net.bor_counter_l1_to_l2)
		lines.append("\t\t/** @brief 控制器号 */")
		lines.append("\t\t.ControllerId             = %du," % net.controller_id)
		lines.append("\t\t/** @brief 收发器号 */")
		lines.append("\t\t.TransceiverId            = %du," % net.transceiver_id)
		if net.use_com:
			lines.append("\t\t/** @brief 上报给 ComM 的通道号，与 ComM_Cfg.c 的 smHandle 对应 */")
			lines.append("\t\t.ComMHandle               = %du," % net.comm_handle)
		lines.append("\t\t/** @brief 不用\"轮询 Tx 确认\"的方式判断恢复完成 */")
		lines.append("\t\t.BorTxConfirmationPolling = %s,"
		             % _bool(net.bor_tx_confirmation_polling))
		lines.append("\t\t/** @brief 收发器是否支持部分网络（PN） */")
		lines.append("\t\t.CanTrcvPnEnabled         = %s,"
		             % _bool(net.can_trcv_pn_enabled))
		lines.append("\t},")
	lines.extend([
		"};",
		"",
		"/* ============================ [ 运行期上下文 ] ============================ */",
		"",
		"static CanSM_ChannelContextType CanSm_ChannelContexts[ARRAY_SIZE(CanSM_NetworkConfigs)];",
		"",
		"/* ============================ [ 总表 ] ============================ */",
		"",
		"const CanSM_ConfigType CanSM_Config = {",
		"\t.networks              = CanSM_NetworkConfigs,",
		"\t.contexts              = CanSm_ChannelContexts,",
		"\t.numOfNetworks         = (uint8_t)ARRAY_SIZE(CanSM_NetworkConfigs),",
		"\t/** @brief 模式请求重发次数上限（CanIf 同步返回，正常一次就成功） */",
		"\t.ModeRequestRepetitionMax = %du," % options.mode_request_repetition_max,
		"\t.RequestRepetitionTime    = %s,"
		% _ms(options.request_repetition_time_ms),
		"};",
		"",
	])
	return "\n".join(lines)
