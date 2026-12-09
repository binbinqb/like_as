/**
 * @file    CanTrcv.c
 * @brief   CAN 收发器驱动实现：STB 引脚的模式控制
 *
 * @details 收发器模式只由一个 STB 引脚决定（TJA1044：低 = NORMAL）：
 *
 *          | 模式 | STB 电平 |
 *          |------|----------|
 *          | `CANTRCV_TRCVMODE_NORMAL`  | `normalLevel` |
 *          | `CANTRCV_TRCVMODE_STANDBY` | 反相电平 |
 *          | `CANTRCV_TRCVMODE_SLEEP`   | 反相电平（本板 STANDBY/SLEEP 同电平） |
 *
 *          模式状态由本模块持有，`CanIf_GetTrcvMode()` 通过 `CanTrcv_GetOpMode()`
 *          读取，避免"驱动说 NORMAL、查询说 SLEEP"的双份状态。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanTrcv.h"
#include "CanTrcv_Cfg.h"

#include "Dio.h"
#include "Modules.h"

/* ============================ [ 数据 ] ============================ */

/** @brief 每通道当前模式 */
static CanTrcv_TrcvModeType s_opMode[CANTRCV_CFG_NUM_CHANNELS];

/** @brief 是否已初始化 */
static bool s_initialized;

/** @brief 配置（Init 前为 NULL） */
static const CanTrcv_ConfigType *s_config;

/* ============================ [ 内部 ] ============================ */

/** @brief 取通道配置；越界或未初始化返回 NULL */
static const CanTrcv_ChannelCfgType *CanTrcv_Channel(uint8_t transceiver)
{
	if ((!s_initialized) || (s_config == NULL) ||
	    (transceiver >= s_config->numOfChannels))
	{
		return NULL;
	}
	return &s_config->channels[transceiver];
}

/** @brief 把 STB 引脚写到指定模式对应的电平 */
static void CanTrcv_WritePin(const CanTrcv_ChannelCfgType *cfg,
                             CanTrcv_TrcvModeType opMode)
{
	Dio_LevelType level;

	if (CANTRCV_TRCVMODE_NORMAL == opMode)
	{
		level = cfg->normalLevel;
	}
	else
	{
		level = (~cfg->normalLevel) & STD_HIGH;
	}

	Dio_WriteChannel(cfg->stbPin, level);
}

/* ============================ [ 接口 ] ============================ */

void CanTrcv_Init(const CanTrcv_ConfigType *ConfigPtr)
{
	uint8_t ch;

	s_config = (ConfigPtr != NULL) ? ConfigPtr : &CanTrcv_Config;

	for (ch = 0u; ch < s_config->numOfChannels; ch++)
	{
		s_opMode[ch] = CANTRCV_TRCVMODE_SLEEP;
		CanTrcv_WritePin(&s_config->channels[ch], CANTRCV_TRCVMODE_SLEEP);
	}

	s_initialized = true;
}

void CanTrcv_DeInit(void)
{
	uint8_t ch;

	if (!s_initialized)
	{
		return;
	}

	for (ch = 0u; ch < s_config->numOfChannels; ch++)
	{
		CanTrcv_WritePin(&s_config->channels[ch], CANTRCV_TRCVMODE_SLEEP);
		s_opMode[ch] = CANTRCV_TRCVMODE_SLEEP;
	}

	s_initialized = false;
}

Std_ReturnType CanTrcv_SetOpMode(uint8_t Transceiver, CanTrcv_TrcvModeType OpMode)
{
	const CanTrcv_ChannelCfgType *cfg = CanTrcv_Channel(Transceiver);

	if ((cfg == NULL) || (OpMode > CANTRCV_TRCVMODE_NORMAL))
	{
		return E_NOT_OK;
	}

	CanTrcv_WritePin(cfg, OpMode);
	s_opMode[Transceiver] = OpMode;

	return E_OK;
}

Std_ReturnType CanTrcv_GetOpMode(uint8_t Transceiver, CanTrcv_TrcvModeType *OpMode)
{
	if ((CanTrcv_Channel(Transceiver) == NULL) || (OpMode == NULL))
	{
		return E_NOT_OK;
	}

	*OpMode = s_opMode[Transceiver];

	return E_OK;
}

void CanTrcv_MainFunction(void)
{
	/* 本方案没有需要轮询的收发器状态 */
}

void CanTrcv_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	if (versionInfo == NULL)
	{
		return;
	}

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CANTRCV;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
