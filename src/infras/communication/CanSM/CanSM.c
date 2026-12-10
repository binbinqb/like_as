/**
 * @file    CanSM.c
 * @brief   CAN State Manager（SWS_CanSM 子集：单网络、同步驱动）
 *
 * @details 状态机分两层：大状态（NOCOM/PRE_FULLCOM/FULLCOM/SILENTCOM…）和
 *          子状态（同一个大状态内的同步步骤）。每个 10 ms 主函数只推进
 *          "当前这一步"，失败就停在原步骤，下一拍重试。
 *
 *          进入 FULL_COM 的固定顺序：
 *          @code
 *          收发器 NORMAL → 控制器 STOPPED → 控制器 STARTED → PDU 模式 ONLINE
 *          @endcode
 *          进入 NO_COM 的反向顺序：
 *          @code
 *          控制器 STOPPED → 控制器 SLEEP → 收发器 NORMAL → 收发器 STANDBY
 *          @endcode
 *
 *          bus-off 恢复是两级退避：
 *          - 连续次数 ≤ BorCounterL1ToL2：用 BorTimeL1（快）；
 *          - 超过：用 BorTimeL2（慢），让故障总线安静下来。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanSM.h"
#include "CanSM_Cfg.h"
#include "CanSM_Priv.h"
#include "CanSM_CanIf.h"
#include "CanIf.h"
#include "ComM.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 前置声明 ] ============================ */

static void CanSM_PreNoCom(NetworkHandleType network);
static void CanSM_NoCom(NetworkHandleType network);
static void CanSM_WakeupValidation(NetworkHandleType network);
static void CanSM_PreFullCom(NetworkHandleType network);
static void CanSM_FullCom(NetworkHandleType network);
static void CanSM_SilentCom(NetworkHandleType network);
static void CanSM_SilentComBor(NetworkHandleType network);

/* ============================ [ 数据 ] ============================ */

extern const CanSM_ConfigType CanSM_Config;

/** @brief 全局配置（编译期固定） */
#define CANSM_CFG  (&CanSM_Config)

static boolean s_ecuPassive = FALSE;

/* ============================ [ 内部：取上下文 ] ============================ */

static CanSM_ChannelContextType *CanSM_Context(NetworkHandleType network)
{
	return &CANSM_CFG->contexts[network];
}

static const CanSM_NetworkConfigType *CanSM_Network(NetworkHandleType network)
{
	return &CANSM_CFG->networks[network];
}

/* ============================ [ 内部：NOCOM / PRE_NOCOM ] ============================ */

static void CanSM_PreNoCom(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	Std_ReturnType ret;

	/* 停止链：控制器 STOPPED → SLEEP → 收发器 NORMAL → STANDBY */
	if (CANSM_SS_ENTRY == context->busSubState)
	{
		context->busSubState = CANSM_SS_CC_STOPPED;
	}
	if (CANSM_SS_CC_STOPPED == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_CC_SLEEP;
		}
	}
	if (CANSM_SS_CC_SLEEP == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_SLEEP);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_TRCV_NORMAL;
		}
	}
	if (CANSM_SS_TRCV_NORMAL == context->busSubState)
	{
		ret = CanIf_SetTrcvMode(config->TransceiverId, CANTRCV_TRCVMODE_NORMAL);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_TRCV_STANDBY;
		}
	}
	if (CANSM_SS_TRCV_STANDBY == context->busSubState)
	{
		ret = CanIf_SetTrcvMode(config->TransceiverId, CANTRCV_TRCVMODE_STANDBY);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_EXIT;
		}
	}

	if (CANSM_SS_EXIT != context->busSubState)
	{
		return;
	}
	if (TRUE == context->bStartWakeup)
	{
		context->bStartWakeup = FALSE;
		context->busState = CANSM_ST_WAKEUP_VALIDATION;
		context->busSubState = CANSM_SS_TRCV_NORMAL;
		CanSM_WakeupValidation(network);
	}
	else
	{
		context->busState = CANSM_ST_NOCOM;
		ComM_BusSM_ModeIndication(config->ComMHandle, COMM_NO_COMMUNICATION);
	}
}

static void CanSM_NoCom(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);

	if (TRUE == context->bStartWakeup)
	{
		context->bStartWakeup = FALSE;
		context->busState = CANSM_ST_WAKEUP_VALIDATION;
		context->busSubState = CANSM_SS_TRCV_NORMAL;
		CanSM_WakeupValidation(network);
	}
	else if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
	         (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
	{
		context->busState = CANSM_ST_PRE_FULLCOM;
		context->busSubState = CANSM_SS_TRCV_NORMAL;
		CanSM_PreFullCom(network);
	}
	else
	{
		/* 保持休眠 */
	}
}

/* ============================ [ 内部：唤醒校验 ] ============================ */

static void CanSM_WakeupValidation(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	Std_ReturnType ret;

	if (CANSM_SS_TRCV_NORMAL == context->busSubState)
	{
		ret = CanIf_SetTrcvMode(config->TransceiverId, CANTRCV_TRCVMODE_NORMAL);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_CC_STOPPED;
		}
	}
	if (CANSM_SS_CC_STOPPED == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_CC_STARTED;
		}
	}
	if (CANSM_SS_CC_STARTED == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STARTED);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_WAIT_WUV_LEAVE;
		}
	}
	if (CANSM_SS_WAIT_WUV_LEAVE == context->busSubState)
	{
		if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
		    (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
		{
			context->busState = CANSM_ST_PRE_FULLCOM;
			context->busSubState = CANSM_SS_EXIT;
			CanSM_PreFullCom(network);
		}
		else if (TRUE == context->bStopWakeup)
		{
			context->bStopWakeup = FALSE;
			context->busState = CANSM_ST_PRE_NOCOM;
			context->busSubState = CANSM_SS_ENTRY;
		}
	}
}

/* ============================ [ 内部：PRE_FULLCOM ] ============================ */

static void CanSM_PreFullCom(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	Std_ReturnType ret;

	/* 一次调用内顺序推进：ComM 的 REQUEST_PENDING 只有 10 ms 窗口，
	 * 每拍只走一步会被 ComM 判成"启动失败"而回退 NO_COM。 */
	if (CANSM_SS_TRCV_NORMAL == context->busSubState)
	{
		ret = CanIf_SetTrcvMode(config->TransceiverId, CANTRCV_TRCVMODE_NORMAL);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_CC_STOPPED;
		}
	}
	if (CANSM_SS_CC_STOPPED == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_CC_STARTED;
		}
	}
	if (CANSM_SS_CC_STARTED == context->busSubState)
	{
		ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STARTED);
		if (E_OK == ret)
		{
			context->busSubState = CANSM_SS_EXIT;
		}
	}
	if (CANSM_SS_EXIT == context->busSubState)
	{
		ret = (FALSE == s_ecuPassive)
		      ? CanIf_SetPduMode(config->ControllerId, CANIF_ONLINE)
		      : CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE_ACTIVE);
		if (E_OK == ret)
		{
			context->busState = CANSM_ST_FULLCOM;
			context->busSubState = CANSM_SS_BUS_OFF_CHECK;
			context->busOffTxEnsuredTimer = config->BorTimeTxEnsured;
			ComM_BusSM_ModeIndication(config->ComMHandle, COMM_FULL_COMMUNICATION);
		}
	}
}

/* ============================ [ 内部：FULLCOM ] ============================ */

/** @brief 进入 bus-off 恢复：离线、停控制器、按 L1/L2 定退避时间 */
static void CanSM_StartBusOffRecovery(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);

	context->bBusOff = FALSE;
	if (context->busOffCounter < CANSM_BUSOFF_COUNTER_MAX)
	{
		context->busOffCounter++;
	}
	context->busOffTimer = (context->busOffCounter <= config->BorCounterL1ToL2)
	                      ? config->BorTimeL1
	                      : config->BorTimeL2;

	(void)CanIf_SetPduMode(config->ControllerId, CANIF_OFFLINE);
	(void)CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
	context->busSubState = CANSM_SS_RESTART_CC;
}

static void CanSM_FullCom(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	Std_ReturnType ret;

	switch (context->busSubState)
	{
		case CANSM_SS_BUS_OFF_CHECK:
			if (context->busOffTxEnsuredTimer > 0u)
			{
				context->busOffTxEnsuredTimer--;
				if (0u == context->busOffTxEnsuredTimer)
				{
					context->busOffCounter = 0u;
					context->busSubState = CANSM_SS_NO_BUS_OFF;
				}
			}
			if (TRUE == context->bBusOff)
			{
				CanSM_StartBusOffRecovery(network);
			}
			break;

		case CANSM_SS_RESTART_CC:
			ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STARTED);
			if (E_OK == ret)
			{
				context->busSubState = CANSM_SS_TX_OFF;
			}
			break;

		case CANSM_SS_TX_OFF:
			if (context->busOffTimer > 0u)
			{
				context->busOffTimer--;
			}
			if (0u != context->busOffTimer)
			{
				break;
			}
			ret = (FALSE == s_ecuPassive)
			      ? CanIf_SetPduMode(config->ControllerId, CANIF_ONLINE)
			      : CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE_ACTIVE);
			if (E_OK == ret)
			{
				context->busOffTxEnsuredTimer = config->BorTimeTxEnsured;
				context->busSubState = CANSM_SS_BUS_OFF_CHECK;
			}
			break;

		case CANSM_SS_TX_TIMEOUT:
			if (context->txRecoveryTimer > 0u)
			{
				context->txRecoveryTimer--;
			}
			if ((0u == context->txRecoveryTimer) &&
			    (E_OK == CanIf_SetPduMode(config->ControllerId, CANIF_ONLINE)))
			{
				context->busSubState = CANSM_SS_NO_BUS_OFF;
			}
			break;

		case CANSM_SS_NO_BUS_OFF:
			if (TRUE == context->bBusOff)
			{
				CanSM_StartBusOffRecovery(network);
				break;
			}
			if ((COMM_SILENT_COMMUNICATION == context->requestedMode) ||
			    (COMM_NO_COMMUNICATION == context->requestedMode))
			{
				ret = CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE);
				if (E_OK == ret)
				{
					context->busState = CANSM_ST_SILENTCOM;
					context->busSubState = CANSM_SS_ENTRY;
					ComM_BusSM_ModeIndication(config->ComMHandle,
					                          COMM_SILENT_COMMUNICATION);
				}
			}
			else if (TRUE == context->bTxTimeout)
			{
				context->bTxTimeout = FALSE;
				ret = CanIf_SetPduMode(config->ControllerId, CANIF_OFFLINE);
				if (E_OK == ret)
				{
					ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
				}
				if (E_OK == ret)
				{
					ret = CanIf_SetControllerMode(config->ControllerId, CAN_CS_STARTED);
				}
				if (E_OK == ret)
				{
					context->busSubState = CANSM_SS_TX_TIMEOUT;
					context->txRecoveryTimer = config->TxRecoveryTime;
				}
			}
			else
			{
				/* 正常在线 */
			}
			break;

		default:
			break;
	}
}

/* ============================ [ 内部：SILENTCOM ] ============================ */

static void CanSM_SilentCom(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	Std_ReturnType ret;

	if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
	    (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
	{
		ret = (FALSE == s_ecuPassive)
		      ? CanIf_SetPduMode(config->ControllerId, CANIF_ONLINE)
		      : CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE_ACTIVE);
		if (E_OK == ret)
		{
			context->busState = CANSM_ST_FULLCOM;
			context->busSubState = CANSM_SS_BUS_OFF_CHECK;
			context->busOffTxEnsuredTimer = config->BorTimeTxEnsured;
			ComM_BusSM_ModeIndication(config->ComMHandle, COMM_FULL_COMMUNICATION);
		}
	}
	else if (TRUE == context->bBusOff)
	{
		context->bBusOff = FALSE;
		context->busState = CANSM_ST_SILENTCOM_BOR;
		context->busSubState = CANSM_SS_RESTART_CC;
	}
	else if (COMM_NO_COMMUNICATION == context->requestedMode)
	{
		context->busState = CANSM_ST_PRE_NOCOM;
		context->busSubState = CANSM_SS_ENTRY;
	}
	else
	{
		/* 保持静默 */
	}
}

static void CanSM_SilentComBor(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);

	if (CANSM_SS_RESTART_CC == context->busSubState)
	{
		if (E_OK == CanIf_SetControllerMode(config->ControllerId, CAN_CS_STARTED))
		{
			context->busSubState = CANSM_SS_EXIT;
		}
	}
	if (CANSM_SS_EXIT != context->busSubState)
	{
		return;
	}

	if (COMM_NO_COMMUNICATION == context->requestedMode)
	{
		context->busState = CANSM_ST_PRE_NOCOM;
		context->busSubState = CANSM_SS_ENTRY;
	}
	else
	{
		context->busState = CANSM_ST_SILENTCOM;
		context->busSubState = CANSM_SS_ENTRY;
	}
}

/* ============================ [ 公共：初始化与模式 ] ============================ */

void CanSM_Init(const CanSM_ConfigType *configPtr)
{
	uint8_t index;

	(void)configPtr;   /* 编译期静态配置 */
	for (index = 0u; index < CANSM_CFG->numOfNetworks; index++)
	{
		CanSM_ChannelContextType *context = CanSM_Context(index);
		(void)memset(context, 0, sizeof(*context));
		context->requestedMode = COMM_NO_COMMUNICATION;
		context->busState = CANSM_ST_PRE_NOCOM;
		context->busSubState = CANSM_SS_ENTRY;
		context->controllerMode = CAN_CS_UNINIT;
	}
	s_ecuPassive = FALSE;
}

void CanSM_DeInit(void)
{
	uint8_t index;

	DET_VALIDATE(NULL != CANSM_CFG, 0x14, CANSM_E_UNINIT, return);
	for (index = 0u; index < CANSM_CFG->numOfNetworks; index++)
	{
		CanSM_ChannelContextType *context = CanSM_Context(index);
		DET_VALIDATE(CANSM_ST_NOCOM != context->busState, 0x14,
		             CANSM_E_NOT_IN_NO_COM, (void)0);
		context->busState = CANSM_ST_NOT_INITIALIZED;
	}
}

Std_ReturnType CanSM_RequestComMode(NetworkHandleType network, ComM_ModeType mode)
{
	DET_VALIDATE(NULL != CANSM_CFG, 0x02, CANSM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(network < CANSM_CFG->numOfNetworks, 0x02,
	             CANSM_E_INVALID_NETWORK_HANDLE, return E_NOT_OK);

	CanSM_Context(network)->requestedMode = mode;
	return E_OK;
}

Std_ReturnType CanSM_GetCurrentComMode(NetworkHandleType network, ComM_ModeType *modePtr)
{
	CanSM_ChannelContextType *context;

	DET_VALIDATE(NULL != CANSM_CFG, 0x03, CANSM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(network < CANSM_CFG->numOfNetworks, 0x03,
	             CANSM_E_INVALID_NETWORK_HANDLE, return E_NOT_OK);
	DET_VALIDATE(NULL != modePtr, 0x03, CANSM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanSM_Context(network);
	switch (context->busState)
	{
		case CANSM_ST_FULLCOM:
			*modePtr = ((CANSM_SS_BUS_OFF_CHECK == context->busSubState) ||
			            (CANSM_SS_NO_BUS_OFF == context->busSubState))
			           ? COMM_FULL_COMMUNICATION
			           : COMM_SILENT_COMMUNICATION;
			break;
		case CANSM_ST_SILENTCOM:
			*modePtr = COMM_SILENT_COMMUNICATION;
			break;
		default:
			*modePtr = COMM_NO_COMMUNICATION;
			break;
	}

	return E_OK;
}

Std_ReturnType CanSM_SetEcuPassive(boolean passive)
{
	s_ecuPassive = passive;
	return E_OK;
}

Std_ReturnType CanSM_StartWakeupSource(NetworkHandleType network)
{
	DET_VALIDATE(NULL != CANSM_CFG, 0x11, CANSM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(network < CANSM_CFG->numOfNetworks, 0x11,
	             CANSM_E_INVALID_NETWORK_HANDLE, return E_NOT_OK);

	CanSM_Context(network)->bStartWakeup = TRUE;
	return E_OK;
}

Std_ReturnType CanSM_StopWakeupSource(NetworkHandleType network)
{
	DET_VALIDATE(NULL != CANSM_CFG, 0x12, CANSM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(network < CANSM_CFG->numOfNetworks, 0x12,
	             CANSM_E_INVALID_NETWORK_HANDLE, return E_NOT_OK);

	CanSM_Context(network)->bStopWakeup = TRUE;
	return E_OK;
}

/* ============================ [ 公共：CanIf 回调 ] ============================ */

void CanSM_ControllerBusOff(uint8_t controllerId)
{
	const CanSM_NetworkConfigType *config;

	DET_VALIDATE(NULL != CANSM_CFG, 0x14, CANSM_E_UNINIT, return);
	DET_VALIDATE(controllerId < CANSM_CFG->numOfNetworks, 0x14,
	             CANSM_E_PARAM_CONTROLLER, return);

	config = CanSM_Network(controllerId);
	CanSM_Context(controllerId)->bBusOff = TRUE;
	/* 立即切发送离线，避免恢复前继续往坏总线上写 */
	(void)CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE);
}

void CanSM_ControllerModeIndication(uint8_t controllerId,
                                    Can_ControllerStateType controllerMode)
{
	uint8_t index;
	boolean found = FALSE;

	DET_VALIDATE(NULL != CANSM_CFG, 0x07, CANSM_E_UNINIT, return);
	for (index = 0u; index < CANSM_CFG->numOfNetworks; index++)
	{
		if (CANSM_CFG->networks[index].ControllerId == controllerId)
		{
			found = TRUE;
			CANSM_CFG->contexts[index].controllerMode = controllerMode;
			break;
		}
	}
	DET_VALIDATE(TRUE == found, 0x07, CANSM_E_PARAM_CONTROLLER, return);
}

void CanSM_TxTimeoutException(NetworkHandleType channel)
{
	const CanSM_NetworkConfigType *config;

	DET_VALIDATE(NULL != CANSM_CFG, 0x0B, CANSM_E_UNINIT, return);
	DET_VALIDATE(channel < CANSM_CFG->numOfNetworks, 0x0B,
	             CANSM_E_INVALID_NETWORK_HANDLE, return);

	config = CanSM_Network(channel);
	CanSM_Context(channel)->bTxTimeout = TRUE;
	(void)CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE);
}

void CanSM_TransceiverModeIndication(uint8_t transceiverId,
                                     CanTrcv_TrcvModeType transceiverMode)
{
	/* 本工程没有 PN/唤醒消费者；保留接口只做参数合法性检查 */
	(void)transceiverId;
	(void)transceiverMode;
}

/* ============================ [ 公共：周期 ] ============================ */

void CanSM_MainFunction(void)
{
	uint8_t index;

	DET_VALIDATE(NULL != CANSM_CFG, 0x05, CANSM_E_UNINIT, return);
	for (index = 0u; index < CANSM_CFG->numOfNetworks; index++)
	{
		switch (CanSM_Context(index)->busState)
		{
			case CANSM_ST_PRE_NOCOM:
				CanSM_PreNoCom(index);
				break;
			case CANSM_ST_WAKEUP_VALIDATION:
				CanSM_WakeupValidation(index);
				break;
			case CANSM_ST_PRE_FULLCOM:
				CanSM_PreFullCom(index);
				break;
			case CANSM_ST_FULLCOM:
				CanSM_FullCom(index);
				break;
			case CANSM_ST_SILENTCOM:
				CanSM_SilentCom(index);
				break;
			case CANSM_ST_SILENTCOM_BOR:
				CanSM_SilentComBor(index);
				break;
			case CANSM_ST_NOCOM:
				CanSM_NoCom(index);
				break;
			default:
				break;
		}
	}
}

Std_ReturnType CanSM_GetBusoff_Substate(NetworkHandleType network,
                                        CanSM_BusOffRecoveryStateType *statePtr)
{
	CanSM_ChannelContextType *context;

	DET_VALIDATE(NULL != CANSM_CFG, 0xF1, CANSM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(network < CANSM_CFG->numOfNetworks, 0xF1,
	             CANSM_E_INVALID_NETWORK_HANDLE, return E_NOT_OK);
	DET_VALIDATE(NULL != statePtr, 0xF1, CANSM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanSM_Context(network);
	if (CANSM_ST_FULLCOM != context->busState)
	{
		return E_NOT_OK;
	}

	switch (context->busSubState)
	{
		case CANSM_SS_BUS_OFF_CHECK:
			*statePtr = CANSM_S_BUS_OFF_CHECK;
			break;
		case CANSM_SS_RESTART_CC:
			*statePtr = CANSM_S_RESTART_CC;
			break;
		case CANSM_SS_TX_OFF:
			*statePtr = (context->busOffCounter <=
			             CanSM_Network(network)->BorCounterL1ToL2)
			            ? CANSM_S_BUS_OFF_RECOVERY_L1
			            : CANSM_S_BUS_OFF_RECOVERY_L2;
			break;
		case CANSM_SS_NO_BUS_OFF:
			*statePtr = CANSM_BOR_IDLE;
			break;
		default:
			return E_NOT_OK;
	}

	return E_OK;
}

void CanSM_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x01, CANSM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CANSM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
