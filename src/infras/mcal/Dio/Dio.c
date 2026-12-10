/**
 * @file    Dio.c
 * @brief   Dio 驱动实现：通道/端口/通道组电平读写
 *
 * @details 端口级与通道组级操作通过遍历通道映射表实现（平台层只提供
 *          单引脚读写）；这样不依赖厂商端口寄存器抽象，换板子只改配置。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifdef USE_DIO

#include "Dio.h"
#include "Dio_Cfg.h"
#include "Dio_Priv.h"
#include "Det.h"

/* ============================ [ 数据 ] ============================ */

extern const Dio_ConfigType Dio_Config;

#define DIO_CONFIG  (&Dio_Config)

/* ============================ [ 单通道 ] ============================ */

Dio_LevelType Dio_ReadChannel(Dio_ChannelType ChannelId)
{
	DET_VALIDATE(ChannelId < DIO_CONFIG->numOfChannels, 0x00u,
	             DIO_E_PARAM_INVALID_CHANNEL_ID, return STD_LOW);

	return DioAc_ReadChannel(ChannelId, &DIO_CONFIG->channels[ChannelId]);
}

void Dio_WriteChannel(Dio_ChannelType ChannelId, Dio_LevelType Level)
{
	DET_VALIDATE(ChannelId < DIO_CONFIG->numOfChannels, 0x01u,
	             DIO_E_PARAM_INVALID_CHANNEL_ID, return);
	DET_VALIDATE((STD_LOW == Level) || (STD_HIGH == Level), 0x01u,
	             DIO_E_PARAM_POINTER, return);

	DioAc_WriteChannel(ChannelId, &DIO_CONFIG->channels[ChannelId], Level);
}

/* ============================ [ 端口 ] ============================ */

Dio_PortLevelType Dio_ReadPort(Dio_PortType PortId)
{
	Dio_PortLevelType level = 0u;
	uint16_t index;

	DET_VALIDATE(PortId <= 0xFFu, 0x02u, DIO_E_PARAM_INVALID_PORT_ID, return 0u);

	for (index = 0u; index < DIO_CONFIG->numOfChannels; index++)
	{
		const Dio_ChannelConfigType *channel = &DIO_CONFIG->channels[index];
		if (channel->port == (uint8_t)PortId)
		{
			if (STD_HIGH == DioAc_ReadChannel((Dio_ChannelType)index, channel))
			{
				level |= (Dio_PortLevelType)(1uL << channel->pin);
			}
		}
	}
	return level;
}

void Dio_WritePort(Dio_PortType PortId, Dio_PortLevelType Level)
{
	uint16_t index;

	DET_VALIDATE(PortId <= 0xFFu, 0x03u, DIO_E_PARAM_INVALID_PORT_ID, return);

	for (index = 0u; index < DIO_CONFIG->numOfChannels; index++)
	{
		const Dio_ChannelConfigType *channel = &DIO_CONFIG->channels[index];
		if (channel->port == (uint8_t)PortId)
		{
			Dio_LevelType bit = ((Level >> channel->pin) & 0x01u) ? STD_HIGH : STD_LOW;
			DioAc_WriteChannel((Dio_ChannelType)index, channel, bit);
		}
	}
}

/* ============================ [ 通道组 ] ============================ */

Dio_PortLevelType Dio_ReadChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr)
{
	Dio_PortLevelType portLevel;

	DET_VALIDATE(NULL != ChannelGroupIdPtr, 0x04u, DIO_E_PARAM_POINTER, return 0u);

	portLevel = Dio_ReadPort(ChannelGroupIdPtr->port);
	return (Dio_PortLevelType)((portLevel >> ChannelGroupIdPtr->offset) &
	                           ChannelGroupIdPtr->mask);
}

void Dio_WriteChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr, Dio_PortLevelType Level)
{
	Dio_PortLevelType portLevel;

	DET_VALIDATE(NULL != ChannelGroupIdPtr, 0x05u, DIO_E_PARAM_POINTER, return);

	portLevel = Dio_ReadPort(ChannelGroupIdPtr->port);
	portLevel &= (Dio_PortLevelType)~((ChannelGroupIdPtr->mask) << ChannelGroupIdPtr->offset);
	portLevel |= (Dio_PortLevelType)((Level & ChannelGroupIdPtr->mask) <<
	                                 ChannelGroupIdPtr->offset);
	Dio_WritePort(ChannelGroupIdPtr->port, portLevel);
}

#endif /* USE_DIO */
