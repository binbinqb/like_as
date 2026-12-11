/**
 * @file    Dcm.c
 * @brief   诊断通信管理入口：上下文、缓冲区、PduR 回调、响应发送
 *
 * @details 数据流：
 *          @code
 *          CanTp --StartOfReception/CopyRxData/TpRxIndication--> Dcm rxBuffer
 *          Dcm_MainFunction:
 *            Request  : rxBuffer 完整 -> Dsd 分发
 *            Dsl      : P2 / P2* / S3/复位计时
 *            Response : txBuffer -> PduR_DcmTransmit -> CanTp 拉数据
 *          @endcode
 *
 *          @note 本实现保留与现有配置表兼容的字段布局；缓冲区状态机只用
 *          IDLE/PROVIDED/FULL 三态，`DEAD` 为兼容保留。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dcm_Priv.h"
#include "PduR_Dcm.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 数据 ] ============================ */

extern const Dcm_ConfigType Dcm_Config;

static Dcm_ContextType s_context;

/* ============================ [ 内部：访问器 ] ============================ */

Dcm_ContextType *Dcm_GetContext(void)
{
	return &s_context;
}

P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) Dcm_GetConfig(void)
{
	return &Dcm_Config;
}

/* ============================ [ 公共：初始化与主函数 ] ============================ */

void Dcm_Init(P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) configPtr)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	(void)configPtr;

	(void)memset(context, 0, sizeof(Dcm_ContextType));
	context->rxBufferState = DCM_BUFFER_IDLE;
	context->txBufferState = DCM_BUFFER_IDLE;
	context->curPduId = DCM_INVALID_PDU_ID;
	Dcm_DslInit();
	Dcm_DspInit();

#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	/* 只在配置了失败次数门限（>0）时才启用延时；否则 0 会让条件恒真。 */
	if ((config->SecurityNumAttDelay > 0u) &&
	    (Dcm_NvmSecurityAccess_Ram.AttemptCounter >= config->SecurityNumAttDelay))
	{
		context->securityDelayTimer = config->SecurityDelayTime;
	}
#else
	(void)config;
#endif
}

void Dcm_MainFunction(void)
{
	Dcm_MainFunction_Request();
	Dcm_DslMainFunction();
	Dcm_MainFunction_Response();
}

/** @brief 发送侧：优先把待发的 0x78 发出去，其次发正/负响应 */
void Dcm_MainFunction_Response(void)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	PduInfoType pdu;
	Std_ReturnType ret;
	PduIdType txPduId = DCM_INVALID_PDU_ID;
	uint8_t sendPending = 0u;
	uint8_t sendResponse = 0u;

	pdu.SduDataPtr = config->txBuffer;
	pdu.MetaDataPtr = NULL;

	/* 临界区只做状态判定与占位：判断"这拍该发什么"并先把状态改成
	 * PROVIDED（0x78）或 FULL→PROVIDED（正/负响应），防止 ISR 回调
	 * （TpTxConfirmation/CopyTxData）与本函数抢同一份状态。
	 * PduR 发送在临界区外（CanTp 会同步回调 Dcm_CopyTxData）。 */
	DCM_CRITICAL_ENTER();
	if (DCM_RESPONSE_PENDING == context->responsePending)
	{
		if (context->curPduId < config->numOfChls)
		{
			txPduId = config->channles[context->curPduId].TxPduId;
			/* 数据由 Dcm_CopyTxData 填 7F xx 78；这里给非空指针，
			 * 避免 CanTp/DET 的指针校验拒绝 0x78 请求（数据本身不用） */
			pdu.SduLength = 3u;
			context->responsePending = DCM_RESPONSE_PENDING_PROVIDED;
			sendPending = 1u;
		}
		else
		{
			context->responsePending = DCM_NO_RESPONSE_PENDING;
		}
	}
	else if ((DCM_NO_RESPONSE_PENDING == context->responsePending) &&
	         (DCM_BUFFER_FULL == context->txBufferState))
	{
		if (context->curPduId < config->numOfChls)
		{
			txPduId = config->channles[context->curPduId].TxPduId;
			pdu.SduLength = context->TxTpSduLength;
			context->txBufferState = DCM_BUFFER_PROVIDED;
			context->TxIndex = 0u;
			sendResponse = 1u;
		}
		else
		{
			context->txBufferState = DCM_BUFFER_IDLE;
		}
	}
	else
	{
		/* 无待发内容 */
	}
	DCM_CRITICAL_EXIT();

	if (DCM_INVALID_PDU_ID == txPduId)
	{
		return;
	}

	ret = PduR_DcmTransmit(txPduId, &pdu);

	/* 处理发送结果：CanTp 忙时返回 E_NOT_OK（不是 E_BUSY），所以 E_NOT_OK
	 * 也按"暂时未受理"逐拍重试；重试到 DCM_TX_RETRY_MAX 仍失败才放弃，
	 * 避免死循环，也不因一次瞬时忙丢响应。 */
	DCM_CRITICAL_ENTER();
	if (0u != sendPending)
	{
		if (E_OK == ret)
		{
			context->respPendRetry = 0u;
		}
		else
		{
			context->responsePending = DCM_RESPONSE_PENDING;   /* 下一拍重试 */
			context->respPendRetry++;
			if (context->respPendRetry >= DCM_TX_RETRY_MAX)
			{
				/* 0x78 一直发不出去：放弃本次挂起通知，让服务继续推进，
				 * 避免 P2* 重试死循环。 */
				context->responsePending = DCM_NO_RESPONSE_PENDING;
				context->respPendRetry = 0u;
			}
		}
	}
	else if (0u != sendResponse)
	{
		if (E_OK == ret)
		{
			context->txRetry = 0u;
		}
		else
		{
			context->txBufferState = DCM_BUFFER_FULL;   /* CanTp 忙，稍后再试 */
			context->txRetry++;
			if (context->txRetry >= DCM_TX_RETRY_MAX)
			{
				context->txBufferState = DCM_BUFFER_IDLE;
				context->txRetry = 0u;
			}
		}
	}
	else
	{
		/* 无待发内容 */
	}
	DCM_CRITICAL_EXIT();
}

Std_ReturnType Dcm_GetRxPduId(PduIdType *pduId)
{
	DET_VALIDATE(NULL != pduId, 0xF1, DCM_E_PARAM_POINTER, return E_NOT_OK);

	*pduId = Dcm_GetContext()->msgContext.dcmRxPduId;
	return E_OK;
}

/* ============================ [ PduR：接收方向 ] ============================ */

BufReq_ReturnType Dcm_StartOfReception(PduIdType id, const PduInfoType *info,
                                       PduLengthType TpSduLength,
                                       PduLengthType *bufferSizePtr)
{
	BufReq_ReturnType ret = BUFREQ_OK;
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();

	DET_VALIDATE(id < config->numOfChls, 0x46, DCM_E_PARAM, return BUFREQ_E_NOT_OK);
	DET_VALIDATE((NULL != info) && (NULL != info->SduDataPtr), 0x46,
	             DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(NULL != bufferSizePtr, 0x46, DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);

	DCM_CRITICAL_ENTER();
	if ((2u == TpSduLength) && (info->SduLength >= 2u) &&
	    (0x3Eu == info->SduDataPtr[0]) && (0x80u == info->SduDataPtr[1]))
	{
		/* @SWS_Dcm_00557：3E 80 只续 S3，不应答 */
		if (DCM_DEFAULT_SESSION != context->currentSession)
		{
			context->timerS3Server = config->timing->S3Server;
		}
		ret = BUFREQ_E_BUSY;
	}
	else if ((DCM_BUFFER_IDLE != context->txBufferState) && (id != context->curPduId))
	{
		/* 响应未发完，不接受其它通道的新请求 */
		ret = BUFREQ_E_BUSY;
	}
	else if (DCM_BUFFER_IDLE == context->rxBufferState)
	{
		if (TpSduLength > config->rxBufferSize)
		{
			ret = BUFREQ_E_OVFL;   /* @SWS_Dcm_00444 */
		}
		else if (0u == TpSduLength)
		{
			ret = BUFREQ_E_NOT_OK; /* @SWS_Dcm_00642 */
		}
		else
		{
			*bufferSizePtr = config->rxBufferSize;
			context->curPduId = id;
			context->RxIndex = 0u;
			context->RxTpSduLength = TpSduLength;
			context->rxBufferState = DCM_BUFFER_PROVIDED;
		}
	}
	else
	{
		ret = BUFREQ_E_BUSY;
	}
	DCM_CRITICAL_EXIT();

	return ret;
}

BufReq_ReturnType Dcm_CopyRxData(PduIdType id, const PduInfoType *info,
                                 PduLengthType *bufferSizePtr)
{
	BufReq_ReturnType ret = BUFREQ_E_NOT_OK;
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();

	DET_VALIDATE(id < config->numOfChls, 0x44, DCM_E_PARAM, return BUFREQ_E_NOT_OK);
	DET_VALIDATE((NULL != info) && (NULL != info->SduDataPtr), 0x44,
	             DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(NULL != bufferSizePtr, 0x44, DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);

	DCM_CRITICAL_ENTER();
	if ((DCM_BUFFER_PROVIDED == context->rxBufferState) && (context->curPduId == id))
	{
		if (0u == info->SduLength)
		{
			ret = BUFREQ_OK;   /* @SWS_Dcm_00996 */
		}
		else if ((context->RxIndex + info->SduLength) <= context->RxTpSduLength)
		{
			(void)memcpy(&config->rxBuffer[context->RxIndex], info->SduDataPtr,
			             info->SduLength);
			context->RxIndex += info->SduLength;
			ret = BUFREQ_OK;
		}
		else
		{
			/* owner 的接收越界：中止本次接收 */
		}

		if (BUFREQ_OK == ret)
		{
			*bufferSizePtr = context->RxTpSduLength - context->RxIndex; /* @SWS_Dcm_00443 */
		}
		else
		{
			context->rxBufferState = DCM_BUFFER_IDLE;
		}
	}
	/* DM-5：非 owner（另一个通道/上一笔会话的迟到回调）只返回错误，
	 * 不清当前 owner 的接收状态。 */
	DCM_CRITICAL_EXIT();

	return ret;
}

void Dcm_TpRxIndication(PduIdType id, Std_ReturnType result)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();

	DET_VALIDATE(id < config->numOfChls, 0x45, DCM_E_PARAM, return);

	DCM_CRITICAL_ENTER();
	if (context->curPduId != id)
	{
		/* DM-5：非 owner 的迟到指示只丢弃，不动当前接收会话。 */
	}
	else if ((E_OK == result) && (DCM_BUFFER_PROVIDED == context->rxBufferState))
	{
		if (context->RxIndex == context->RxTpSduLength)
		{
			/* 组请求上下文：reqData 指向 SID 之后 */
			context->msgContext.msgAddInfo.reqType = config->channles[id].reqType;
			context->msgContext.msgAddInfo.suppressPosResponse = DCM_NOT_SUPRESS_POSITIVE_RESPONCE;
			context->msgContext.dcmRxPduId = id;
			context->msgContext.reqData = &config->rxBuffer[1];
			context->msgContext.reqDataLen = context->RxTpSduLength - 1u;
			context->msgContext.resData = &config->txBuffer[1];
			context->msgContext.resDataLen = 0u;
			context->msgContext.resMaxDataLen = config->txBufferSize - 1u;
			context->opStatus = DCM_INITIAL;
			context->rxBufferState = DCM_BUFFER_FULL;
		}
		else
		{
			context->rxBufferState = DCM_BUFFER_IDLE;
		}
	}
	else
	{
		/* owner 的失败/不完整指示：释放接收会话 */
		context->rxBufferState = DCM_BUFFER_IDLE;
	}
	DCM_CRITICAL_EXIT();
}

/* ============================ [ PduR：发送方向 ] ============================ */

BufReq_ReturnType Dcm_CopyTxData(PduIdType id, const PduInfoType *info,
                                 const RetryInfoType *retry,
                                 PduLengthType *availableDataPtr)
{
	BufReq_ReturnType ret = BUFREQ_E_NOT_OK;
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	(void)retry;

	DET_VALIDATE(id < config->numOfChls, 0x43, DCM_E_PARAM, return BUFREQ_E_NOT_OK);
	DET_VALIDATE((NULL != info) && (NULL != info->SduDataPtr), 0x43,
	             DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(NULL != availableDataPtr, 0x43, DCM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);

	DCM_CRITICAL_ENTER();
	if ((DCM_RESPONSE_PENDING_PROVIDED == context->responsePending) &&
	    (context->curPduId == id))
	{
		if (info->SduLength >= 3u)
		{
			info->SduDataPtr[0] = SID_NEGATIVE_RESPONSE;
			info->SduDataPtr[1] = context->currentSID;
			info->SduDataPtr[2] = DCM_E_RESPONSE_PENDING;
			context->responsePending = DCM_RESPONSE_PENDING_TXING;
			*availableDataPtr = 0u;
			ret = BUFREQ_OK;
		}
		else
		{
			context->responsePending = DCM_NO_RESPONSE_PENDING;
		}
	}
	else if ((DCM_BUFFER_PROVIDED == context->txBufferState) &&
	         (context->curPduId == id))
	{
		if ((context->TxIndex + info->SduLength) <= context->TxTpSduLength)
		{
			(void)memcpy(info->SduDataPtr, &config->txBuffer[context->TxIndex],
			             info->SduLength);
			context->TxIndex += info->SduLength;
			*availableDataPtr = context->TxTpSduLength - context->TxIndex;
			ret = BUFREQ_OK;
		}
		else
		{
			/* owner 的取数越界：中止本次发送 */
			context->txBufferState = DCM_BUFFER_IDLE;
		}
	}
	/* DM-5：非 owner 的迟到取数只返回错误，不清 owner 的发送状态。 */
	DCM_CRITICAL_EXIT();

	return ret;
}

void Dcm_TpTxConfirmation(PduIdType id, Std_ReturnType result)
{
	Dcm_ContextType *context = Dcm_GetContext();

	DET_VALIDATE(id < Dcm_GetConfig()->numOfChls, 0x48, DCM_E_PARAM, return);

	DCM_CRITICAL_ENTER();
	if (context->curPduId != id)
	{
		/* DM-5：非 owner 的迟到确认只丢弃，不动 owner 的发送状态。 */
	}
	else if (DCM_RESPONSE_PENDING_TXING == context->responsePending)
	{
		context->responsePending = DCM_NO_RESPONSE_PENDING;
		context->respPendRetry = 0u;
	}
	else if (DCM_BUFFER_PROVIDED == context->txBufferState)
	{
		/* 发送完成（成功/失败都释放）；若还有未取完的数据，说明 CanTp
		 * 异常，同样直接释放，避免响应状态卡死。 */
		(void)result;
		context->txBufferState = DCM_BUFFER_IDLE;
		context->txRetry = 0u;
	}
	else
	{
		/* 其它状态下的确认忽略 */
	}
	DCM_CRITICAL_EXIT();
}

/* ============================ [ 公共：版本 ] ============================ */

void Dcm_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x24, DCM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_DCM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
