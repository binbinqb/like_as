# -*- coding: utf-8 -*-
"""新配置工具：CanTrcv 层 C 代码渲染（.c 与 .h 整文件生成）。"""

from tools.new_config_tool import model_cantrcv as trcv


def render_h(model):
	num = len(model.channels)
	return """/**
 * @file    CanTrcv_Cfg.h
 * @brief   CAN 收发器配置：每通道 STB 引脚与正常态电平
 *
 * @generated
 *
 * @details 由 tools/new_config_tool 从 cantrcv.yaml 生成，不要手改。
 *          CanTrcv 驱动只认引脚与电平，不认波特率/邮箱（那些归 Can 层）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANTRCV_CFG_H
#define CANTRCV_CFG_H

#include "CanTrcv.h"
#include "Dio.h"

/** @brief 收发器通道数（与 Can 通道一一对应） */
#define CANTRCV_CFG_NUM_CHANNELS    (%du)

/** @brief 单通道收发器配置 */
typedef struct
{
\tDio_ChannelType stbPin;      /**< STB 引脚 */
\tDio_LevelType   normalLevel; /**< NORMAL 态电平（TJA1044 = STD_LOW） */
} CanTrcv_ChannelCfgType;

/** @brief 收发器驱动配置 */
struct CanTrcv_Config_s
{
\tconst CanTrcv_ChannelCfgType *channels;
\tuint8_t                       numOfChannels;
};

/** @brief 工程配置表（定义在 CanTrcv_Cfg.c） */
extern const CanTrcv_ConfigType CanTrcv_Config;

#endif /* CANTRCV_CFG_H */
""" % num


def render_c(model):
	lines = [
		"/**",
		" * @file    CanTrcv_Cfg.c",
		" * @brief   CAN 收发器配置表：各通道 STB 引脚",
		" *",
		" * @generated",
		" *",
		" * @warning 本文件由 tools/new_config_tool 从 cantrcv.yaml 生成，不要手改。",
		" *          改引脚请改 cantrcv.yaml，并同步核对 Dio_Cfg.h 的通道定义。",
		" *",
		" * @author  binbina",
		" * @version V2.0.0",
		" */",
		"",
		'#include "CanTrcv_Cfg.h"',
		"",
		'#include "Dio_Cfg.h"',
		"",
		"static const CanTrcv_ChannelCfgType CanTrcv_Channels[CANTRCV_CFG_NUM_CHANNELS] = {",
	]
	for channel in model.channels:
		lines.append("\t{")
		lines.append("\t\t.stbPin      = %s," % channel.stb_pin)
		lines.append("\t\t.normalLevel = %s,          /* TJA1044：低 = NORMAL */"
		             % channel.normal_level)
		lines.append("\t},")
	lines.extend([
		"};",
		"",
		"const CanTrcv_ConfigType CanTrcv_Config = {",
		"\t.channels      = CanTrcv_Channels,",
		"\t.numOfChannels = (uint8_t)CANTRCV_CFG_NUM_CHANNELS,",
		"};",
	])
	return "\n".join(lines) + "\n"
