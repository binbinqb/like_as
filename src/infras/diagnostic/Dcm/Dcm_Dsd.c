/**
 * @file    Dcm_Dsd.c
 * @brief   诊断服务分发：SID 查找、访问检查、子功能抑制位、响应挂起编排
 *
 * @details 每个主循环周期处理一次已收齐的请求：
 *          @code
 *          SID -> 服务表查找 -> 会话/安全/寻址检查 -> 子功能屏蔽位
 *              -> 服务实现 -> Dcm_DslProcessingDone(正/负响应/0x78)
 *          @endcode
 *          响应挂起（0x78）的续做由 `opStatus` 驱动：服务返回 DCM_E_PENDING
 *          后，下一个周期用 DCM_PENDING 再次调用同一服务；强制 0x78
 *          （DCM_E_FORCE_RCRRP）则在 0x78 发出后才继续。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dcm_Priv.h"

/* ============================ [ 内部：服务查找 ] ============================ */

P2CONST(Dcm_ServiceTableType, AUTOMATIC, DCM_CONST)
Dcm_GetActiveServiceTable(Dcm_ContextType *context,
                          P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config)
{
	(void)context;   /* 当前只有一张服务表；多表时按通道选择 */
	return config->serviceTables[0];
}

static P2CONST(Dcm_ServiceType, AUTOMATIC, DCM_CONST)
Dcm_DsdFindService(P2CONST(Dcm_ServiceTableType, AUTOMATIC, DCM_CONST) table, uint8_t sid)
{
	uint16_t index;

	for (index = 0u; index < table->numOfServices; index++)
	{
		if (table->services[index].SID == sid)
		{
			return &table->services[index];
		}
	}
	return NULL;
}

/* ============================ [ 内部：服务准备 ] ============================ */

static Std_ReturnType Dcm_DsdPrepareService(
	Dcm_ContextType *context, P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config,
	uint8_t sid, Dcm_NegativeResponseCodeType *nrc)
{
	P2CONST(Dcm_ServiceType, AUTOMATIC, DCM_CONST) service =
		Dcm_DsdFindService(Dcm_GetActiveServiceTable(context, config), sid);
	Dcm_MsgContextType *msgContext = &context->msgContext;

	if (NULL == service)
	{
		*nrc = DCM_E_SERVICE_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	if (E_OK != Dcm_DslServiceSesSecPhyFuncCheck(context, &service->SesSecAccess, nrc))
	{
		return E_NOT_OK;
	}

	msgContext->msgAddInfo.suppressPosResponse = DCM_NOT_SUPRESS_POSITIVE_RESPONCE;
	if (0u != (service->SesSecAccess.miscMask & DCM_MISC_SUB_FUNCTION))
	{
		if (0u == msgContext->reqDataLen)
		{
			*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
			return E_NOT_OK;
		}
		if (0u != (msgContext->reqData[0] & SUPPRESS_POS_RESP_BIT))
		{
			msgContext->msgAddInfo.suppressPosResponse = DCM_SUPRESS_POSITIVE_RESPONCE;
			msgContext->reqData[0] &= (uint8_t)~SUPPRESS_POS_RESP_BIT;
		}
	}

	context->currentSID = sid;
	context->curService = service;
	return E_OK;
}

/* ============================ [ 内部：一次请求处理 ] ============================ */

static void Dcm_DsdHandleRequest(Dcm_ContextType *context,
                                 P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config)
{
	/* @SWS_Dcm_00084 */
	Dcm_NegativeResponseCodeType nrc = DCM_POS_RESP;
	Std_ReturnType ret = E_NOT_OK;
	uint8_t sid = config->rxBuffer[0];
	/* 先快照，防止 ISR 里的发送确认改了 responsePending */
	uint8_t responsePending;

	DCM_CRITICAL_ENTER();
	responsePending = context->responsePending;
	DCM_CRITICAL_EXIT();

	if (DCM_INITIAL == context->opStatus)
	{
		/* 任何请求都重开 S3（与 ISR 的 3E 80 续时共享） */
		DCM_CRITICAL_ENTER();
		context->timerS3Server = config->timing->S3Server;
		DCM_CRITICAL_EXIT();

		if (NULL != config->ServiceVerificationFnc)
		{
			ret = config->ServiceVerificationFnc(context->msgContext.dcmRxPduId,
			                                     config->rxBuffer,
			                                     context->RxTpSduLength, &nrc);
			if (E_REQUEST_NOT_ACCEPTED == ret)
			{
				/* @SWS_Dcm_00462：应用拒收且不响应 */
				context->rxBufferState = DCM_BUFFER_IDLE;
				context->timerP2Server = 0u;
				responsePending = TRUE;
			}
			else if (E_OK != ret)
			{
				if (DCM_POS_RESP == nrc)
				{
					nrc = DCM_E_CONDITIONS_NOT_CORRECT;
				}
			}
			else
			{
				/* 应用接受 */
			}
		}
		else
		{
			ret = E_OK;
		}

		if (E_OK == ret)
		{
			ret = Dcm_DsdPrepareService(context, config, sid, &nrc);
		}
	}
	else if (DCM_PENDING == context->opStatus)
	{
		ret = E_OK;   /* 续做上一次挂起的服务 */
	}
	else if (DCM_FORCE_RCRRP_OK == context->opStatus)
	{
		if (DCM_NO_RESPONSE_PENDING == responsePending)
		{
			/* @SWS_Dcm_00528：0x78 发出后才允许再次调用服务 */
			ret = E_OK;
		}
	}
	else
	{
		ret = E_NOT_OK;
		nrc = DCM_E_CONDITIONS_NOT_CORRECT;
	}

	if (DCM_NO_RESPONSE_PENDING != responsePending)
	{
		/* 已有 0x78 在路上，本拍不推进服务 */
		nrc = DCM_E_RESPONSE_PENDING;
	}
	else if (E_OK == ret)
	{
		ret = context->curService->dspServiceFnc(&context->msgContext, &nrc);
		if (E_OK != ret)
		{
			if (DCM_POS_RESP == nrc)
			{
				if ((DCM_E_PENDING == ret) || (DCM_E_FORCE_RCRRP == ret))
				{
					nrc = DCM_E_RESPONSE_PENDING;
				}
				else
				{
					nrc = DCM_E_CONDITIONS_NOT_CORRECT;
				}
			}
		}
	}
	else
	{
		/* 检查失败，直接走负响应 */
	}

	if (DCM_E_RESPONSE_PENDING == nrc)
	{
		if (DCM_E_FORCE_RCRRP == ret)
		{
			/* 强制 0x78：先发再继续 */
			context->respPendCnt = (DCM_INITIAL == context->opStatus)
			                       ? 1u : (uint8_t)(context->respPendCnt + 1u);
			Dcm_DslProcessingDone(context, config, DCM_E_RESPONSE_PENDING);
			context->timerP2Server =
				config->timing->P2StarServerMax - config->timing->P2StarServerAdjust;
			context->opStatus = DCM_FORCE_RCRRP_OK;
		}
		else
		{
			if (DCM_INITIAL == context->opStatus)
			{
				context->respPendCnt = 0u;
				/* @SWS_Dcm_00024：P2 计时从请求收齐开始 */
				context->timerP2Server =
					config->timing->P2ServerMax - config->timing->P2ServerAdjust;
			}
			context->opStatus = DCM_PENDING;
		}
	}
	else
	{
		if (DCM_NO_RESPONSE_PENDING == responsePending)
		{
			Dcm_DslProcessingDone(context, config, nrc);
		}
	}
}

/* ============================ [ 公共：请求主函数 ] ============================ */

void Dcm_MainFunction_Request(void)
{
	Dcm_ContextType *context = Dcm_GetContext();
	uint8_t requestReady;

	/* 只对"是否可处理"做一致快照；请求处理期间 rxBufferState 保持 FULL，
	 * ISR 的接收回调不会改写它（StartOfReception 只受理 IDLE）。 */
	DCM_CRITICAL_ENTER();
	requestReady = ((DCM_BUFFER_FULL == context->rxBufferState) &&
	                (DCM_BUFFER_IDLE == context->txBufferState)) ? 1u : 0u;
	DCM_CRITICAL_EXIT();

	if (0u != requestReady)
	{
		Dcm_DsdHandleRequest(context, Dcm_GetConfig());
	}
}
