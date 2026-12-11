# -*- coding: utf-8 -*-
"""新配置工具：CanTp 层渲染（共享头 + App/Boot 两份 C）。"""

import model_cantp as cantp


def _period(ms, period):
	return "CANTP_CONVERT_MS_TO_MAIN_CYCLES(%du)" % ms if ms else "(0u)"


def render_h(model):
	channel = model.channels[0]
	options = model.options
	lines = [
		"/**",
		" * @file    CanTp_Cfg.h",
		" * @brief   CAN Transport Layer 的通道编号与时序参数",
		" *",
		" * @generated",
		" *",
		" * @details 由 tools/new_config_tool 从 cantp.yaml 生成，不要手改。",
		" *          时间常量的单位是\"主函数周期数\"，不是毫秒：",
		" *          `CANTP_CONVERT_MS_TO_MAIN_CYCLES(1000)` = 100 个 10 ms 周期。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		"#ifndef CANTP_CFG_H",
		"#define CANTP_CFG_H",
		"",
		"/* ============================ [ 通道 ] ============================ */",
		"",
		"/** @brief 物理寻址诊断通道（0x7E0 收 / 0x7E8 发） */",
		"#define CANTP_CHL_%s               (0u)" % channel.name,
		"",
		"/** @brief 通道总数 */",
		"#define CANTP_CFG_NUM_CHANNELS      (%du)" % len(model.channels),
		"",
		"/* ============================ [ 周期 ] ============================ */",
		"",
		"/** @brief `CanTp_MainFunction()` 的调用周期（ms），必须与主循环一致 */",
		"#define CANTP_MAIN_FUNCTION_PERIOD  (%du)" % options.main_function_period,
		"",
		"/**",
		" * @brief `CanTp_MainFunction_Fast()` 的实际调度周期（ms）",
		" *",
		" * @details STmin 按它换算成\"实际经过拍数\"：亚毫秒值和不能被本周期整除",
		" *          的值向上取整到 1 拍，保证协议下限。本工程 Fast 与 Main 同在",
		" *          10 ms 周期表里，所以是 10。",
		" */",
		"#define CANTP_CFG_FAST_FUNCTION_PERIOD (%du)" % options.fast_function_period,
		"",
		"/** @brief 毫秒 → 主函数周期数（向上取整，宁可多等不早超时） */",
		"#define CANTP_CONVERT_MS_TO_MAIN_CYCLES(x)                                         \\",
		"\t(((x) + CANTP_MAIN_FUNCTION_PERIOD - 1u) / CANTP_MAIN_FUNCTION_PERIOD)",
		"",
		"/* ============================ [ 时序（ISO 15765-2） ] ============================ */",
		"",
		"/** @brief N_As：发送方等\"CAN 帧发出去\"的超时 */",
		"#define CANTP_CFG_N_AS              %s" % _period(channel.n_as_ms, options.main_function_period),
		"",
		"/** @brief N_Bs：发送方等\"收到流控帧\"的超时 */",
		"#define CANTP_CFG_N_BS              %s" % _period(channel.n_bs_ms, options.main_function_period),
		"",
		"/** @brief N_Cr：接收方等\"收到下一个连续帧\"的超时 */",
		"#define CANTP_CFG_N_CR              %s" % _period(channel.n_cr_ms, options.main_function_period),
		"",
		"/** @brief STmin：两个连续帧之间的最小间隔（ms），0 = 尽快发。接收方回给对端的编码 */",
		"#define CANTP_CFG_STMIN             (%du)" % channel.st_min_ms,
		"",
		"/** @brief BS：块大小，一帧流控允许对方连发几个 CF。0 = 不再发流控 */",
		"#define CANTP_CFG_BS                (%du)" % channel.block_size,
		"",
		"/** @brief 接收方最多发几个\"wait\"流控（不能是 0xFF） */",
		"#define CANTP_CFG_RX_WFT_MAX        (%du)" % channel.rx_wft_max,
		"",
		"/** @brief 链路层数据长度：经典 CAN 是 8 */",
		"#define CANTP_CFG_LL_DL             (%du)" % channel.ll_dl,
		"",
		"/** @brief 帧内填充值（0xCC 便于在分析仪上区分填充与数据） */",
		"#define CANTP_CFG_PADDING           (0x%02Xu)" % channel.padding,
		"",
		"/** @brief 单通道 N-PDU 缓冲长度（>= LL_DL，留够一帧即可） */",
		"#define CANTP_CFG_DATA_SIZE         (%du)" % options.data_size,
		"",
		"/* ============================ [ 行为开关 ] ============================ */",
		"",
		"/**",
		" * @brief 用\"发送确认\"驱动分段状态机",
		" *",
		" * @details 打开：`CanTp_SendCF()` 之后由 `CanTp_TxConfirmation()`（CanIf 的",
		" *          发送完成）推进；关闭：靠 1 ms 的 `CanTp_MainFunction_Fast()`",
		" *          无条件推进，且完全绕过 STmin。本工程用前者，STmin 语义才正确。",
		" */",
	]
	if options.use_tx_confirmation:
		lines.append("#define CANTP_USE_TX_CONFIRMATION")
	else:
		lines.append("/* #define CANTP_USE_TX_CONFIRMATION */")
	lines.extend([
		"",
		"/** @brief 收发确认在 CAN 中断上下文里跑（CVM0146） */",
	])
	if options.use_critical:
		lines.append("#define USE_CANTP_CRITICAL")
	else:
		lines.append("/* #define USE_CANTP_CRITICAL */")
	lines.extend(["", "#endif /* %s */" % cantp.HEADER_GUARD, ""])
	return "\n".join(lines)


def render_c(model, variant):
	"""生成一份 CanTp_Cfg.c。App/Boot 内容一致，只有文件说明不同。"""
	channel = model.channels[0]
	lines = [
		"/**",
		" * @file    CanTp_Cfg.c",
		" * @brief   CanTp 通道表：%s 版（由 tools/new_config_tool 从 cantp.yaml 生成）" % variant,
		" *",
		" * @generated",
		" *",
		" * @details App 与 Boot 各一份：参数与时序头文件共享，区别只在各自镜像的",
		" *          CanIf / PduR 编号（宏在编译时解析），避免两边参数分叉。",
		" *          改参数请改 cantp.yaml，然后跑 tool.py cantp-generate --write。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		'#include "CanTp_Cfg.h"',
		'#include "CanTp.h"',
		'#include "CanTp_Priv.h"',
		"",
		'#include "CanIf_Cfg.h"',
		'#include "PduR_Cfg.h"',
		"",
		"/* ============================ [ 数据 ] ============================ */",
		"",
		"/**",
		" * @brief 通道的 N-PDU 收发缓冲",
		" * @note  这是一个 CAN 帧的落点，不是整包缓冲；长度必须 >= LL_DL。",
		" */",
		"static uint8_t CanTp_%sData[CANTP_CFG_DATA_SIZE];" % channel.name,
		"",
		"/** @brief 通道配置表（下标即通道号） */",
		"static const CanTp_ChannelConfigType CanTp_ChannelConfigs[CANTP_CFG_NUM_CHANNELS] = {",
		"\t{",
		"\t\t.data = CanTp_%sData," % channel.name,
		"\t\t.AddressingFormat = %s," % channel.addressing,
		"\t\t.CanIfTxPduId = (PduIdType)%s," % channel.can_if_tx_pdu,
		"\t\t.PduR_RxPduId = (PduIdType)%s," % channel.pdur_rx_pdu,
		"\t\t.PduR_TxPduId = (PduIdType)%s," % channel.pdur_tx_pdu,
		"\t\t.N_As = (uint16_t)CANTP_CFG_N_AS,",
		"\t\t.N_Bs = (uint16_t)CANTP_CFG_N_BS,",
		"\t\t.N_Cr = (uint16_t)CANTP_CFG_N_CR,",
		"\t\t.STmin = (uint8_t)CANTP_CFG_STMIN,",
		"\t\t.BS = (uint8_t)CANTP_CFG_BS,",
		"\t\t.N_TA = %du,   /* STANDARD 寻址不用 */" % channel.n_ta,
		"\t\t.CanTpRxWftMax = (uint8_t)CANTP_CFG_RX_WFT_MAX,",
		"\t\t.LL_DL = (uint8_t)CANTP_CFG_LL_DL,",
		"\t\t.padding = (uint8_t)CANTP_CFG_PADDING,",
		"\t\t.comType = %s," % channel.com_type,
		"\t},",
		"};",
		"",
		"/** @brief 通道运行上下文（状态机、定时器、SN 等），运行期改写 */",
		"static CanTp_ChannelContextType CanTp_ChannelContexts[CANTP_CFG_NUM_CHANNELS];",
		"",
		"/* ============================ [ 总表 ] ============================ */",
		"",
		"const CanTp_ConfigType CanTp_Config = {",
		"\tCanTp_ChannelConfigs,",
		"\tCanTp_ChannelContexts,",
		"\t(uint8_t)ARRAY_SIZE(CanTp_ChannelConfigs),",
		"};",
		"",
	]
	return "\n".join(lines)
