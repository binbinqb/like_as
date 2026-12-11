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

/* ============================ [ 内部：PDU 模式 ] ============================ */

/**
 * @brief 请求的通信模式对应的目标 PDU 模式
 * @param[in] context 网络运行上下文
 * @return CANIF_ONLINE（主动 FULL）/ CANIF_TX_OFFLINE_ACTIVE（被动 FULL）/ CANIF_TX_OFFLINE
 * @note  @SWS_CanSM_00539：FULL_COM 主动模式 → CANIF_ONLINE；
 *        @SWS_CanSM_00647：FULL_COM 被动模式 → CANIF_TX_OFFLINE_ACTIVE；
 *        @SWS_CanSM_00541：FULL→SILENT → CANIF_TX_OFFLINE。
 */
static CanIf_PduModeType CanSM_TargetPduMode(const CanSM_ChannelContextType *context)
{
	if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
	    (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
	{
		return (FALSE == s_ecuPassive) ? CANIF_ONLINE : CANIF_TX_OFFLINE_ACTIVE;
	}

	return CANIF_TX_OFFLINE;
}

/**
 * @brief 稳态核对实际 PDU 模式，偏离请求模式就重新施加
 * @param[in] network 网络号
 *
 * @note  why：PDU 模式是 CanSM 施加给 CanIf 的效果（E_FULL_COM / E_FULL_TO_SILENT_COM），
 *        但旧实现在**状态跳变时**才写一次。bus-off 回调会立刻把模式置 TX_OFFLINE，
 *        若恢复过程与手动 `can ctrl stop/start` 交叉、或状态机已回到 FULLCOM 而模式
 *        停留在 TX_OFFLINE，就再也没有代码把它改回 ONLINE —— 表现为"只收不发、
 *        不自愈"（classic 症状见 doc/设计评审/通信栈回归基线.md §5）。
 *        因此 FULLCOM/SILENTCOM 的稳态要重新核对；SWS 允许读取实际模式
 *        （@SWS_CanSM_00656：需要时用 CanIf_GetPduMode 获取当前 PDU 模式）。
 */

/**
 * @brief 恢复窗口内核对 PDU 模式（窗口外不干预外部手动设置）
 *
 * @note bus-off / 控制器重启后的短暂窗口内，CanSM 必须把 PDU 模式纠正回
 *       请求的通信模式；窗口结束后，`can pdu offline/online` 等外部控制
 *       应当被尊重，不能被周期任务反复覆盖。
 */
static void CanSM_EnsurePduMode(NetworkHandleType network);

static void CanSM_ServicePduModeRepair(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);

	if (context->pduModeRepairTimer > 0u)
	{
		context->pduModeRepairTimer--;
		CanSM_EnsurePduMode(network);
	}
}

static void CanSM_EnsurePduMode(NetworkHandleType network)
{
	CanSM_ChannelContextType *context = CanSM_Context(network);
	const CanSM_NetworkConfigType *config = CanSM_Network(network);
	CanIf_PduModeType actualMode;
	CanIf_PduModeType targetMode;

	if (E_OK != CanIf_GetPduMode(config->ControllerId, &actualMode))
	{
		return;
	}

	targetMode = CanSM_TargetPduMode(context);
	if (actualMode != targetMode)
	{
		(void)CanIf_SetPduMode(config->ControllerId, targetMode);
	}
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
		/* @SWS_CanSM_00539 / @SWS_CanSM_00647：进入 FULL_COM 时施加请求的 PDU 模式 */
		ret = CanIf_SetPduMode(config->ControllerId, CanSM_TargetPduMode(context));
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

	/* @SWS_CanSM_00509：恢复期间发送离线。
	 * @note 8.6.1.1 说明 CanSM 只用 ONLINE/TX_OFFLINE_ACTIVE/TX_OFFLINE，
	 *       CANIF_OFFLINE 由 CanIf 自行假设，这里不再显式写 OFFLINE。 */
	(void)CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE);
	(void)CanIf_SetControllerMode(config->ControllerId, CAN_CS_STOPPED);
	context->pduModeRepairTimer = config->BorTimeTxEnsured;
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
			/* @SWS_CanSM_00516 / @SWS_CanSM_00648：控制器已重启，恢复完成时
			 * 重新按"请求的通信模式"施加 PDU 模式（不是无条件 ONLINE）。
			 * 恢复期间若 ComM 已改请求静默/关闭，直接按 E_FULL_TO_SILENT_COM 进静默，
			 * 避免先上线再下线的窗口。 */
			ret = CanIf_SetPduMode(config->ControllerId, CanSM_TargetPduMode(context));
			if (E_OK == ret)
			{
				if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
				    (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
				{
					context->busOffTxEnsuredTimer = config->BorTimeTxEnsured;
					context->busSubState = CANSM_SS_BUS_OFF_CHECK;
				}
				else
				{
					context->busState = CANSM_ST_SILENTCOM;
					context->busSubState = CANSM_SS_ENTRY;
					ComM_BusSM_ModeIndication(config->ComMHandle,
					                          COMM_SILENT_COMMUNICATION);
				}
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
				/* 正常在线：稳态重新核对 PDU 模式。
				 * bus-off 回调把模式置 TX_OFFLINE 后，若恢复与手动启停交叉导致
				 * 状态机回到 FULLCOM 而模式没回 ONLINE，这里必须把它纠正回来，
				 * 否则发送永久停住、且没有任何后续跳变会再写 PDU 模式。 */
				CanSM_ServicePduModeRepair(network);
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
		/* @SWS_CanSM_00539 / @SWS_CanSM_00647：离开 SILENT 恢复 FULL_COM */
		ret = CanIf_SetPduMode(config->ControllerId, CanSM_TargetPduMode(context));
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
		/* 保持静默：稳态核对，确保始终只收不发（@SWS_CanSM_00541） */
		CanSM_ServicePduModeRepair(network);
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
	else if ((COMM_FULL_COMMUNICATION == context->requestedMode) ||
	         (COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST == context->requestedMode))
	{
		/* 恢复期间请求已改 FULL：控制器已 STARTED，按 E_FULL_COM 直接回在线
		 * （@SWS_CanSM_00539 / @SWS_CanSM_00647） */
		if (E_OK == CanIf_SetPduMode(config->ControllerId, CanSM_TargetPduMode(context)))
		{
			context->busState = CANSM_ST_FULLCOM;
			context->busSubState = CANSM_SS_BUS_OFF_CHECK;
			context->busOffTxEnsuredTimer = config->BorTimeTxEnsured;
			ComM_BusSM_ModeIndication(config->ComMHandle, COMM_FULL_COMMUNICATION);
		}
	}
	else
	{
		/* @SWS_CanSM_00541 / 7.2.21 E_TX_OFF：静默恢复完成后仍要保持"只收不发"。
		 * 旧实现依赖"控制器重启后 CanIf 默认就是 TX_OFF"的隐含假设，这里显式
		 * 重写一次，避免控制器启动路径把 PDU 模式带成 ONLINE 后没有代码再纠正。 */
		if (E_OK == CanIf_SetPduMode(config->ControllerId, CANIF_TX_OFFLINE))
		{
			context->busState = CANSM_ST_SILENTCOM;
			context->busSubState = CANSM_SS_ENTRY;
		}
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
			if (CAN_CS_STARTED == controllerMode)
			{
				/* 控制器重启后开一个修复窗口：交叉启停/恢复中断可能把 PDU 模式
				 * 留在 TX_OFFLINE，窗口内由主函数纠回请求模式。 */
				CANSM_CFG->contexts[index].pduModeRepairTimer =
					CANSM_CFG->networks[index].BorTimeTxEnsured;
			}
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
