/**
 * @file    Nm.c
 * @brief   网络管理接口层实现（SWS_Nm 子集）
 *
 * @details 只做三件事：
 *          1. 按 `busType` 把请求转发给具体总线 NM（本工程为 CanNm）；
 *          2. 把具体总线 NM 的上报转发给 ComM；
 *          3. 提供 `Nm_GetState` 统一查询。
 *
 * @note 本工程用 `USE_NM` 编译开关控制整个文件是否参与构建（与 AS 行为一致）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Nm.h"
#include "Nm_Priv.h"
#include "CanNm.h"
#include "ComM.h"
#include "Det.h"

#ifdef USE_NM

/* ============================ [ 数据 ] ============================ */

extern const Nm_ConfigType Nm_Config;

#define NM_CFG  (&Nm_Config)

/* ============================ [ 内部：按总线类型分发 ] ============================ */

static const Nm_ChannelConfigType *Nm_Channel(NetworkHandleType handle)
{
	return &NM_CFG->channelConfigs[handle];
}

/* ============================ [ 公共：请求 ] ============================ */

void Nm_Init(const Nm_ConfigType *configPtr)
{
	(void)configPtr;   /* 编译期静态配置 */
}

Std_ReturnType Nm_PassiveStartUp(NetworkHandleType networkHandle)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(networkHandle < NM_CFG->numOfChannels, 0x01,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);  /* @SWS_Nm_00488 */

	config = Nm_Channel(networkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_PassiveStartUp(config->handle);
	}
	return ret;
}

Std_ReturnType Nm_NetworkRequest(NetworkHandleType networkHandle)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(networkHandle < NM_CFG->numOfChannels, 0x02,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);  /* @SWS_Nm_00489 */

	config = Nm_Channel(networkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_NetworkRequest(config->handle);
	}
	return ret;
}

Std_ReturnType Nm_NetworkRelease(NetworkHandleType networkHandle)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(networkHandle < NM_CFG->numOfChannels, 0x03,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);  /* @SWS_Nm_00490 */

	config = Nm_Channel(networkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_NetworkRelease(config->handle);
	}
	return ret;
}

Std_ReturnType Nm_DisableCommunication(NetworkHandleType networkHandle)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(networkHandle < NM_CFG->numOfChannels, 0x04,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);

	config = Nm_Channel(networkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_DisableCommunication(config->handle);
	}
	return ret;
}

Std_ReturnType Nm_EnableCommunication(NetworkHandleType networkHandle)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(networkHandle < NM_CFG->numOfChannels, 0x05,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);

	config = Nm_Channel(networkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_EnableCommunication(config->handle);
	}
	return ret;
}

Std_ReturnType Nm_GetState(NetworkHandleType nmNetworkHandle, Nm_StateType *nmStatePtr,
                           Nm_ModeType *nmModePtr)
{
	Std_ReturnType ret = E_NOT_OK;
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(nmNetworkHandle < NM_CFG->numOfChannels, 0x0E,
	             NM_E_INVALID_CHANNEL, return E_NOT_OK);  /* @SWS_Nm_00500 */

	config = Nm_Channel(nmNetworkHandle);
	if (NM_BUSNM_CANNM == config->busType)
	{
		ret = CanNm_GetState(config->handle, nmStatePtr, nmModePtr);
	}
	return ret;
}

/* ============================ [ 公共：上报 ComM ] ============================ */

void Nm_NetworkStartIndication(NetworkHandleType nmNetworkHandle)
{
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(nmNetworkHandle < NM_CFG->numOfChannels, 0x11,
	             NM_E_INVALID_CHANNEL, return);

	config = Nm_Channel(nmNetworkHandle);
	ComM_Nm_NetworkStartIndication(config->ComMHandle);
}

void Nm_NetworkMode(NetworkHandleType nmNetworkHandle)
{
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(nmNetworkHandle < NM_CFG->numOfChannels, 0x12,
	             NM_E_INVALID_CHANNEL, return);

	config = Nm_Channel(nmNetworkHandle);
	ComM_Nm_NetworkMode(config->ComMHandle);
}

void Nm_BusSleepMode(NetworkHandleType nmNetworkHandle)
{
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(nmNetworkHandle < NM_CFG->numOfChannels, 0x14,
	             NM_E_INVALID_CHANNEL, return);

	config = Nm_Channel(nmNetworkHandle);
	ComM_Nm_BusSleepMode(config->ComMHandle);
}

void Nm_PrepareBusSleepMode(NetworkHandleType nmNetworkHandle)
{
	const Nm_ChannelConfigType *config;

	DET_VALIDATE(nmNetworkHandle < NM_CFG->numOfChannels, 0x13,
	             NM_E_INVALID_CHANNEL, return);

	config = Nm_Channel(nmNetworkHandle);
	ComM_Nm_PrepareBusSleepMode(config->ComMHandle);
}

/* ============================ [ 公共：可选通知（本工程无消费者） ] ============================ */

void Nm_TxTimeoutException(NetworkHandleType nmNetworkHandle)
{
	(void)nmNetworkHandle;
}

void Nm_RepeatMessageIndication(NetworkHandleType nmNetworkHandle)
{
	(void)nmNetworkHandle;
}

void Nm_RemoteSleepIndication(NetworkHandleType nmNetworkHandle)
{
	(void)nmNetworkHandle;
}

void Nm_RemoteSleepCancellation(NetworkHandleType nmNetworkHandle)
{
	(void)nmNetworkHandle;
}

void Nm_CoordReadyToSleepIndication(NetworkHandleType nmChannelHandle)
{
	(void)nmChannelHandle;
}

void Nm_CoordReadyToSleepCancellation(NetworkHandleType nmChannelHandle)
{
	(void)nmChannelHandle;
}

void Nm_StateChangeNotification(NetworkHandleType nmNetworkHandle,
                                Nm_StateType nmPreviousState, Nm_StateType nmCurrentState)
{
	(void)nmNetworkHandle;
	(void)nmPreviousState;
	(void)nmCurrentState;
}

void Nm_CarWakeUpIndication(NetworkHandleType nmChannelHandle)
{
	(void)nmChannelHandle;
}

void Nm_MainFunction(void)
{
	/* 分发层无周期任务 */
}

void Nm_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x0F, NM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_NM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}

#endif /* USE_NM */
