/**
 * @file    CanTrcv_Cfg.c
 * @brief   CAN 收发器配置表：各通道 STB 引脚
 *
 * @generated
 *
 * @warning 本文件由 tools/new_config_tool 从 cantrcv.yaml 生成，不要手改。
 *          改引脚请改 cantrcv.yaml，并同步核对 Dio_Cfg.h 的通道定义。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanTrcv_Cfg.h"

#include "Dio_Cfg.h"

static const CanTrcv_ChannelCfgType CanTrcv_Channels[CANTRCV_CFG_NUM_CHANNELS] = {
	{
		.stbPin      = DIO_CHANNEL_CAN0_STB,
		.normalLevel = STD_LOW,          /* TJA1044：低 = NORMAL */
	},
	{
		.stbPin      = DIO_CHANNEL_CAN1_STB,
		.normalLevel = STD_LOW,          /* TJA1044：低 = NORMAL */
	},
};

const CanTrcv_ConfigType CanTrcv_Config = {
	.channels      = CanTrcv_Channels,
	.numOfChannels = (uint8_t)CANTRCV_CFG_NUM_CHANNELS,
};
