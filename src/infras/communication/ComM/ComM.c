/**
 * @file    ComM.c
 * @brief   通信管理（SWS_ComM 子集：单通道、单用户仲裁）
 *
 * @details 通道状态机（与 SWS_ComM 图 3 一致）：
 *          @code
 *          NO_COM_NO_PENDING ──用户/NM 请求──→ NO_COM_REQUEST_PENDING
 *                ↑                                   │ CanSM 已 FULL
 *                │                                   ├→ Nm_NetworkRequest
 *                │                                   └→ Nm_PassiveStartUp
 *                │                                        ↓
 *                │                              FULL_COM_NETWORK_REQUESTED
 *                │                                   │ 用户释放
 *                │                                   ↓
 *                │                              FULL_COM_READY_SLEEP
 *                │                                   │ NM 进入 PrepareBusSleep
 *                │                                   ↓
 *                └────────────── NO_COM ←──── SILENT_COM
 *          @endcode
 *
 *          @note `ComM_BusSM_ModeIndication` 在本实现里是空操作：CanSM 的模式
 *          通过 `CanSM_GetCurrentComMode()` 查询获取（SWS 允许），这样
 *          ComM 不需要在中断上下文里重入状态机。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "ComM.h"
#include "ComM_Priv.h"
#include "CanSM.h"
#include "Nm.h"
#include "Det.h"

/* ============================ [ 数据 ] ============================ */

extern const ComM_ConfigType ComM_Config;

#define COMM_CFG  (&ComM_Config)

/* ============================ [ 内部：BusSM / Nm 适配 ] ============================ */

static Std_ReturnType ComM_BusSM_RequestMode(NetworkHandleType channel, ComM_ModeType mode)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->busType)
	{
		case COMM_BUS_TYPE_CAN:
			return CanSM_RequestComMode(config->smHandle, mode);
		default:
			return E_NOT_OK;
	}
}

static Std_ReturnType ComM_BusSM_GetCurrentComMode(NetworkHandleType channel,
                                                   ComM_ModeType *mode)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->busType)
	{
		case COMM_BUS_TYPE_CAN:
			return CanSM_GetCurrentComMode(config->smHandle, mode);
		default:
			return E_NOT_OK;
	}
}

static Std_ReturnType ComM_Nm_Request(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->NmVariant)
	{
		case COMM_NM_VARIANT_FULL:
			return Nm_NetworkRequest(config->nmHandle);
		case COMM_NM_VARIANT_PASSIVE:
			return Nm_PassiveStartUp(config->nmHandle);
		default:
			return E_OK;
	}
}

static Std_ReturnType ComM_Nm_PassiveStartup(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->NmVariant)
	{
		case COMM_NM_VARIANT_FULL:
		case COMM_NM_VARIANT_PASSIVE:
			return Nm_PassiveStartUp(config->nmHandle);
		default:
			return E_OK;
	}
}

static Std_ReturnType ComM_Nm_Release(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->NmVariant)
	{
		case COMM_NM_VARIANT_FULL:
		case COMM_NM_VARIANT_PASSIVE:
			return Nm_NetworkRelease(config->nmHandle);
		default:
			return E_OK;
	}
}

static Std_ReturnType ComM_Nm_GetState(NetworkHandleType channel,
                                       Nm_StateType *nmState, Nm_ModeType *nmMode)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];

	switch (config->NmVariant)
	{
		case COMM_NM_VARIANT_FULL:
		case COMM_NM_VARIANT_PASSIVE:
			return Nm_GetState(config->nmHandle, nmState, nmMode);
		default:
			return E_OK;
	}
}

/** @brief 通道当前实际通信模式（由状态机状态推导） */
static ComM_ModeType ComM_GetChannelComMode(NetworkHandleType channel)
{
	switch (COMM_CFG->channelContexts[channel].state)
	{
		case COMM_FULL_COM_NETWORK_REQUESTED:
		case COMM_FULL_COM_READY_SLEEP:
			return COMM_FULL_COMMUNICATION;
		case COMM_SILENT_COM:
			return COMM_SILENT_COMMUNICATION;
		default:
			return COMM_NO_COMMUNICATION;
	}
}

/* ============================ [ 内部：各状态主函数 ] ============================ */

/** @brief 通道请求汇总：取所有用户请求里最高的模式 */
static void ComM_ForwardChannelRequestMode(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config = &COMM_CFG->channelConfigs[channel];
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];
	ComM_ModeType mode = COMM_NO_COMMUNICATION;
	uint8_t index;

	for (index = 0u; index < config->numOfUsers; index++)
	{
		ComM_UserContextType *user = &COMM_CFG->userContexts[config->users[index]];
		if (user->requestMode > mode)
		{
			mode = user->requestMode;
		}
	}
	context->requestMode = mode;
}

static void ComM_NoComNoPending(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];
	Std_ReturnType ret;

	/* @SWS_ComM_00875：用户请求 FULL */
	if (COMM_FULL_COMMUNICATION == context->requestMode)
	{
		ret = ComM_BusSM_RequestMode(channel, COMM_FULL_COMMUNICATION);
		if (E_OK == ret)
		{
			context->state = COMM_NO_COM_REQUEST_PENDING;
		}
	}

	/* @SWS_ComM_00894：NM 上报网络启动（总线唤醒） */
	if (0u != (context->nmFlag & COMM_NM_FLAG_NETWORK_START))
	{
		ret = ComM_BusSM_RequestMode(channel, COMM_FULL_COMMUNICATION);
		if (E_OK == ret)
		{
			context->state = COMM_NO_COM_REQUEST_PENDING;
		}
	}
}

static void ComM_NoComRequestPending(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];
	Std_ReturnType ret;
	ComM_ModeType mode = COMM_NO_COMMUNICATION;
	uint8_t action;

	/* 动作优先级：等待通信许可 > 被动启动 > 用户 FULL 启动 > 回退 NO_COM */
	action = 3u;   /* 3 = 回退 NO_COM */

	if ((COMM_FULL_COMMUNICATION == context->requestMode) &&
	    (0u != (context->nmFlag & COMM_NM_FLAG_NETWORK_START)))
	{
		/* 同时有本地请求和总线唤醒：按用户 FULL 处理 */
		action = 1u;
	}
	else if (COMM_FULL_COMMUNICATION == context->requestMode)
	{
		action = 1u;
	}
	else if (0u != (context->nmFlag & COMM_NM_FLAG_NETWORK_START))
	{
		action = 2u;
	}

	if (FALSE == context->bCommunicationAllowed)
	{
		action = 0u;   /* 等待 BswM/ECU 允许通信 */
	}

	if (0u == action)
	{
		return;   /* @SWS_ComM_00895：等待通信许可 */
	}

	if (1u == action)
	{
		/* 用户请求 FULL：CanSM 已 FULL 才向 Nm 请求网络 */
		if ((E_OK == ComM_BusSM_GetCurrentComMode(channel, &mode)) &&
		    (COMM_FULL_COMMUNICATION == mode) &&
		    (E_OK == ComM_Nm_Request(channel)))
		{
			context->state = COMM_FULL_COM_NETWORK_REQUESTED;
			context->nmFlag = 0u;
		}
	}
	else if (2u == action)
	{
		/* 总线唤醒：CanSM 已 FULL 才做被动启动 */
		if ((E_OK == ComM_BusSM_GetCurrentComMode(channel, &mode)) &&
		    (COMM_FULL_COMMUNICATION == mode))
		{
			context->nmFlag &= (ComM_NmFlagType)~COMM_NM_FLAG_NETWORK_START;
			if (E_OK == ComM_Nm_PassiveStartup(channel))
			{
				context->state = COMM_FULL_COM_NETWORK_REQUESTED;
				context->nmFlag = 0u;
			}
		}
	}
	else if (E_OK == ComM_BusSM_RequestMode(channel, COMM_NO_COMMUNICATION))
	{
		/* @SWS_ComM_00897：没有请求也没唤醒 → 回 NO_COM */
		context->state = COMM_NO_COM_NO_PENDING_REQUEST;
		context->nmFlag = 0u;
	}
}

static void ComM_FullComNetworkRequested(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];

	if (COMM_NO_COMMUNICATION == context->requestMode)
	{
		/* @SWS_ComM_00133：用户释放 → ReadySleep（NM 继续维持网络） */
		context->nmFlag = 0u;
		if (E_OK == ComM_Nm_Release(channel))
		{
			context->state = COMM_FULL_COM_READY_SLEEP;
		}
	}
}

static void ComM_FullComReadySleep(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];
	Nm_StateType nmState;
	Nm_ModeType nmMode;
	Std_ReturnType ret;

	if (COMM_FULL_COMMUNICATION == context->requestMode)
	{
		/* @SWS_ComM_00882：用户重新请求 FULL */
		if (E_OK == ComM_Nm_Request(channel))
		{
			context->state = COMM_FULL_COM_NETWORK_REQUESTED;
			context->nmFlag = 0u;
		}
	}
	else if (0u != (context->nmFlag & COMM_NM_FLAG_PREPARE_BUS_SLEEP))
	{
		/* @SWS_ComM_00826：NM 准备睡眠 → 静默通信 */
		if (E_OK == ComM_BusSM_RequestMode(channel, COMM_SILENT_COMMUNICATION))
		{
			context->nmFlag &= (ComM_NmFlagType)~COMM_NM_FLAG_PREPARE_BUS_SLEEP;
			context->state = COMM_SILENT_COM;
		}
	}
	else
	{
		/* 兜底轮询 NM 状态（@SWS_ComM_00637） */
		ret = ComM_Nm_GetState(channel, &nmState, &nmMode);
		if ((E_OK == ret) && (NM_MODE_BUS_SLEEP == nmMode))
		{
			if (E_OK == ComM_BusSM_RequestMode(channel, COMM_SILENT_COMMUNICATION))
			{
				context->nmFlag &= (ComM_NmFlagType)~COMM_NM_FLAG_PREPARE_BUS_SLEEP;
				context->state = COMM_SILENT_COM;
			}
		}
	}
}

static void ComM_SilentCom(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];
	Nm_StateType nmState;
	Nm_ModeType nmMode;
	Std_ReturnType ret;

	if (COMM_FULL_COMMUNICATION == context->requestMode)
	{
		/* @SWS_ComM_00877：用户重新请求 FULL */
		if (E_OK == ComM_BusSM_RequestMode(channel, COMM_FULL_COMMUNICATION))
		{
			context->state = COMM_FULL_COM_READY_SLEEP;
		}
	}
	else if (0u != (context->nmFlag & COMM_NM_FLAG_BUS_SLEEP))
	{
		/* @SWS_ComM_00637：NM 已睡 → 通道 NO_COM */
		if (E_OK == ComM_BusSM_RequestMode(channel, COMM_NO_COMMUNICATION))
		{
			context->nmFlag &= (ComM_NmFlagType)~COMM_NM_FLAG_BUS_SLEEP;
			context->state = COMM_NO_COM_NO_PENDING_REQUEST;
		}
	}
	else if (0u != (context->nmFlag & COMM_NM_FLAG_NETWORK_MODE))
	{
		/* @SWS_ComM_00296：NM 恢复网络 → 回到 FULL ReadySleep */
		if (E_OK == ComM_BusSM_RequestMode(channel, COMM_FULL_COMMUNICATION))
		{
			context->nmFlag &= (ComM_NmFlagType)~COMM_NM_FLAG_NETWORK_MODE;
			context->state = COMM_FULL_COM_READY_SLEEP;
		}
	}
	else
	{
		/* 兜底轮询 NM 状态 */
		ret = ComM_Nm_GetState(channel, &nmState, &nmMode);
		if (E_OK == ret)
		{
			if (NM_MODE_BUS_SLEEP == nmMode)
			{
				if (E_OK == ComM_BusSM_RequestMode(channel, COMM_NO_COMMUNICATION))
				{
					context->state = COMM_NO_COM_NO_PENDING_REQUEST;
				}
			}
			else if (NM_MODE_NETWORK == nmMode)
			{
				if (E_OK == ComM_BusSM_RequestMode(channel, COMM_FULL_COMMUNICATION))
				{
					context->state = COMM_FULL_COM_READY_SLEEP;
				}
			}
		}
	}
}

static void ComM_MainFunction_Channel(NetworkHandleType channel)
{
	ComM_ChannelContextType *context = &COMM_CFG->channelContexts[channel];

	switch (context->state)
	{
		case COMM_NO_COM_NO_PENDING_REQUEST:
			ComM_NoComNoPending(channel);
			break;
		case COMM_NO_COM_REQUEST_PENDING:
			ComM_NoComRequestPending(channel);
			break;
		case COMM_FULL_COM_NETWORK_REQUESTED:
			ComM_FullComNetworkRequested(channel);
			break;
		case COMM_FULL_COM_READY_SLEEP:
			ComM_FullComReadySleep(channel);
			break;
		case COMM_SILENT_COM:
			ComM_SilentCom(channel);
			break;
		default:
			break;
	}
}

/* ============================ [ 公共：初始化与查询 ] ============================ */

void ComM_Init(const ComM_ConfigType *configPtr)
{
	uint8_t index;

	(void)configPtr;   /* 编译期静态配置 */
	for (index = 0u; index < COMM_CFG->numOfChannels; index++)
	{
		ComM_ChannelContextType *context = &COMM_CFG->channelContexts[index];
		context->state = COMM_NO_COM_NO_PENDING_REQUEST;
		context->requestMode = COMM_NO_COMMUNICATION;
		context->nmFlag = 0u;
		context->bCommunicationAllowed = FALSE;
	}
	for (index = 0u; index < COMM_CFG->numOfUsers; index++)
	{
		COMM_CFG->userContexts[index].requestMode = COMM_NO_COMMUNICATION;
	}
}

void ComM_DeInit(void)
{
	/* 无动态资源；保留接口 */
}

Std_ReturnType ComM_GetState(NetworkHandleType channel, ComM_StateType *state)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x34, COMM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x34, COMM_E_WRONG_PARAMETERS,
	             return E_NOT_OK);
	DET_VALIDATE(NULL != state, 0x34, COMM_E_PARAM_POINTER, return E_NOT_OK);

	*state = COMM_CFG->channelContexts[channel].state;
	return E_OK;
}

Std_ReturnType ComM_RequestComMode(ComM_UserHandleType user, ComM_ModeType mode)
{
	const ComM_UserConfigType *userConfig;
	uint8_t index;

	DET_VALIDATE(NULL != COMM_CFG, 0x05, COMM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(user < COMM_CFG->numOfUsers, 0x05, COMM_E_WRONG_PARAMETERS,
	             return E_NOT_OK);
	DET_VALIDATE((COMM_NO_COMMUNICATION == mode) || (COMM_FULL_COMMUNICATION == mode),
	             0x05, COMM_E_WRONG_PARAMETERS, return E_NOT_OK);  /* SWS_ComM_00151 */

	COMM_CFG->userContexts[user].requestMode = mode;
	userConfig = &COMM_CFG->userConfigs[user];
	for (index = 0u; index < userConfig->numOfChannels; index++)
	{
		ComM_ForwardChannelRequestMode(userConfig->channels[index]);
	}
	return E_OK;
}

Std_ReturnType ComM_GetRequestedComMode(ComM_UserHandleType user, ComM_ModeType *mode)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x07, COMM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(user < COMM_CFG->numOfUsers, 0x07, COMM_E_WRONG_PARAMETERS,
	             return E_NOT_OK);
	DET_VALIDATE(NULL != mode, 0x07, COMM_E_PARAM_POINTER, return E_NOT_OK);

	*mode = COMM_CFG->userContexts[user].requestMode;
	return E_OK;
}

Std_ReturnType ComM_GetCurrentComMode(ComM_UserHandleType user, ComM_ModeType *mode)
{
	const ComM_UserConfigType *userConfig;
	uint8_t index;

	DET_VALIDATE(NULL != COMM_CFG, 0x08, COMM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(user < COMM_CFG->numOfUsers, 0x08, COMM_E_WRONG_PARAMETERS,
	             return E_NOT_OK);
	DET_VALIDATE(NULL != mode, 0x08, COMM_E_PARAM_POINTER, return E_NOT_OK);

	*mode = COMM_FULL_COMMUNICATION;
	userConfig = &COMM_CFG->userConfigs[user];
	for (index = 0u; index < userConfig->numOfChannels; index++)  /* @SWS_ComM_00176 */
	{
		ComM_ModeType channelMode = ComM_GetChannelComMode(userConfig->channels[index]);
		if (channelMode < *mode)
		{
			*mode = channelMode;
		}
	}
	return E_OK;
}

/* ============================ [ 公共：回调 ] ============================ */

void ComM_Nm_NetworkStartIndication(NetworkHandleType channel)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x15, COMM_E_UNINIT, return);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x15, COMM_E_WRONG_PARAMETERS, return);

	/* @SWS_ComM_00894：只置标志，由状态机在下一拍做被动启动 */
	COMM_CFG->channelContexts[channel].nmFlag |= COMM_NM_FLAG_NETWORK_START;
}

void ComM_Nm_NetworkMode(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config;
	uint8_t index;

	DET_VALIDATE(NULL != COMM_CFG, 0x33, COMM_E_UNINIT, return);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x33, COMM_E_WRONG_PARAMETERS, return);

	config = &COMM_CFG->channelConfigs[channel];
	COMM_CFG->channelContexts[channel].nmFlag |= COMM_NM_FLAG_NETWORK_MODE;
	for (index = 0u; index < config->numOfComIpduGroups; index++)
	{
		Com_IpduGroupStart(config->ComIpduGroupIds[index], TRUE);
	}
}

void ComM_Nm_PrepareBusSleepMode(NetworkHandleType channel)
{
	const ComM_ChannelConfigType *config;
	uint8_t index;

	DET_VALIDATE(NULL != COMM_CFG, 0x19, COMM_E_UNINIT, return);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x19, COMM_E_WRONG_PARAMETERS, return);

	config = &COMM_CFG->channelConfigs[channel];
	COMM_CFG->channelContexts[channel].nmFlag |= COMM_NM_FLAG_PREPARE_BUS_SLEEP;
	for (index = 0u; index < config->numOfComIpduGroups; index++)
	{
		Com_IpduGroupStop(config->ComIpduGroupIds[index]);
	}
}

void ComM_Nm_BusSleepMode(NetworkHandleType channel)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x1A, COMM_E_UNINIT, return);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x1A, COMM_E_WRONG_PARAMETERS, return);

	COMM_CFG->channelContexts[channel].nmFlag |= COMM_NM_FLAG_BUS_SLEEP;
}

void ComM_Nm_RestartIndication(NetworkHandleType channel)
{
	(void)channel;
}

void ComM_BusSM_ModeIndication(NetworkHandleType channel, ComM_ModeType mode)
{
	/* 模式通过 CanSM_GetCurrentComMode 查询，这里保持空实现 */
	(void)channel;
	(void)mode;
}

void ComM_EcuM_WakeUpIndication(NetworkHandleType channel)
{
	/* 总线唤醒语义等同 NM 网络启动：置标志，下一拍做被动启动 */
	ComM_Nm_NetworkStartIndication(channel);
}

void ComM_CommunicationAllowed(NetworkHandleType channel, boolean allowed)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x35, COMM_E_UNINIT, return);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x35, COMM_E_WRONG_PARAMETERS, return);

	COMM_CFG->channelContexts[channel].bCommunicationAllowed = allowed;
}

void ComM_DCM_ActiveDiagnostic(NetworkHandleType channel)
{
	(void)channel;
}

void ComM_DCM_InactiveDiagnostic(NetworkHandleType channel)
{
	(void)channel;
}

/* ============================ [ 公共：抑制/限制（未使用，保留语义） ] ============================ */

Std_ReturnType ComM_GetInhibitionStatus(NetworkHandleType channel,
                                        ComM_InhibitionStatusType *status)
{
	DET_VALIDATE(NULL != COMM_CFG, 0x36, COMM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(channel < COMM_CFG->numOfChannels, 0x36, COMM_E_WRONG_PARAMETERS,
	             return E_NOT_OK);
	DET_VALIDATE(NULL != status, 0x36, COMM_E_PARAM_POINTER, return E_NOT_OK);

	*status = 0u;
	return E_OK;
}

Std_ReturnType ComM_PreventWakeUp(NetworkHandleType channel, boolean status)
{
	(void)channel;
	(void)status;
	return E_OK;
}

Std_ReturnType ComM_LimitChannelToNoComMode(NetworkHandleType channel, boolean status)
{
	(void)channel;
	(void)status;
	return E_OK;
}

Std_ReturnType ComM_LimitECUToNoComMode(boolean status)
{
	(void)status;
	return E_OK;
}

Std_ReturnType ComM_ReadInhibitCounter(uint16 *counter)
{
	DET_VALIDATE(NULL != counter, 0x37, COMM_E_PARAM_POINTER, return E_NOT_OK);
	*counter = 0u;
	return E_OK;
}

Std_ReturnType ComM_ResetInhibitCounter(void)
{
	return E_OK;
}

Std_ReturnType ComM_SetECUGroupClassification(ComM_InhibitionStatusType status)
{
	(void)status;
	return E_OK;
}

/* ============================ [ 公共：周期与版本 ] ============================ */

void ComM_MainFunction(void)
{
	uint8_t channel;

	DET_VALIDATE(NULL != COMM_CFG, 0x60, COMM_E_UNINIT, return);
	for (channel = 0u; channel < COMM_CFG->numOfChannels; channel++)
	{
		ComM_MainFunction_Channel(channel);
	}
}

void ComM_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x10, COMM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_COMM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
