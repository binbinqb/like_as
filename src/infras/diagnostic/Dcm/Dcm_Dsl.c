/**
 * @file    Dcm_Dsl.c
 * @brief   诊断会话/安全层：会话切换、安全访问、计时器、访问掩码检查
 *
 * @details 本层不关心具体服务做什么，只回答三个问题：
 *          1. 当前会话允许这个服务吗？（sessionMask）
 *          2. 当前安全等级允许吗？（securityMask）
 *          3. 物理/功能寻址允许吗？（miscMask）
 *          另外负责 P2 / P2* / S3 计时与响应收尾（`Dcm_DslProcessingDone`）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dcm_Priv.h"
#include "NvM.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 内部：会话号 → 掩码 ] ============================ */

/**
 * @brief 会话号映射为位图
 * @note  规则：`1 << (会话号 - 1)`；0 或超范围返回 0。
 */
static uint8_t Dcm_DslSessionMask(Dcm_SesCtrlType session)
{
	if ((session >= DCM_DEFAULT_SESSION) && (session <= DCM_SAFETY_SYSTEM_DIAGNOSTIC_SESSION))
	{
		return (uint8_t)(1u << (session - 1u));
	}
	return 0u;
}

/* ============================ [ 内部：初始化 ] ============================ */

void Dcm_DslInit(void)
{
	Dcm_ContextType *context = Dcm_GetContext();

	context->currentSession = DCM_DEFAULT_SESSION;
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	context->currentLevel = DCM_SEC_LEV_LOCKED;
	context->requestLevel = DCM_SEC_LEV_LOCKED;
#endif
	context->timerS3Server = 0u;
	context->timerP2Server = 0u;
	context->opStatus = DCM_INITIAL;
#ifdef DCM_USE_SERVICE_ECU_RESET
	context->resetType = 0u;
	context->timer2Reset = 0u;
#endif
}

/* ============================ [ 内部：响应收尾 ] ============================ */

void Dcm_DslProcessingDone(Dcm_ContextType *context,
                           P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config,
                           Dcm_NegativeResponseCodeType nrc)
{
	if (DCM_POS_RESP == nrc)
	{
		/* 正响应：tx[0] = SID | 0x40 */
		context->rxBufferState = DCM_BUFFER_IDLE;
		if (DCM_SUPRESS_POSITIVE_RESPONCE == context->msgContext.msgAddInfo.suppressPosResponse)
		{
			context->txBufferState = DCM_BUFFER_IDLE;
		}
		else
		{
			config->txBuffer[0] = (uint8_t)(config->rxBuffer[0] | SID_RESPONSE_BIT);
			context->TxTpSduLength = context->msgContext.resDataLen + 1u;
			context->txBufferState = DCM_BUFFER_FULL;
		}
		context->opStatus = DCM_INITIAL;
		context->timerP2Server = 0u;
	}
	else if ((DCM_FUNCTIONAL_REQUEST == context->msgContext.msgAddInfo.reqType) &&
	         ((DCM_E_SERVICE_NOT_SUPPORTED == nrc) ||
	          (DCM_E_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION == nrc) ||
	          (DCM_E_SUB_FUNCTION_NOT_SUPPORTED == nrc) ||
	          (DCM_E_SUB_FUNCTION_NOT_SUPPORTED_IN_ACTIVE_SESSION == nrc) ||
	          (DCM_E_REQUEST_OUT_OF_RANGE == nrc)))
	{
		/* 功能寻址下这几类 NRC 不响应（SWS 要求） */
		context->rxBufferState = DCM_BUFFER_IDLE;
	}
	else if (DCM_E_RESPONSE_PENDING == nrc)
	{
		context->opStatus = DCM_PENDING;
		context->responsePending = DCM_RESPONSE_PENDING;
	}
	else
	{
		config->txBuffer[0] = SID_NEGATIVE_RESPONSE;
		config->txBuffer[1] = config->rxBuffer[0];
		config->txBuffer[2] = (uint8_t)nrc;
		context->TxTpSduLength = 3u;
		context->txBufferState = DCM_BUFFER_FULL;
		context->rxBufferState = DCM_BUFFER_IDLE;
		context->opStatus = DCM_INITIAL;
		context->timerP2Server = 0u;
	}

	/* 只要发过响应就重开 S3 */
	context->timerS3Server = config->timing->S3Server;
}

/* ============================ [ 内部：访问检查 ] ============================ */

Std_ReturnType Dcm_DslIsSessionSupported(Dcm_SesCtrlType sesCtrl, uint8_t sesMask)
{
	uint8_t mask = Dcm_DslSessionMask(sesCtrl);

	return ((0u != mask) && (0u != (sesMask & mask))) ? E_OK : E_NOT_OK;
}

Std_ReturnType Dcm_DslServiceSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) access,
	Dcm_NegativeResponseCodeType *nrc)
{
	Std_ReturnType ret;

	ret = Dcm_DslIsSessionSupported(context->currentSession, access->sessionMask);
	if (E_OK != ret)
	{
		*nrc = DCM_E_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION;
		return E_NOT_OK;
	}

#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	if (0u == (access->securityMask & (uint8_t)(1u << context->currentLevel)))
	{
		*nrc = DCM_E_SECUTITY_ACCESS_DENIED;
		return E_NOT_OK;
	}
#endif

	if (0u == (access->miscMask & (uint8_t)(1u << context->msgContext.msgAddInfo.reqType)))
	{
		*nrc = DCM_E_SERVICE_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	return E_OK;
}

Std_ReturnType Dcm_DslServiceSubFuncSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) access,
	Dcm_NegativeResponseCodeType *nrc)
{
	if (E_OK != Dcm_DslServiceSesSecPhyFuncCheck(context, access, nrc))
	{
		if (DCM_E_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION == *nrc)
		{
			*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED_IN_ACTIVE_SESSION;
		}
		return E_NOT_OK;
	}
	return E_OK;
}

Std_ReturnType Dcm_DslServiceDIDSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) access,
	Dcm_NegativeResponseCodeType *nrc)
{
	if (E_OK != Dcm_DslServiceSesSecPhyFuncCheck(context, access, nrc))
	{
		if ((DCM_E_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION == *nrc) ||
		    (DCM_E_SERVICE_NOT_SUPPORTED == *nrc))
		{
			*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		}
		return E_NOT_OK;
	}
	return E_OK;
}

/* ============================ [ 公共：会话/安全查询与设置 ] ============================ */

Std_ReturnType Dcm_GetSecurityLevel(Dcm_SecLevelType *secLevel)
{
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	*secLevel = Dcm_GetContext()->currentLevel;
#else
	*secLevel = DCM_SEC_LEV_LOCKED;
#endif
	return E_OK;
}

Std_ReturnType Dcm_SetSecurityLevel(Dcm_SecLevelType secLevel)
{
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	Dcm_GetContext()->currentLevel = secLevel;
	return E_OK;
#else
	(void)secLevel;
	return E_NOT_OK;
#endif
}

Std_ReturnType Dcm_GetSesCtrlType(Dcm_SesCtrlType *sesCtrlType)
{
	*sesCtrlType = Dcm_GetContext()->currentSession;
	return E_OK;
}

Std_ReturnType Dcm_SetSesCtrlType(Dcm_SesCtrlType sesCtrlType)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();

	if (0u != Dcm_DslSessionMask(sesCtrlType))
	{
		(void)memset(context, 0, sizeof(Dcm_ContextType));
		context->rxBufferState = DCM_BUFFER_IDLE;
		context->txBufferState = DCM_BUFFER_IDLE;
		context->curPduId = DCM_INVALID_PDU_ID;
		Dcm_DslInit();
		context->currentSession = sesCtrlType;
		if (DCM_DEFAULT_SESSION != sesCtrlType)
		{
			context->timerS3Server = config->timing->S3Server;
		}
		return E_OK;
	}
	return E_NOT_OK;
}

Std_ReturnType Dcm_ResetToDefaultSession(void)
{
	return Dcm_SetSesCtrlType(DCM_DEFAULT_SESSION);
}

/* ============================ [ 周期：计时器 ] ============================ */

void Dcm_DslMainFunction(void)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	Dcm_NegativeResponseCodeType nrc;

	if (context->timerP2Server > 0u)
	{
		context->timerP2Server--;
		if (0u == context->timerP2Server)
		{
			if (context->respPendCnt < config->dslDisgResp->MaxNumRespPend)
			{
				Dcm_DslProcessingDone(context, config, DCM_E_RESPONSE_PENDING);
				context->respPendCnt++;
				context->timerP2Server =
					config->timing->P2StarServerMax - config->timing->P2StarServerAdjust;
			}
			else
			{
				/* @SWS_Dcm_00120：不再发 0x78，通知服务取消并以 0x10 结束 */
				context->opStatus = DCM_CANCEL;
				if (NULL != context->curService)
				{
					nrc = DCM_POS_RESP;
					(void)context->curService->dspServiceFnc(&context->msgContext, &nrc);
				}
				Dcm_DslProcessingDone(context, config, DCM_E_GENERAL_REJECT);
			}
		}
	}

	if (context->timerS3Server > 0u)
	{
		context->timerS3Server--;
		if (0u == context->timerS3Server)
		{
			Dcm_SessionChangeIndication(context->currentSession, DCM_DEFAULT_SESSION, TRUE);
			(void)memset(context, 0, sizeof(Dcm_ContextType));
			context->rxBufferState = DCM_BUFFER_IDLE;
			context->txBufferState = DCM_BUFFER_IDLE;
			context->curPduId = DCM_INVALID_PDU_ID;
			Dcm_DslInit();
			Dcm_DspInit();
		}
	}

#ifdef DCM_USE_SERVICE_ECU_RESET
	if (context->timer2Reset > 0u)
	{
		context->timer2Reset--;
		if (0u == context->timer2Reset)
		{
			Dcm_PerformReset(context->resetType);
		}
	}
#endif

#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	if (context->securityDelayTimer > 0u)
	{
		context->securityDelayTimer--;
	}
#endif
}

/* ============================ [ 0x27：种子 / 密钥 ] ============================ */

#ifdef DCM_USE_SERVICE_SECURITY_ACCESS

Std_ReturnType Dcm_DslSecurityAccessRequestSeed(
	Dcm_MsgContextType *msgContext,
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) secLevelConfig,
	Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	Std_ReturnType ret;

	if (secLevelConfig->secLevel == context->currentLevel)
	{
		/* @SWS_Dcm_00323：已解锁返回全 0 种子 */
		(void)memset(&msgContext->resData[1], 0, secLevelConfig->seedSize);
		ret = E_OK;
	}
	else
	{
		ret = secLevelConfig->GetSeedFnc(&msgContext->resData[1], nrc);
	}

	if (E_OK != ret)
	{
		return ret;
	}

	msgContext->resData[0] = msgContext->reqData[0];
	msgContext->resDataLen = 1u + secLevelConfig->seedSize;
	context->requestLevel = secLevelConfig->secLevel;
	return E_OK;
}

Std_ReturnType Dcm_DslSecurityAccessCompareKey(
	Dcm_MsgContextType *msgContext,
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) secLevelConfig,
	Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	Std_ReturnType ret;

	if (context->requestLevel != secLevelConfig->secLevel)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}

	context->requestLevel = DCM_SEC_LEV_LOCKED;
	ret = secLevelConfig->CompareKeyFnc(&msgContext->reqData[1], nrc);
	if (E_OK == ret)
	{
		msgContext->resData[0] = msgContext->reqData[0];
		msgContext->resDataLen = 1u;
		context->currentLevel = secLevelConfig->secLevel;
		if (0u != Dcm_NvmSecurityAccess_Ram.AttemptCounter)
		{
			Dcm_NvmSecurityAccess_Ram.AttemptCounter = 0u;
#ifdef USE_NVM
			(void)NvM_WriteBlock(config->SecurityNvMBlkId, NULL);
#endif
		}
	}
	else
	{
		if (DCM_POS_RESP == *nrc)
		{
			*nrc = DCM_E_INVALID_KEY;
		}
		if (DCM_E_INVALID_KEY == *nrc)
		{
			if (Dcm_NvmSecurityAccess_Ram.AttemptCounter < config->SecurityNumAttDelay)
			{
				Dcm_NvmSecurityAccess_Ram.AttemptCounter++;
#ifdef USE_NVM
				(void)NvM_WriteBlock(config->SecurityNvMBlkId, NULL);
#endif
			}
			if (Dcm_NvmSecurityAccess_Ram.AttemptCounter >= config->SecurityNumAttDelay)
			{
				context->securityDelayTimer = config->SecurityDelayTime;
				*nrc = DCM_E_EXCEED_NUMBER_OF_ATTEMPTS;
			}
		}
	}

	return ret;
}

#endif /* DCM_USE_SERVICE_SECURITY_ACCESS */
