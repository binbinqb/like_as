/**
 * @file    CanTrcv_Cfg.c
 * @brief   CAN 收发器配置表：CAN0/CAN1 的 STB 引脚
 *
 * @warning 当前手写；后续由配置工具生成。改引脚请同时核对
 *          `Can_Cfg.c` 的通道表与 `Port_Cfg.c` 的引脚复用。
 *
 * @author  binbina
 * @version V1.0.0
 */

#include "CanTrcv_Cfg.h"

#include "Dio_Cfg.h"

static const CanTrcv_ChannelCfgType CanTrcv_Channels[CANTRCV_CFG_NUM_CHANNELS] = {
	{
		.stbPin      = DIO_CHANNEL_CAN0_STB,
		.normalLevel = STD_LOW,          /* TJA1044：低 = NORMAL */
	},
	{
		.stbPin      = DIO_CHANNEL_CAN1_STB,  /* PTE13 */
		.normalLevel = STD_LOW,
	},
};

const CanTrcv_ConfigType CanTrcv_Config = {
	.channels      = CanTrcv_Channels,
	.numOfChannels = (uint8_t)CANTRCV_CFG_NUM_CHANNELS,
};
