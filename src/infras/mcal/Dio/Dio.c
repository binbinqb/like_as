/**
 * @file    Dio.c
 * @brief   Dio 驱动实现：通道/端口/通道组电平读写
 *
 * @details 端口级与通道组级操作通过遍历通道映射表实现（平台层只提供
 *          单引脚读写）；这样不依赖厂商端口寄存器抽象，换板子只改配置。
 *          通道组按 R25-11 ECUC_Dio_00150/00151 的语义处理：`mask` 是端口上的
 *          物理位，`offset` 是组最低位位置；读先与掩码再右移，写只改组内通道，
 *          组外位不读也不写。
 *
 * @author  binbina
 * @version V2.1.0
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

#if defined(USE_DET)
/**
 * @brief Check a channel group against the configured mask/offset semantics.
 * @param[in] group Non-NULL channel group definition.
 * @return TRUE when the port fits the channel table, the mask is non-zero,
 *         the offset addresses a 32-bit port and every masked bit is at or
 *         above the offset.
 * @note Mask bits are physical port positions (ECUC_Dio_00150) and offset is
 *       the LSB position of the group (ECUC_Dio_00151). A masked bit below the
 *       offset would disappear when the result is shifted right, so such a
 *       group is reported as invalid instead of silently returning wrong data.
 * @note 组配置合法性只跟随 DET 开关校验；目标默认关闭 DET（无运行时代价），
 *       此时依赖生成配置的 mask/offset 正确。
 */
static boolean Dio_IsGroupValid(const Dio_ChannelGroupType *group)
{
	Dio_PortLevelType belowOffset;

	if ((group->port > 0xFFu) || (0u == group->mask) || (group->offset >= 32u))
	{
		return FALSE;
	}
	belowOffset = ((Dio_PortLevelType)1u << group->offset) - 1u;
	return (0u == (group->mask & belowOffset)) ? TRUE : FALSE;
}
#endif /* USE_DET */

Dio_PortLevelType Dio_ReadChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr)
{
	Dio_PortLevelType portLevel;

	DET_VALIDATE(NULL != ChannelGroupIdPtr, 0x04u, DIO_E_PARAM_POINTER, return 0u);
	DET_VALIDATE(Dio_IsGroupValid(ChannelGroupIdPtr), 0x04u,
	             DIO_E_PARAM_INVALID_GROUP, return 0u);

	portLevel = Dio_ReadPort(ChannelGroupIdPtr->port);

	/* 掩码是物理位：先与掩码再右移，结果右对齐到 LSB（SWS_Dio_00092/00093）。
	 * 若先右移，offset 以上的位会被当成低位截掉，标准配置下读回恒为 0。 */
	return (Dio_PortLevelType)((portLevel & ChannelGroupIdPtr->mask) >>
	                           ChannelGroupIdPtr->offset);
}

void Dio_WriteChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr, Dio_PortLevelType Level)
{
	Dio_PortLevelType groupBits;
	uint16_t index;

	DET_VALIDATE(NULL != ChannelGroupIdPtr, 0x05u, DIO_E_PARAM_POINTER, return);
	DET_VALIDATE(Dio_IsGroupValid(ChannelGroupIdPtr), 0x05u,
	             DIO_E_PARAM_INVALID_GROUP, return);

	/* 先把组值左移到物理位（Level bit0 = 组的 offset 位），再按 mask 取组内位 */
	groupBits = (Dio_PortLevelType)((Level << ChannelGroupIdPtr->offset) &
	                                ChannelGroupIdPtr->mask);

	/* 平台只有单引脚写，没有受保护的整端口掩码写：按组内通道逐位写，
	 * 组外通道既不读也不写，因此不会覆盖组外的并发更新（SWS_Dio_00040）；
	 * 前提是同一组的写请求由单一上下文串行发起。 */
	for (index = 0u; index < DIO_CONFIG->numOfChannels; index++)
	{
		const Dio_ChannelConfigType *channel = &DIO_CONFIG->channels[index];
		Dio_LevelType bit;

		if (channel->port != (uint8_t)ChannelGroupIdPtr->port)
		{
			continue;
		}
		if (0u == ((ChannelGroupIdPtr->mask >> channel->pin) & 0x01u))
		{
			continue;
		}

		bit = (0u != ((groupBits >> channel->pin) & 0x01u)) ? STD_HIGH : STD_LOW;
		DioAc_WriteChannel((Dio_ChannelType)index, channel, bit);
	}
}

#endif /* USE_DIO */
