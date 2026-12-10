/**
 * @file    CanNm.c
 * @brief   CAN Network Management（AUTOSAR CAN NM，单通道实现）
 *
 * @details 状态机（SWS_CanNm 图 3）：
 *          @code
 *          BUS_SLEEP ⇄ PREPARE_BUS_SLEEP ⇄ READY_SLEEP ⇄ NORMAL_OPERATION
 *                └──────────────→ REPEAT_MESSAGE ←──────────────┘
 *          @endcode
 *
 *          本工程启用：CBV/NID、主动唤醒位、重复报文请求位（REQUEST_BIT_AUTO_SET）、
 *          立即发送次数、MsgReducedTime 延迟发送、节点检测。
 *          未启用：PN、CarWakeUp、协调者同步、Com 用户数据、远程睡眠指示
 *          （CanNm_Cfg.h 已明确关闭，代码不编译对应分支）。
 *
 *          @section CANNM_IMPL 实现要点
 *          1. **报文发送**：`CanNm_TxConfirmation` 由 CanIf → PduR 回来，
 *             成功后才推进 TxCounter 并重装 NMTimeout。
 *          2. **被动启动**：`CanNm_PassiveStartUp` 只置标志；状态机在
 *             BUS_SLEEP/PREPARE_BUS_SLEEP 看到标志后进 RepeatMessage，
 *             且**不置**主动唤醒位（CBV=0）。
 *          3. **本地请求**：NetworkRequest 置 REQUEST；RepeatMessage 到期后
 *             若 REQUEST 仍在 → NORMAL_OPERATION，否则 → READY_SLEEP。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanNm.h"
#include "CanNm_Cfg.h"
#include "CanNm_Priv.h"
#include "Nm.h"
#include "CanIf.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 数据 ] ============================ */

extern const CanNm_ConfigType CanNm_Config;

static const CanNm_ConfigType *s_config = NULL;

/* ============================ [ 内部：上下文与定时器 ] ============================ */

static CanNm_ChannelContextType *CanNm_Context(uint8_t channel)
{
	return &s_config->ChannelContexts[channel];
}

static const CanNm_ChannelConfigType *CanNm_Cfg(uint8_t channel)
{
	return &s_config->ChannelConfigs[channel];
}

/** @brief 定时器装载：周期数 + 1（0 周期 = 下一拍立即到期） */
static void CanNm_TimerSet(CanNm_ChannelContextType *context, CanNm_TimerIdType id,
                           uint16_t cycles)
{
	context->timer[id] = (uint16_t)(cycles + 1u);
}

static void CanNm_TimerStop(CanNm_ChannelContextType *context, CanNm_TimerIdType id)
{
	context->timer[id] = 0u;
}

static boolean CanNm_TimerActive(CanNm_ChannelContextType *context, CanNm_TimerIdType id)
{
	return (0u != context->timer[id]) ? TRUE : FALSE;
}

/** @brief 定时器走一拍；返回 TRUE 表示本拍到达到期 */
static boolean CanNm_TimerExpired(CanNm_ChannelContextType *context, CanNm_TimerIdType id)
{
	if (0u == context->timer[id])
	{
		return FALSE;
	}
	if (context->timer[id] > 1u)
	{
		context->timer[id]--;
	}
	return (1u == context->timer[id]) ? TRUE : FALSE;
}

/* ============================ [ 内部：报文 ] ============================ */

/** @brief 组帧并发送一条 NM 报文 */
static void CanNm_SendMessage(CanNm_ChannelContextType *context,
                              const CanNm_ChannelConfigType *config, uint16_t reload)
{
	PduInfoType pdu;

	if (0u != (context->flags & CANNM_FLAG_DISABLE_COMM))
	{
		return;
	}

	pdu.SduDataPtr = context->data;
	pdu.SduLength = CANNM_PDU_LENGTH;
	pdu.MetaDataPtr = NULL;

	if (E_OK == CanIf_Transmit(config->TxPdu, &pdu))
	{
		/* @SWS_CanNm_00064：发送受理后开始 TX 超时监控 */
		CanNm_TimerSet(context, CANNM_TIMER_TX_TIMEOUT, config->MsgTimeoutTime);
		if (reload > 0u)
		{
			CanNm_TimerSet(context, CANNM_TIMER_TX, reload);
		}
	}
	else
	{
		/* @SWS_CanNm_00335：驱动忙，下一拍重试 */
		CanNm_TimerSet(context, CANNM_TIMER_TX, 0u);
	}
}

/** @brief 把用户数据写进 NM 报文中除 NID/CBV 之外的字节 */
static void CanNm_ApplyUserData(CanNm_ChannelContextType *context,
                                const CanNm_ChannelConfigType *config,
                                const uint8_t *userData)
{
	uint8_t reserved = 0u;
	uint8_t index;
	uint8_t word = 0u;

	if (CANNM_PDU_OFF != config->PduNidPosition)
	{
		reserved |= (uint8_t)(1u << config->PduNidPosition);
	}
	if (CANNM_PDU_OFF != config->PduCbvPosition)
	{
		reserved |= (uint8_t)(1u << config->PduCbvPosition);
	}

	for (index = 0u; index < CANNM_PDU_LENGTH; index++)
	{
		if (0u == (reserved & (uint8_t)(1u << index)))
		{
			context->data[index] = userData[word];
			word++;
		}
	}
}

/* ============================ [ 内部：状态迁移 ] ============================ */

/** @brief 从 BUS_SLEEP/PREPARE_BUS_SLEEP 进入 RepeatMessage（主动或被动启动） */
static void CanNm_EnterNetworkMode(CanNm_ChannelContextType *context,
                                   const CanNm_ChannelConfigType *config)
{
	context->state = NM_STATE_REPEAT_MESSAGE;
	context->TxCounter = 0u;

	if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		if ((TRUE == config->ActiveWakeupBitEnabled) &&
		    (CANNM_PDU_OFF != config->PduCbvPosition))
		{
			/* @SWS_CanNm_00401：主动唤醒位置位 */
			context->data[config->PduCbvPosition] |= CANNM_CBV_ACTIVE_WAKEUP;
		}
#ifdef CANNM_REQUEST_BIT_AUTO_SET
		if (CANNM_PDU_OFF != config->PduCbvPosition)
		{
			context->data[config->PduCbvPosition] |= CANNM_CBV_REPEAT_MESSAGE_REQUEST;
		}
#endif
	}

	if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		if (config->ImmediateNmTransmissions > 0u)
		{
			/* @SWS_CanNm_00334：立即连发 */
			CanNm_SendMessage(context, config, config->ImmediateNmCycleTime);
		}
		else
		{
			CanNm_TimerSet(context, CANNM_TIMER_TX, config->MsgCycleOffset);
		}
	}
	else
	{
		CanNm_TimerSet(context, CANNM_TIMER_TX, config->MsgCycleOffset);
	}

	CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
	CanNm_TimerSet(context, CANNM_TIMER_REPEAT_MESSAGE, config->RepeatMessageTime);

	context->flags &= (uint16_t)~(CANNM_FLAG_NM_PDU_RECEIVED |
	                              CANNM_FLAG_PASSIVE_START |
	                              CANNM_FLAG_RX_INDICATION |
	                              CANNM_FLAG_RX_REPEAT_BIT);
}

/** @brief 从 READY_SLEEP/NORMAL_OPERATION 重新进入 RepeatMessage */
static void CanNm_EnterRepeatMessageMode(CanNm_ChannelContextType *context,
                                         const CanNm_ChannelConfigType *config)
{
	context->state = NM_STATE_REPEAT_MESSAGE;
	context->TxCounter = 0u;

	if (0u != (context->flags & CANNM_FLAG_REPEAT_REQUEST))
	{
		if ((TRUE == config->NodeDetectionEnabled) &&
		    (CANNM_PDU_OFF != config->PduCbvPosition))
		{
			context->data[config->PduCbvPosition] |= CANNM_CBV_REPEAT_MESSAGE_REQUEST;
		}
	}
	else if (0u != (context->flags & CANNM_FLAG_RX_REPEAT_BIT))
	{
		/* 对端请求：回同样请求位 */
		if ((TRUE == config->NodeDetectionEnabled) &&
		    (CANNM_PDU_OFF != config->PduCbvPosition))
		{
			context->data[config->PduCbvPosition] |= CANNM_CBV_REPEAT_MESSAGE_REQUEST;
		}
	}
#ifdef CANNM_REQUEST_BIT_AUTO_SET
	if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		if (CANNM_PDU_OFF != config->PduCbvPosition)
		{
			context->data[config->PduCbvPosition] |= CANNM_CBV_REPEAT_MESSAGE_REQUEST;
		}
	}
#endif

	context->flags &= (uint16_t)~(CANNM_FLAG_REPEAT_REQUEST | CANNM_FLAG_RX_REPEAT_BIT);
	CanNm_TimerSet(context, CANNM_TIMER_TX, config->MsgCycleOffset);
	CanNm_TimerSet(context, CANNM_TIMER_REPEAT_MESSAGE, config->RepeatMessageTime);
}

/** @brief 清除本端置的 RepeatMessage 请求位 @SWS_CanNm_00107 */
static void CanNm_ClearRepeatRequestBit(CanNm_ChannelContextType *context,
                                        const CanNm_ChannelConfigType *config)
{
	if (CANNM_PDU_OFF != config->PduCbvPosition)
	{
		context->data[config->PduCbvPosition] &= (uint8_t)~CANNM_CBV_REPEAT_MESSAGE_REQUEST;
	}
}

/* ============================ [ 内部：各状态主函数 ] ============================ */

static void CanNm_BusSleepMain(CanNm_ChannelContextType *context,
                               const CanNm_ChannelConfigType *config)
{
	if (0u != (context->flags & (CANNM_FLAG_REQUEST | CANNM_FLAG_PASSIVE_START)))
	{
		/* @SWS_CanNm_00128/00166 */
		Nm_NetworkMode(config->nmNetworkHandle);
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_BUS_SLEEP,
		                           NM_STATE_REPEAT_MESSAGE);
		CanNm_EnterNetworkMode(context, config);
	}
	else if (0u != (context->flags & CANNM_FLAG_RX_INDICATION))
	{
		/* @SWS_CanNm_00127：收到 NM 报文，通知 ComM 该网络有活动 */
		context->flags &= (uint16_t)~(CANNM_FLAG_RX_INDICATION |
		                              CANNM_FLAG_RX_REPEAT_BIT);
		Nm_NetworkStartIndication(config->nmNetworkHandle);
	}
	else
	{
		/* 保持睡眠 */
	}
}

static void CanNm_PrepareBusSleepMain(CanNm_ChannelContextType *context,
                                      const CanNm_ChannelConfigType *config)
{
	if (0u != (context->flags & (CANNM_FLAG_REQUEST | CANNM_FLAG_PASSIVE_START |
	                              CANNM_FLAG_RX_INDICATION)))
	{
		context->flags &= (uint16_t)~(CANNM_FLAG_RX_INDICATION |
		                              CANNM_FLAG_RX_REPEAT_BIT);
		Nm_NetworkMode(config->nmNetworkHandle);
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_PREPARE_BUS_SLEEP,
		                           NM_STATE_REPEAT_MESSAGE);
		CanNm_EnterNetworkMode(context, config);
	}
	else if (CanNm_TimerExpired(context, CANNM_TIMER_WAIT_BUS_SLEEP))
	{
		context->state = NM_STATE_BUS_SLEEP;
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_PREPARE_BUS_SLEEP,
		                           NM_STATE_BUS_SLEEP);
		Nm_BusSleepMode(config->nmNetworkHandle);
	}
	else if (FALSE == CanNm_TimerActive(context, CANNM_TIMER_WAIT_BUS_SLEEP))
	{
		CanNm_TimerSet(context, CANNM_TIMER_WAIT_BUS_SLEEP, config->WaitBusSleepTime);
	}
	else
	{
		/* 等待 */
	}
}

static void CanNm_ReadySleepMain(CanNm_ChannelContextType *context,
                                 const CanNm_ChannelConfigType *config)
{
	if (0u != (context->flags & CANNM_FLAG_RX_INDICATION))
	{
		context->flags &= (uint16_t)~CANNM_FLAG_RX_INDICATION;
	}

	if (0u != (context->flags & (CANNM_FLAG_REPEAT_REQUEST | CANNM_FLAG_RX_REPEAT_BIT)))
	{
		/* @SWS_CanNm_00113 */
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_READY_SLEEP,
		                           NM_STATE_REPEAT_MESSAGE);
		CanNm_EnterRepeatMessageMode(context, config);
	}
	else if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		context->state = NM_STATE_NORMAL_OPERATION;
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_READY_SLEEP,
		                           NM_STATE_NORMAL_OPERATION);
		CanNm_SendMessage(context, config, config->MsgCycleTime);
	}
	else
	{
		/* 保持 ReadySleep */
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_NM_TIMEOUT))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_NM_TIMEOUT))
		{
			if (NM_STATE_READY_SLEEP == context->state)
			{
				/* @SWS_CanNm_00178：进入 PrepareBusSleep */
				CanNm_TimerStop(context, CANNM_TIMER_NM_TIMEOUT);
				CanNm_TimerSet(context, CANNM_TIMER_WAIT_BUS_SLEEP,
				               config->WaitBusSleepTime);
				context->state = NM_STATE_PREPARE_BUS_SLEEP;
				if ((TRUE == config->ActiveWakeupBitEnabled) &&
				    (CANNM_PDU_OFF != config->PduCbvPosition))
				{
					context->data[config->PduCbvPosition] &=
						(uint8_t)~CANNM_CBV_ACTIVE_WAKEUP;
				}
				Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_READY_SLEEP,
				                           NM_STATE_PREPARE_BUS_SLEEP);
				Nm_PrepareBusSleepMode(config->nmNetworkHandle);
			}
			else
			{
				CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
			}
		}
	}
	else if (0u == (context->flags & CANNM_FLAG_DISABLE_COMM))
	{
		/* @SWS_CanNm_00179：定时器丢了就补上 */
		CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
	}
	else
	{
		/* 通信被禁止，不启动 NMTimeout */
	}
}

static void CanNm_NormalOperationMain(CanNm_ChannelContextType *context,
                                      const CanNm_ChannelConfigType *config)
{
	uint16_t reload = config->MsgCycleTime;

	if (CanNm_TimerActive(context, CANNM_TIMER_TX_TIMEOUT))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_TX_TIMEOUT))
		{
			CanNm_TimerStop(context, CANNM_TIMER_TX_TIMEOUT);
			Nm_TxTimeoutException(config->nmNetworkHandle);
		}
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_NM_TIMEOUT))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_NM_TIMEOUT))
		{
			CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
		}
	}
	else
	{
		CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
	}

	if (0u != (context->flags & CANNM_FLAG_RX_INDICATION))
	{
		context->flags &= (uint16_t)~CANNM_FLAG_RX_INDICATION;
		if (config->MsgReducedTime > 0u)
		{
			/* @SWS_CanNm_00069：刚收到报文，本端推迟发送 */
			CanNm_TimerSet(context, CANNM_TIMER_TX, config->MsgReducedTime);
		}
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_TX))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_TX))
		{
			CanNm_SendMessage(context, config, reload);
		}
	}
	else
	{
		CanNm_TimerSet(context, CANNM_TIMER_TX, reload);
	}

	if (0u != (context->flags & (CANNM_FLAG_REPEAT_REQUEST | CANNM_FLAG_RX_REPEAT_BIT)))
	{
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_NORMAL_OPERATION,
		                           NM_STATE_REPEAT_MESSAGE);
		CanNm_EnterRepeatMessageMode(context, config);
	}
	else if (0u == (context->flags & CANNM_FLAG_REQUEST))
	{
		/* @SWS_CanNm_00118：本地释放请求，回 ReadySleep */
		context->state = NM_STATE_READY_SLEEP;
		Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_NORMAL_OPERATION,
		                           NM_STATE_READY_SLEEP);
	}
	else
	{
		/* 保持 NormalOperation */
	}
}

static void CanNm_RepeatMessageMain(CanNm_ChannelContextType *context,
                                    const CanNm_ChannelConfigType *config)
{
	uint16_t reload = config->MsgCycleTime;

	if (0u != (context->flags & CANNM_FLAG_RX_INDICATION))
	{
		context->flags &= (uint16_t)~(CANNM_FLAG_RX_INDICATION |
		                              CANNM_FLAG_RX_REPEAT_BIT);
	}

#ifdef CANNM_REQUEST_BIT_AUTO_SET
	if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		if (CANNM_PDU_OFF != config->PduCbvPosition)
		{
			context->data[config->PduCbvPosition] |= CANNM_CBV_REPEAT_MESSAGE_REQUEST;
		}
	}
#endif

	if (0u != (context->flags & CANNM_FLAG_REQUEST))
	{
		if ((config->ImmediateNmTransmissions > 0u) &&
		    (context->TxCounter < (uint8_t)(config->ImmediateNmTransmissions - 1u)))
		{
			reload = config->ImmediateNmCycleTime;
		}
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_TX_TIMEOUT))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_TX_TIMEOUT))
		{
			CanNm_TimerStop(context, CANNM_TIMER_TX_TIMEOUT);
			Nm_TxTimeoutException(config->nmNetworkHandle);
		}
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_NM_TIMEOUT))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_NM_TIMEOUT))
		{
			CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
		}
	}
	else
	{
		CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_TX))
	{
		if (CanNm_TimerExpired(context, CANNM_TIMER_TX))
		{
			CanNm_SendMessage(context, config, reload);
		}
	}
	else
	{
		CanNm_TimerSet(context, CANNM_TIMER_TX, reload);
	}

	if (CanNm_TimerActive(context, CANNM_TIMER_REPEAT_MESSAGE) &&
	    CanNm_TimerExpired(context, CANNM_TIMER_REPEAT_MESSAGE))
	{
		/* @SWS_CanNm_00110：RepeatMessage 到期 */
		if (0u != (context->flags & CANNM_FLAG_REQUEST))
		{
			context->state = NM_STATE_NORMAL_OPERATION;
			Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_REPEAT_MESSAGE,
			                           NM_STATE_NORMAL_OPERATION);
		}
		else
		{
			context->state = NM_STATE_READY_SLEEP;
			Nm_StateChangeNotification(config->nmNetworkHandle, NM_STATE_REPEAT_MESSAGE,
			                           NM_STATE_READY_SLEEP);
		}
		CanNm_ClearRepeatRequestBit(context, config);
	}
	else if (FALSE == CanNm_TimerActive(context, CANNM_TIMER_REPEAT_MESSAGE))
	{
		CanNm_TimerSet(context, CANNM_TIMER_REPEAT_MESSAGE, config->RepeatMessageTime);
	}
	else
	{
		/* 继续重发 */
	}
}

/* ============================ [ 公共：初始化与状态 ] ============================ */

void CanNm_Init(const CanNm_ConfigType *configPtr)
{
	uint8_t channel;
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;

	(void)configPtr;
	s_config = &CanNm_Config;

	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		context = CanNm_Context(channel);
		config = CanNm_Cfg(channel);
		(void)memset(context, 0, sizeof(*context));
		context->state = NM_STATE_BUS_SLEEP;   /* @SWS_CanNm_00141 */
		(void)memset(context->data, 0xFF, sizeof(context->data));
		(void)memset(context->rxPdu, 0xFF, sizeof(context->rxPdu));
		if (CANNM_PDU_OFF != config->PduNidPosition)
		{
			context->data[config->PduNidPosition] = config->NodeId;  /* @SWS_CanNm_00013 */
		}
		if (CANNM_PDU_OFF != config->PduCbvPosition)
		{
			context->data[config->PduCbvPosition] = 0x00u;  /* @SWS_CanNm_00085 */
		}
	}
}

void CanNm_DeInit(void)
{
	uint8_t channel;

	if (NULL == s_config)
	{
		return;
	}
	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		CanNm_Context(channel)->state = NM_STATE_UNINIT;
	}
}

Std_ReturnType CanNm_PassiveStartUp(NetworkHandleType nmChannelHandle)
{
	CanNm_ChannelContextType *context;
	Std_ReturnType ret = E_NOT_OK;

	DET_VALIDATE(NULL != s_config, 0x01, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x01,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	if ((NM_STATE_BUS_SLEEP == context->state) ||
	    (NM_STATE_PREPARE_BUS_SLEEP == context->state))
	{
		/* @SWS_CanNm_00128：只置标志，状态机下一拍处理 */
		context->flags |= CANNM_FLAG_PASSIVE_START;
		ret = E_OK;
	}
	return ret;
}

Std_ReturnType CanNm_NetworkRequest(NetworkHandleType nmChannelHandle)
{
	DET_VALIDATE(NULL != s_config, 0x02, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x02,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	CanNm_Context(nmChannelHandle)->flags |= CANNM_FLAG_REQUEST;
	return E_OK;
}

Std_ReturnType CanNm_NetworkRelease(NetworkHandleType nmChannelHandle)
{
	DET_VALIDATE(NULL != s_config, 0x03, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x03,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	CanNm_Context(nmChannelHandle)->flags &= (uint16_t)~CANNM_FLAG_REQUEST;
	return E_OK;
}

Std_ReturnType CanNm_RepeatMessageRequest(NetworkHandleType nmChannelHandle)
{
	CanNm_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x08, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x08,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	if ((NM_STATE_READY_SLEEP == context->state) ||
	    (NM_STATE_NORMAL_OPERATION == context->state))
	{
		context->flags |= CANNM_FLAG_REPEAT_REQUEST;
		return E_OK;
	}
	return E_NOT_OK;   /* @SWS_CanNm_00137 */
}

Std_ReturnType CanNm_DisableCommunication(NetworkHandleType nmChannelHandle)
{
	CanNm_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x0C, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x0C,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	context->flags |= CANNM_FLAG_DISABLE_COMM;
	CanNm_TimerStop(context, CANNM_TIMER_TX);        /* @SWS_CanNm_00173 */
	CanNm_TimerStop(context, CANNM_TIMER_NM_TIMEOUT); /* @SWS_CanNm_00174 */
	return E_OK;
}

Std_ReturnType CanNm_EnableCommunication(NetworkHandleType nmChannelHandle)
{
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;

	DET_VALIDATE(NULL != s_config, 0x0D, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x0D,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	config = CanNm_Cfg(nmChannelHandle);
	context->flags &= (uint16_t)~CANNM_FLAG_DISABLE_COMM;
	CanNm_TimerSet(context, CANNM_TIMER_TX, 0u);                     /* @SWS_CanNm_00178 */
	CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime); /* 00179 */
	return E_OK;
}

/* ============================ [ 公共：回调 ] ============================ */

void CanNm_RxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;
	uint16_t flags;

	DET_VALIDATE(NULL != s_config, 0x42, CANNM_E_UNINIT, return);
	DET_VALIDATE(RxPduId < s_config->numOfChannels, 0x42, CANNM_E_INVALID_CHANNEL, return);
	DET_VALIDATE((NULL != PduInfoPtr) && (NULL != PduInfoPtr->SduDataPtr), 0x42,
	             CANNM_E_PARAM_POINTER, return);

	context = CanNm_Context((uint8_t)RxPduId);
	config = CanNm_Cfg((uint8_t)RxPduId);
	flags = CANNM_FLAG_RX_INDICATION | CANNM_FLAG_NM_PDU_RECEIVED;

	if (PduInfoPtr->SduLength >= CANNM_PDU_LENGTH)
	{
		(void)memcpy(context->rxPdu, PduInfoPtr->SduDataPtr, CANNM_PDU_LENGTH);
	}
	else
	{
		(void)memcpy(context->rxPdu, PduInfoPtr->SduDataPtr, PduInfoPtr->SduLength);
	}

	if (CANNM_PDU_OFF != config->PduCbvPosition)
	{
		if (0u != (context->rxPdu[config->PduCbvPosition] &
		           CANNM_CBV_REPEAT_MESSAGE_REQUEST))
		{
			if (TRUE == config->NodeDetectionEnabled)
			{
				/* @SWS_CanNm_00119：活动状态下收到 RM 请求 */
				if ((NM_STATE_NORMAL_OPERATION == context->state) ||
				    (NM_STATE_READY_SLEEP == context->state))
				{
					flags |= CANNM_FLAG_RX_REPEAT_BIT;
				}
			}
			/* @SWS_CanNm_00014 */
			if ((TRUE == config->RepeatMsgIndEnabled) &&
			    (TRUE == config->NodeDetectionEnabled))
			{
				Nm_RepeatMessageIndication(config->nmNetworkHandle);
			}
		}
	}

	if ((NM_STATE_NORMAL_OPERATION == context->state) ||
	    (NM_STATE_REPEAT_MESSAGE == context->state) ||
	    (NM_STATE_READY_SLEEP == context->state))
	{
		CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
	}
	context->flags |= flags;
}

void CanNm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;

	DET_VALIDATE(NULL != s_config, 0x40, CANNM_E_UNINIT, return);
	DET_VALIDATE(TxPduId < s_config->numOfChannels, 0x40, CANNM_E_INVALID_CHANNEL, return);

	context = CanNm_Context((uint8_t)TxPduId);
	config = CanNm_Cfg((uint8_t)TxPduId);
	if (E_OK == result)
	{
		if (context->TxCounter < 0xFFu)
		{
			context->TxCounter++;
		}
		/* @SWS_CanNm_00065：发送成功，清 TX 超时 */
		CanNm_TimerStop(context, CANNM_TIMER_TX_TIMEOUT);
		if ((NM_STATE_NORMAL_OPERATION == context->state) ||
		    (NM_STATE_REPEAT_MESSAGE == context->state) ||
		    (NM_STATE_READY_SLEEP == context->state))
		{
			CanNm_TimerSet(context, CANNM_TIMER_NM_TIMEOUT, config->NmTimeoutTime);
		}
	}
	else
	{
		/* @SWS_CanNm_00066 */
		Nm_TxTimeoutException(config->nmNetworkHandle);
	}
}

/* ============================ [ 公共：查询 ] ============================ */

Std_ReturnType CanNm_SetUserData(NetworkHandleType nmChannelHandle, const uint8_t *nmUserDataPtr)
{
	DET_VALIDATE(NULL != s_config, 0x04, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x04,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE(NULL != nmUserDataPtr, 0x04, CANNM_E_PARAM_POINTER, return E_NOT_OK);

	CanNm_ApplyUserData(CanNm_Context(nmChannelHandle), CanNm_Cfg(nmChannelHandle),
	                    nmUserDataPtr);
	return E_OK;
}

Std_ReturnType CanNm_GetUserData(NetworkHandleType nmChannelHandle, uint8_t *nmUserDataPtr)
{
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;
	uint8_t reserved = 0u;
	uint8_t index;
	uint8_t word = 0u;

	DET_VALIDATE(NULL != s_config, 0x05, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x05,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE(NULL != nmUserDataPtr, 0x05, CANNM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	config = CanNm_Cfg(nmChannelHandle);
	if (CANNM_PDU_OFF != config->PduNidPosition)
	{
		reserved |= (uint8_t)(1u << config->PduNidPosition);
	}
	if (CANNM_PDU_OFF != config->PduCbvPosition)
	{
		reserved |= (uint8_t)(1u << config->PduCbvPosition);
	}
	for (index = 0u; index < CANNM_PDU_LENGTH; index++)
	{
		if (0u == (reserved & (uint8_t)(1u << index)))
		{
			nmUserDataPtr[word] = context->data[index];
			word++;
		}
	}
	return E_OK;
}

Std_ReturnType CanNm_GetPduData(NetworkHandleType nmChannelHandle, uint8_t *nmPduDataPtr)
{
	CanNm_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x0A, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x0A,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE(NULL != nmPduDataPtr, 0x0A, CANNM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	if (0u != (context->flags & CANNM_FLAG_NM_PDU_RECEIVED))
	{
		(void)memcpy(nmPduDataPtr, context->rxPdu, CANNM_PDU_LENGTH);
		return E_OK;
	}
	return E_NOT_OK;
}

Std_ReturnType CanNm_GetNodeIdentifier(NetworkHandleType nmChannelHandle, uint8_t *nmNodeIdPtr)
{
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;
	uint8_t nodeId = CANNM_INVALID_NODE_ID;

	DET_VALIDATE(NULL != s_config, 0x06, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x06,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE(NULL != nmNodeIdPtr, 0x06, CANNM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	config = CanNm_Cfg(nmChannelHandle);
	if (CANNM_PDU_OFF != config->PduNidPosition)
	{
		nodeId = context->rxPdu[config->PduNidPosition];
	}
	if (CANNM_INVALID_NODE_ID == nodeId)
	{
		return E_NOT_OK;
	}
	*nmNodeIdPtr = nodeId;
	return E_OK;
}

Std_ReturnType CanNm_GetLocalNodeIdentifier(NetworkHandleType nmChannelHandle,
                                            uint8_t *nmNodeIdPtr)
{
	DET_VALIDATE(NULL != s_config, 0x07, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x07,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE(NULL != nmNodeIdPtr, 0x07, CANNM_E_PARAM_POINTER, return E_NOT_OK);

	*nmNodeIdPtr = CanNm_Cfg(nmChannelHandle)->NodeId;
	return E_OK;
}

Std_ReturnType CanNm_GetState(NetworkHandleType nmChannelHandle, Nm_StateType *nmStatePtr,
                              Nm_ModeType *nmModePtr)
{
	CanNm_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x0B, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(nmChannelHandle < s_config->numOfChannels, 0x0B,
	             CANNM_E_INVALID_CHANNEL, return E_NOT_OK);
	DET_VALIDATE((NULL != nmStatePtr) && (NULL != nmModePtr), 0x0B,
	             CANNM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanNm_Context(nmChannelHandle);
	*nmStatePtr = context->state;
	switch (context->state)
	{
		case NM_STATE_BUS_SLEEP:
			*nmModePtr = NM_MODE_BUS_SLEEP;
			break;
		case NM_STATE_PREPARE_BUS_SLEEP:
			*nmModePtr = NM_MODE_PREPARE_BUS_SLEEP;
			break;
		default:
			*nmModePtr = NM_MODE_NETWORK;
			break;
	}
	return E_OK;
}

Std_ReturnType CanNm_TriggerTransmit(PduIdType TxPduId, PduInfoType *PduInfoPtr)
{
	CanNm_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x41, CANNM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(TxPduId < s_config->numOfChannels, 0x41, CANNM_E_INVALID_TX_ID,
	             return E_NOT_OK);
	DET_VALIDATE((NULL != PduInfoPtr) && (NULL != PduInfoPtr->SduDataPtr), 0x41,
	             CANNM_E_PARAM_POINTER, return E_NOT_OK);

	context = CanNm_Context((uint8_t)TxPduId);
	(void)memcpy(PduInfoPtr->SduDataPtr, context->data, CANNM_PDU_LENGTH);
	PduInfoPtr->SduLength = CANNM_PDU_LENGTH;
	return E_OK;
}

/* ============================ [ 公共：周期与版本 ] ============================ */

void CanNm_MainFunction(void)
{
	uint8_t channel;
	CanNm_ChannelContextType *context;
	const CanNm_ChannelConfigType *config;

	DET_VALIDATE(NULL != s_config, 0x13, CANNM_E_UNINIT, return);

	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		context = CanNm_Context(channel);
		config = CanNm_Cfg(channel);
		switch (context->state)
		{
			case NM_STATE_BUS_SLEEP:
				CanNm_BusSleepMain(context, config);
				break;
			case NM_STATE_PREPARE_BUS_SLEEP:
				CanNm_PrepareBusSleepMain(context, config);
				break;
			case NM_STATE_READY_SLEEP:
				CanNm_ReadySleepMain(context, config);
				break;
			case NM_STATE_NORMAL_OPERATION:
				CanNm_NormalOperationMain(context, config);
				break;
			case NM_STATE_REPEAT_MESSAGE:
				CanNm_RepeatMessageMain(context, config);
				break;
			default:
				break;
		}
	}
}

void CanNm_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0xF1, CANNM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CANNM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
