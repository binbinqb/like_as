/**
 * @file    Dcm_Dsp.c
 * @brief   UDS 服务实现（本项目裁剪后的服务集）
 *
 * @details 启用服务：
 *          | SID | 服务 | 使用方 |
 *          |---|---|---|
 *          | 0x10 | DiagnosticSessionControl | App/Boot |
 *          | 0x11 | ECUReset | App/Boot |
 *          | 0x14 | ClearDiagnosticInformation | App |
 *          | 0x19 | ReadDTCInformation（01/02/0A） | App |
 *          | 0x22 | ReadDataByIdentifier | App |
 *          | 0x27 | SecurityAccess | App/Boot |
 *          | 0x2E | WriteDataByIdentifier | App |
 *          | 0x31 | RoutineControl | App/Boot |
 *          | 0x34/0x36/0x37 | 下载/传数据/退出 | Boot |
 *          | 0x3E | TesterPresent | App/Boot |
 *
 *          可选框架服务（`DCM_USE_SERVICE_*` 宏控制，**默认关闭**，两份
 *          `Dcm_Cfg.h` 均未启用，A/B 两镜像行为不变）：
 *          | SID | 服务 | 外部钩子 |
 *          |---|---|---|
 *          | 0x28 | CommunicationControl | `Dcm_ComControlHook()` |
 *          | 0x2F | InputOutputControlByIdentifier | `Dcm_IoControlHook()` |
 *          | 0x85 | ControlDTCSetting | `Dcm_DtcSettingHook()` |
 *
 *          未启用服务不编译。数据来源全部通过配置表回调（DID/例程/刷写/Dem），
 *          本文件不引入平台细节。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Dcm.h"
#include "Dcm_Cfg.h"
#include "Dcm_Priv.h"
#include "Dem.h"

#include <string.h>

/* ============================ [ 内部：0x31 运行上下文 ] ============================ */

#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL

static void Dcm_DspRoutineReset(void)
{
	P2CONST(Dcm_RoutineControlConfigType, AUTOMATIC, DCM_CONST) config =
		Dcm_GetConfig()->rtCtrlConfig;
	uint16_t index;

	for (index = 0u; index < config->numOfRtCtrls; index++)
	{
		P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) routine = &config->rtCtrls[index];
		if (DCM_ROUTINE_STATE_IDLE != routine->context->state)
		{
			if (NULL != routine->StopRoutineFnc)
			{
				Dcm_NegativeResponseCodeType nrc = DCM_POS_RESP;
				uint16_t length = 0u;
				(void)routine->StopRoutineFnc(NULL, DCM_INITIAL, NULL, &length, &nrc);
			}
			routine->context->state = DCM_ROUTINE_STATE_IDLE;
		}
	}
}

static Std_ReturnType Dcm_DspRoutineStart(
	Dcm_MsgContextType *msgContext, Dcm_OpStatusType opStatus,
	P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) routine,
	Dcm_NegativeResponseCodeType *nrc)
{
	uint16_t length = (uint16_t)(msgContext->reqDataLen - 3u);
	Std_ReturnType ret;

	ret = routine->StartRoutineFnc(&msgContext->reqData[3], opStatus,
	                               &msgContext->resData[3], &length, nrc);
	if (E_OK == ret)
	{
		msgContext->resData[0] = 0x01u;
		msgContext->resData[1] = (uint8_t)(routine->id >> 8u);
		msgContext->resData[2] = (uint8_t)(routine->id & 0xFFu);
		msgContext->resDataLen = (Dcm_MsgLenType)(3u + length);
		routine->context->state = DCM_ROUTINE_STATE_STARTED;
	}
	return ret;
}

static Std_ReturnType Dcm_DspRoutineStop(
	Dcm_MsgContextType *msgContext, Dcm_OpStatusType opStatus,
	P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) routine,
	Dcm_NegativeResponseCodeType *nrc)
{
	uint16_t length = (uint16_t)(msgContext->reqDataLen - 3u);
	Std_ReturnType ret = E_NOT_OK;

	if (NULL == routine->StopRoutineFnc)
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}
	if (DCM_ROUTINE_STATE_IDLE == routine->context->state)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}

	ret = routine->StopRoutineFnc(&msgContext->reqData[3], opStatus,
	                              &msgContext->resData[3], &length, nrc);
	if (E_OK == ret)
	{
		routine->context->state = DCM_ROUTINE_STATE_IDLE;
		msgContext->resData[0] = 0x02u;
		msgContext->resData[1] = (uint8_t)(routine->id >> 8u);
		msgContext->resData[2] = (uint8_t)(routine->id & 0xFFu);
		msgContext->resDataLen = (Dcm_MsgLenType)(3u + length);
	}
	return ret;
}

static Std_ReturnType Dcm_DspRoutineResult(
	Dcm_MsgContextType *msgContext, Dcm_OpStatusType opStatus,
	P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) routine,
	Dcm_NegativeResponseCodeType *nrc)
{
	uint16_t length = (uint16_t)(msgContext->reqDataLen - 3u);
	Std_ReturnType ret = E_NOT_OK;

	if (NULL == routine->RequestResultRoutineFnc)
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}
	if (DCM_ROUTINE_STATE_IDLE == routine->context->state)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}

	ret = routine->RequestResultRoutineFnc(&msgContext->reqData[3], opStatus,
	                                       &msgContext->resData[3], &length, nrc);
	if (E_OK == ret)
	{
		msgContext->resData[0] = 0x03u;
		msgContext->resData[1] = (uint8_t)(routine->id >> 8u);
		msgContext->resData[2] = (uint8_t)(routine->id & 0xFFu);
		msgContext->resDataLen = (Dcm_MsgLenType)(3u + length);
	}
	return ret;
}

#endif /* DCM_USE_SERVICE_ROUTINE_CONTROL */

/* ============================ [ 0x10 会话控制 ] ============================ */

Std_ReturnType Dcm_DspSessionControl(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	P2CONST(Dcm_SessionControlConfigType, AUTOMATIC, DCM_CONST) sessionConfig =
		(P2CONST(Dcm_SessionControlConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	Dcm_SesCtrlType session = msgContext->reqData[0];
	Std_ReturnType ret = E_NOT_OK;
	uint16_t index;
	uint16_t p2Ms;

	if (1u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	for (index = 0u; index < sessionConfig->numOfSesCtrls; index++)
	{
		if (session == sessionConfig->sesCtrls[index])
		{
			ret = E_OK;
			break;
		}
	}
	if (E_OK != ret)
	{
		/* @SWS_Dcm_00307：未配置的会话 → NRC 0x12 */
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	/* 会话切换许可（配置保证非空） */
	ret = sessionConfig->GetSesChgPermissionFnc(context->currentSession, session, nrc);
	if (E_OK != ret)
	{
		if (DCM_E_RESPONSE_PENDING == *nrc)
		{
			return DCM_E_PENDING;
		}
		return ret;
	}

	Dcm_SessionChangeIndication(context->currentSession, session, FALSE);
	Dcm_DslInit();
	context->currentSession = session;
	/* 会话切换后停止运行中的例程（回调在 Dcm 上下文外执行）。 */
	Dcm_DspInit();

	/* 正响应：会话号 + P2/P2*（毫秒，P2* 单位 10 ms） */
	p2Ms = (uint16_t)(config->timing->P2ServerMax * DCM_MAIN_FUNCTION_PERIOD);
	msgContext->resData[0] = session;
	msgContext->resData[1] = (uint8_t)(p2Ms >> 8u);
	msgContext->resData[2] = (uint8_t)(p2Ms & 0xFFu);
	p2Ms = (uint16_t)((config->timing->P2StarServerMax * DCM_MAIN_FUNCTION_PERIOD) / 10u);
	msgContext->resData[3] = (uint8_t)(p2Ms >> 8u);
	msgContext->resData[4] = (uint8_t)(p2Ms & 0xFFu);
	msgContext->resDataLen = 5u;
	context->timerS3Server = config->timing->S3Server;
	return E_OK;
}

/* ============================ [ 0x27 安全访问 ] ============================ */

#ifdef DCM_USE_SERVICE_SECURITY_ACCESS

Std_ReturnType Dcm_DspSecurityAccess(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_SecurityAccessConfigType, AUTOMATIC, DCM_CONST) securityConfig =
		(P2CONST(Dcm_SecurityAccessConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) levelConfig = NULL;
	Dcm_SecLevelType level;
	uint16_t index;
	Std_ReturnType ret = E_NOT_OK;

	if (0u == msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	level = (Dcm_SecLevelType)((msgContext->reqData[0] + 1u) / 2u);
	for (index = 0u; index < securityConfig->numOfSesLevels; index++)
	{
		if (securityConfig->secLevelConfig[index].secLevel == level)
		{
			levelConfig = &securityConfig->secLevelConfig[index];
			break;
		}
	}
	if (NULL == levelConfig)
	{
		/* @SWS_Dcm_00321 */
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	if (0u != (msgContext->reqData[0] & 0x01u))
	{
		/* requestSeed：只允许 1 字节 */
		if (1u != msgContext->reqDataLen)
		{
			*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
			return E_NOT_OK;
		}
	}
	else
	{
		/* sendKey：1 + keySize */
		if ((1u + levelConfig->keySize) != msgContext->reqDataLen)
		{
			*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
			return E_NOT_OK;
		}
	}

	if (E_OK != Dcm_DslIsSessionSupported(context->currentSession, levelConfig->sessionMask))
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED_IN_ACTIVE_SESSION;
		return E_NOT_OK;
	}

	/* @SWS_Dcm_01350：延时未到期时请求种子 → NRC 0x37 */
	if (context->securityDelayTimer > 0u)
	{
		*nrc = DCM_E_REQUIRED_TIME_DELAY_NOT_EXPIRED;
		return E_NOT_OK;
	}

	if (0u != (msgContext->reqData[0] & 0x01u))
	{
		ret = Dcm_DslSecurityAccessRequestSeed(msgContext, levelConfig, nrc);
	}
	else
	{
		ret = Dcm_DslSecurityAccessCompareKey(msgContext, levelConfig, nrc);
	}

	return ret;
}

#endif /* DCM_USE_SERVICE_SECURITY_ACCESS */

/* ============================ [ 0x31 例程控制 ] ============================ */

#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL

Std_ReturnType Dcm_DspRoutineControl(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_RoutineControlConfigType, AUTOMATIC, DCM_CONST) routineConfig =
		(P2CONST(Dcm_RoutineControlConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) routine = NULL;
	uint16_t id;
	uint16_t index;
	Std_ReturnType ret;

	if (msgContext->reqDataLen < 3u)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	id = (uint16_t)(((uint16_t)msgContext->reqData[1] << 8u) | msgContext->reqData[2]);
	for (index = 0u; index < routineConfig->numOfRtCtrls; index++)
	{
		if (routineConfig->rtCtrls[index].id == id)
		{
			routine = &routineConfig->rtCtrls[index];
			break;
		}
	}
	if (NULL == routine)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	ret = Dcm_DslServiceDIDSesSecPhyFuncCheck(context, &routine->SesSecAccess, nrc);
	if (E_OK != ret)
	{
		return ret;
	}

	switch (msgContext->reqData[0])
	{
		case 0x01u:
			ret = Dcm_DspRoutineStart(msgContext, context->opStatus, routine, nrc);
			break;
		case 0x02u:
			ret = Dcm_DspRoutineStop(msgContext, context->opStatus, routine, nrc);
			break;
		case 0x03u:
			ret = Dcm_DspRoutineResult(msgContext, context->opStatus, routine, nrc);
			break;
		default:
			*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
			ret = E_NOT_OK;
			break;
	}
	return ret;
}

#endif /* DCM_USE_SERVICE_ROUTINE_CONTROL */

/* ============================ [ 0x34 / 0x36 / 0x37 刷写传输 ] ============================ */

Std_ReturnType Dcm_DspRequestDownload(Dcm_MsgContextType *msgContext,
                                      Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config = Dcm_GetConfig();
	P2CONST(Dcm_RequestDownloadConfigType, AUTOMATIC, DCM_CONST) downloadConfig =
		(P2CONST(Dcm_RequestDownloadConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	uint8_t dataFormat;
	uint8_t sizeLen;
	uint8_t addressLen;
	uint32_t memoryAddress = 0u;
	uint32_t memorySize = 0u;
	/* @SWS_Dcm_01420：初值 = Dcm 接收缓冲大小 */
	uint32_t blockLength = config->rxBufferSize;
	uint16_t index;
	Std_ReturnType ret = E_NOT_OK;

	if (msgContext->reqDataLen <= 3u)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	dataFormat = msgContext->reqData[0];
	sizeLen = (uint8_t)((msgContext->reqData[1] >> 4u) & 0x0Fu);
	addressLen = (uint8_t)(msgContext->reqData[1] & 0x0Fu);
	if ((sizeLen < 1u) || (sizeLen > 4u) || (addressLen < 1u) || (addressLen > 4u))
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}
	if ((2u + addressLen + sizeLen) != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	for (index = 0u; index < addressLen; index++)
	{
		memoryAddress = (memoryAddress << 8u) + msgContext->reqData[2u + index];
	}
	for (index = 0u; index < sizeLen; index++)
	{
		memorySize = (memorySize << 8u) + msgContext->reqData[2u + addressLen + index];
	}

	if (DCM_UDT_IDLE_STATE != context->UDTData.state)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}

	/* @SWS_Dcm_91070：MemoryIdentifier 固定 0 */
	ret = downloadConfig->ProcessRequestDownloadFnc(context->opStatus, dataFormat, 0u,
	                                                memoryAddress, memorySize, &blockLength, nrc);
	if (E_OK != ret)
	{
		return ret;
	}

	if ((blockLength > 0xFFFFu) && (sizeLen <= 2u))
	{
		sizeLen = 4u;
	}
	msgContext->resData[0] = (uint8_t)(sizeLen << 4u);
	for (index = 0u; index < sizeLen; index++)
	{
		msgContext->resData[sizeLen - index] = (uint8_t)((blockLength >> (8u * index)) & 0xFFu);
	}
	msgContext->resDataLen = 1u + sizeLen;
	context->UDTData.state = DCM_UDT_DOWNLOAD_STATE;
	context->UDTData.memoryAddress = memoryAddress;
	context->UDTData.memorySize = memorySize;
	context->UDTData.offset = 0u;
	context->UDTData.blockSequenceCounter = 1u;
	return E_OK;
}

Std_ReturnType Dcm_DspTransferData(Dcm_MsgContextType *msgContext,
                                   Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_TransferDataConfigType, AUTOMATIC, DCM_CONST) transferConfig =
		(P2CONST(Dcm_TransferDataConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	uint32_t memoryAddress;
	uint32_t memorySize;
	Dcm_ReturnWriteMemoryType writeResult;

	if (msgContext->reqDataLen < 1u)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	if (DCM_UDT_IDLE_STATE == context->UDTData.state)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}
	if (context->UDTData.blockSequenceCounter != msgContext->reqData[0])
	{
		*nrc = DCM_E_WRONG_BLOCK_SEQUENCE_COUNTER;
		return E_NOT_OK;
	}
	if (DCM_UDT_DOWNLOAD_STATE != context->UDTData.state)
	{
		*nrc = DCM_E_CONDITIONS_NOT_CORRECT;   /* 本工程不做上传方向 */
		return E_NOT_OK;
	}
	if (NULL == transferConfig->WriteFnc)
	{
		*nrc = DCM_E_CONDITIONS_NOT_CORRECT;
		return E_NOT_OK;
	}

	memoryAddress = context->UDTData.memoryAddress + context->UDTData.offset;
	memorySize = context->UDTData.memorySize - context->UDTData.offset;
	if (memorySize < (msgContext->reqDataLen - 1u))
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	memorySize = msgContext->reqDataLen - 1u;

	writeResult = transferConfig->WriteFnc(context->opStatus, 0u, memoryAddress, memorySize,
	                                       &msgContext->reqData[1], nrc);
	if (DCM_WRITE_PENDING == writeResult)
	{
		*nrc = DCM_E_RESPONSE_PENDING;
		return E_NOT_OK;
	}
	if (DCM_WRITE_FORCE_RCRRP == writeResult)
	{
		return DCM_E_FORCE_RCRRP;
	}
	if (DCM_WRITE_OK != writeResult)
	{
		if (DCM_POS_RESP == *nrc)
		{
			*nrc = DCM_E_GENERAL_PROGRAMMING_FAILURE;
		}
		return E_NOT_OK;
	}

	context->UDTData.offset += memorySize;
	msgContext->resData[0] = context->UDTData.blockSequenceCounter;
	msgContext->resDataLen = 1u;
	context->UDTData.blockSequenceCounter++;
	return E_OK;
}

Std_ReturnType Dcm_DspRequestTransferExit(Dcm_MsgContextType *msgContext,
                                          Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_TransferExitConfigType, AUTOMATIC, DCM_CONST) exitConfig =
		(P2CONST(Dcm_TransferExitConfigType, AUTOMATIC, DCM_CONST))context->curService->config;

	if (0u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	if (DCM_UDT_IDLE_STATE == context->UDTData.state)
	{
		*nrc = DCM_E_REQUEST_SEQUENCE_ERROR;
		return E_NOT_OK;
	}

	if (E_OK != exitConfig->TransferExitFnc(context->opStatus, nrc))
	{
		return E_NOT_OK;
	}

	context->UDTData.state = DCM_UDT_IDLE_STATE;
	context->UDTData.blockSequenceCounter = 0u;
	context->UDTData.memoryAddress = 0u;
	context->UDTData.memorySize = 0u;
	context->UDTData.offset = 0u;
	return E_OK;
}

/* ============================ [ 0x11 ECU 复位 ] ============================ */

#ifdef DCM_USE_SERVICE_ECU_RESET

Std_ReturnType Dcm_DspEcuReset(Dcm_MsgContextType *msgContext,
                               Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_EcuResetConfigType, AUTOMATIC, DCM_CONST) resetConfig =
		(P2CONST(Dcm_EcuResetConfigType, AUTOMATIC, DCM_CONST))context->curService->config;

	if (1u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	if ((0x01u != msgContext->reqData[0]) && (0x03u != msgContext->reqData[0]))
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	context->resetType = msgContext->reqData[0];
	msgContext->resData[0] = context->resetType;
	msgContext->resDataLen = 1u;

	if (E_OK != resetConfig->GetEcuResetPermissionFnc(context->opStatus, nrc))
	{
		context->timer2Reset = 0u;
		return E_NOT_OK;
	}

	/* 正响应先发出去，延时后再复位 */
	context->timer2Reset = (0u == resetConfig->delay) ? 1u : resetConfig->delay;
	return E_OK;
}

#endif /* DCM_USE_SERVICE_ECU_RESET */

/* ============================ [ 0x22 读 DID ] ============================ */

#ifdef DCM_USE_SERVICE_READ_DATA_BY_IDENTIFIER

Std_ReturnType Dcm_DspReadDataByIdentifier(Dcm_MsgContextType *msgContext,
                                           Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ReadDIDConfigType, AUTOMATIC, DCM_CONST) didConfig =
		(P2CONST(Dcm_ReadDIDConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	P2CONST(Dcm_ReadDIDType, AUTOMATIC, DCM_CONST) did = NULL;
	Dcm_MsgLenType totalLength = 0u;
	uint16_t id;
	uint16_t didLength;
	uint16_t count;
	uint16_t index;
	uint16_t scan;
	Std_ReturnType ret = E_OK;

	if ((msgContext->reqDataLen < 2u) || (0u != (msgContext->reqDataLen & 0x01u)))
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	count = (uint16_t)(msgContext->reqDataLen >> 1u);

	/* 第一遍：查 DID、算总长度、做访问检查 */
	for (index = 0u; (index < count) && (E_OK == ret) && (DCM_INITIAL == context->opStatus); index++)
	{
		id = (uint16_t)(((uint16_t)msgContext->reqData[2u * index] << 8u) |
		                msgContext->reqData[(2u * index) + 1u]);
		did = NULL;
		for (scan = 0u; scan < didConfig->numOfDIDs; scan++)
		{
			if (didConfig->DIDs[scan].rDID->id == id)
			{
				did = &didConfig->DIDs[scan];
				break;
			}
		}
		if (NULL == did)
		{
			*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
			ret = E_NOT_OK;
		}
		else
		{
			totalLength += (Dcm_MsgLenType)did->rDID->length + 2u;
			ret = Dcm_DslServiceDIDSesSecPhyFuncCheck(context, &did->rDID->SesSecAccess, nrc);
		}
	}

	if ((E_OK == ret) && (totalLength > msgContext->resMaxDataLen))
	{
		*nrc = DCM_E_RESPONSE_TOO_LONG;
		return E_NOT_OK;
	}

	/* 第二遍：逐 DID 调读回调并拼响应 */
	totalLength = 0u;
	for (index = 0u; (index < count) && (E_OK == ret); index++)
	{
		id = (uint16_t)(((uint16_t)msgContext->reqData[2u * index] << 8u) |
		                msgContext->reqData[(2u * index) + 1u]);
		did = NULL;
		for (scan = 0u; scan < didConfig->numOfDIDs; scan++)
		{
			if (didConfig->DIDs[scan].rDID->id == id)
			{
				did = &didConfig->DIDs[scan];
				break;
			}
		}
		if (NULL == did)
		{
			*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
			ret = E_NOT_OK;
			break;
		}

		didLength = did->rDID->length;
		msgContext->resData[totalLength] = (uint8_t)(id >> 8u);
		msgContext->resData[totalLength + 1u] = (uint8_t)(id & 0xFFu);

		if ((DCM_INITIAL == context->opStatus) || (DCM_CANCEL == context->opStatus) ||
		    (DCM_PENDING == did->context->opStatus))
		{
			did->context->opStatus = DCM_CANCEL;
			ret = did->rDID->readDIdFnc(context->opStatus,
			                            &msgContext->resData[totalLength + 2u],
			                            didLength, nrc);
			if ((DCM_E_PENDING == ret) || (DCM_E_FORCE_RCRRP == ret))
			{
				boolean force = (DCM_E_FORCE_RCRRP == ret);
				ret = E_OK;
				*nrc = DCM_E_RESPONSE_PENDING;
				did->context->opStatus = DCM_PENDING;
				if (force)
				{
					/* 强制 0x78：本 DID 下一拍继续 */
					return DCM_E_FORCE_RCRRP;
				}
			}
		}
		totalLength += (Dcm_MsgLenType)didLength + 2u;
	}

	msgContext->resDataLen = totalLength;
	return ret;
}

#endif /* DCM_USE_SERVICE_READ_DATA_BY_IDENTIFIER */

/* ============================ [ 0x2E 写 DID ] ============================ */

#ifdef DCM_USE_SERVICE_WRITE_DATA_BY_IDENTIFIER

Std_ReturnType Dcm_DspWriteDataByIdentifier(Dcm_MsgContextType *msgContext,
                                            Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_WriteDIDConfigType, AUTOMATIC, DCM_CONST) didConfig =
		(P2CONST(Dcm_WriteDIDConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	P2CONST(Dcm_WriteDIDType, AUTOMATIC, DCM_CONST) did = NULL;
	uint16_t id;
	uint16_t index;

	if (msgContext->reqDataLen <= 2u)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	id = (uint16_t)(((uint16_t)msgContext->reqData[0] << 8u) | msgContext->reqData[1]);
	for (index = 0u; index < didConfig->numOfDIDs; index++)
	{
		if (didConfig->DIDs[index].id == id)
		{
			did = &didConfig->DIDs[index];
			break;
		}
	}
	if (NULL == did)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	if (E_OK != Dcm_DslServiceDIDSesSecPhyFuncCheck(context, &did->SesSecAccess, nrc))
	{
		return E_NOT_OK;
	}
	if (((Dcm_MsgLenType)did->length + 2u) != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	msgContext->resData[0] = (uint8_t)(id >> 8u);
	msgContext->resData[1] = (uint8_t)(id & 0xFFu);
	msgContext->resDataLen = 2u;
	return did->writeDIdFnc(context->opStatus, &msgContext->reqData[2], did->length, nrc);
}

#endif /* DCM_USE_SERVICE_WRITE_DATA_BY_IDENTIFIER */

/* ============================ [ 0x3E TesterPresent ] ============================ */

#ifdef DCM_USE_SERVICE_TESTER_PRESENT

Std_ReturnType Dcm_DspTesterPresent(Dcm_MsgContextType *msgContext,
                                    Dcm_NegativeResponseCodeType *nrc)
{
	if (1u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	if (0x00u != msgContext->reqData[0])
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}
	msgContext->resData[0] = 0x00u;
	msgContext->resDataLen = 1u;
	return E_OK;
}

#endif /* DCM_USE_SERVICE_TESTER_PRESENT */

/* ============================ [ 0x28 通信控制（宏默认关闭） ] ============================ */

#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL

/**
 * @brief 0x28 CommunicationControl：协议校验 + 模式记录 + 项目钩子
 *
 * @details 校验顺序与 CVA 行为一致：长度 0x13 → 默认会话 0x22 → 非法子功能
 *          0x12 → 非法 communicationType 0x31。Dcm 不直连 Com/ComM：模式
 *          （子功能 + communicationType）记入运行上下文后交给项目钩子。
 */
Std_ReturnType Dcm_DspCommunicationControl(Dcm_MsgContextType *msgContext,
                                           Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	uint8_t subFunction;
	uint8_t communicationType;
	Dcm_ComCtrlModeType mode;

	if (2u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	subFunction = msgContext->reqData[0];        /* 抑制位已由 DSD 去掉 */
	communicationType = msgContext->reqData[1];

	/* 0x28 只在非默认会话可用（CVA 行为：NRC 0x22，不是 0x7F） */
	if (DCM_DEFAULT_SESSION == context->currentSession)
	{
		*nrc = DCM_E_CONDITIONS_NOT_CORRECT;
		return E_NOT_OK;
	}
	/* 支持的子功能：0x00 enableRxAndTx … 0x03 disableRxAndTx */
	if (subFunction > 0x03u)
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}
	/* 支持的 communicationType：0x01 normal / 0x02 NM / 0x03 normal+NM */
	if ((communicationType < 0x01u) || (communicationType > 0x03u))
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	mode.controlType = subFunction;
	mode.communicationType = communicationType;
	context->comControlMode = mode;
	context->comControlActive = TRUE;
	Dcm_ComControlHook(mode);

	msgContext->resData[0] = subFunction;   /* 正响应 68 <sub> */
	msgContext->resDataLen = 1u;
	return E_OK;
}

#endif /* DCM_USE_SERVICE_COMMUNICATION_CONTROL */

/* ============================ [ 0x2F IO 控制（宏默认关闭） ] ============================ */

#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL

/**
 * @brief 0x2F 框架内置单 DID 表（单 DID、无 control enable mask，CVA 参考）
 * @note  宏启用时项目按实际 IO 控制 DID 修改本表；`stateSize` 是
 *        shortAdjustment 控制状态（controlOptionRecord）的字节数。
 */
static const Dcm_IoControlDidType s_ioControlDids[] = {
	{
		DCM_IO_CONTROL_DID,                                  /* did */
		DCM_IO_CONTROL_STATE_SIZE,                           /* stateSize */
		{
			DCM_EXTDS_MASK,                                  /* sessionMask：仅扩展会话 */
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
			0xFFu,                                           /* securityMask：任意等级 */
#endif
			DCM_MISC_PHYSICAL,                               /* miscMask：仅物理寻址 */
		},
	},
};

/**
 * @brief 0x2F InputOutputControlByIdentifier：DID 查找 + 访问检查 + 项目钩子
 *
 * @details 支持的 controlType：0x00 returnControlToECU（无控制状态）、
 *          0x03 shortAdjustment（带 `stateSize` 字节控制状态）。不做
 *          control enable mask（请求布局：DID + ioCtrlParam + controlOptionRecord）。
 *          正响应回显 DID + ioCtrlParam + 控制状态。
 */
Std_ReturnType Dcm_DspInputOutputControl(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_IoControlDidType, AUTOMATIC, DCM_CONST) didConfig = NULL;
	Dcm_IoControlType controlType;
	uint16_t did;
	uint16_t index;
	uint16_t stateLength;
	Std_ReturnType ret;

	if (msgContext->reqDataLen < 3u)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	did = (uint16_t)(((uint16_t)msgContext->reqData[0] << 8u) | msgContext->reqData[1]);
	controlType = (Dcm_IoControlType)msgContext->reqData[2];
	for (index = 0u; index < ARRAY_SIZE(s_ioControlDids); index++)
	{
		if (s_ioControlDids[index].did == did)
		{
			didConfig = &s_ioControlDids[index];
			break;
		}
	}
	if (NULL == didConfig)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	if (E_OK != Dcm_DslServiceDIDSesSecPhyFuncCheck(context, &didConfig->SesSecAccess, nrc))
	{
		return E_NOT_OK;
	}

	if (DCM_IO_CONTROL_RETURN_TO_ECU == controlType)
	{
		if (3u != msgContext->reqDataLen)
		{
			*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
			return E_NOT_OK;
		}
		stateLength = 0u;
		ret = Dcm_IoControlHook(context->opStatus, controlType, did, NULL, 0u, nrc);
	}
	else if (DCM_IO_CONTROL_SHORT_ADJUSTMENT == controlType)
	{
		if (((Dcm_MsgLenType)3u + (Dcm_MsgLenType)didConfig->stateSize) !=
		    msgContext->reqDataLen)
		{
			*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
			return E_NOT_OK;
		}
		stateLength = didConfig->stateSize;
		ret = Dcm_IoControlHook(context->opStatus, controlType, did,
		                        &msgContext->reqData[3], stateLength, nrc);
	}
	else
	{
		/* 0x01 resetToDefault / 0x02 freezeCurrentState 本框架不支持 */
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	if (DCM_E_PENDING == ret)
	{
		*nrc = DCM_E_RESPONSE_PENDING;
		return E_NOT_OK;
	}
	if (DCM_E_FORCE_RCRRP == ret)
	{
		return DCM_E_FORCE_RCRRP;
	}
	if (E_OK != ret)
	{
		if (DCM_POS_RESP == *nrc)
		{
			*nrc = DCM_E_CONDITIONS_NOT_CORRECT;
		}
		return E_NOT_OK;
	}

	msgContext->resData[0] = (uint8_t)(did >> 8u);
	msgContext->resData[1] = (uint8_t)(did & 0xFFu);
	msgContext->resData[2] = msgContext->reqData[2];   /* ioCtrlParam 回显 */
	for (index = 0u; index < stateLength; index++)
	{
		msgContext->resData[3u + index] = msgContext->reqData[3u + index];
	}
	msgContext->resDataLen = (Dcm_MsgLenType)(3u + stateLength);
	return E_OK;
}

#endif /* DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL */

/* ============================ [ 0x85 DTC 记录开关（宏默认关闭） ] ============================ */

#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING

/**
 * @brief 0x85 ControlDTCSetting：子功能 01/02 记录状态并调项目钩子
 *
 * @details 校验顺序：长度 0x13 → 默认会话 0x22 → 非法子功能 0x12。
 *          钩子由项目落到 Dem 的 DTC 记录开关；Dcm 不直接调用 Dem。
 */
Std_ReturnType Dcm_DspControlDTCSetting(Dcm_MsgContextType *msgContext,
                                        Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	uint8_t subFunction;

	if (1u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	if (DCM_DEFAULT_SESSION == context->currentSession)
	{
		*nrc = DCM_E_CONDITIONS_NOT_CORRECT;
		return E_NOT_OK;
	}

	subFunction = msgContext->reqData[0];   /* 抑制位已由 DSD 去掉 */
	if (0x01u == subFunction)
	{
		context->dtcSettingDisabled = FALSE;
		Dcm_DtcSettingHook(TRUE);
	}
	else if (0x02u == subFunction)
	{
		context->dtcSettingDisabled = TRUE;
		Dcm_DtcSettingHook(FALSE);
	}
	else
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}

	msgContext->resData[0] = subFunction;   /* 正响应 C5 <sub> */
	msgContext->resDataLen = 1u;
	return E_OK;
}

#endif /* DCM_USE_SERVICE_CONTROL_DTC_SETTING */

/* ============================ [ 0x14 清除 DTC ] ============================ */

#ifdef DCM_USE_SERVICE_CLEAR_DIAGNOSTIC_INFORMATION

Std_ReturnType Dcm_DspClearDTC(Dcm_MsgContextType *msgContext,
                               Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	uint32_t groupDTC;
	Std_ReturnType ret;

	if (3u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	groupDTC = ((uint32_t)msgContext->reqData[0] << 16u) |
	           ((uint32_t)msgContext->reqData[1] << 8u) |
	           msgContext->reqData[2];

	if (DCM_INITIAL == context->opStatus)
	{
		ret = Dem_SelectDTC(0u, groupDTC, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
		if (E_OK == ret)
		{
			ret = Dem_ClearDTC(0u);
		}
		if (E_OK != ret)
		{
			*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
			return E_NOT_OK;
		}
		*nrc = DCM_E_RESPONSE_PENDING;   /* 等 NvM 落盘 */
		return E_NOT_OK;
	}

	if (MEMIF_IDLE != NvM_GetStatus())
	{
		*nrc = DCM_E_RESPONSE_PENDING;
		return E_NOT_OK;
	}

	return E_OK;
}

#endif /* DCM_USE_SERVICE_CLEAR_DIAGNOSTIC_INFORMATION */

/* ============================ [ 0x19 读 DTC ] ============================ */

#ifdef DCM_USE_SERVICE_READ_DTC_INFORMATION

/** @brief 0x19 01：按状态掩码报告 DTC 数量 */
Std_ReturnType Dem_DspReportNumberOfDTCByStatusMask(Dcm_MsgContextType *msgContext,
                                                    Dcm_NegativeResponseCodeType *nrc)
{
	uint8_t statusMask;
	uint8_t availableMask = 0u;
	uint16_t count = 0u;
	Std_ReturnType ret;

	if (2u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	statusMask = msgContext->reqData[1];
	ret = Dem_SetDTCFilter(0u, statusMask, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY,
	                       FALSE, 0u, FALSE);
	if (E_OK == ret)
	{
		ret = Dem_GetNumberOfFilteredDTC(0u, &count);
	}
	if (E_OK == ret)
	{
		ret = Dem_GetDTCStatusAvailabilityMask(0u, &availableMask, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
	}
	if (E_OK != ret)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}

	msgContext->resData[0] = msgContext->reqData[0];
	msgContext->resData[1] = availableMask;
	msgContext->resData[2] = (uint8_t)DEM_DTC_FORMAT_UDS;
	msgContext->resData[3] = (uint8_t)(count >> 8u);
	msgContext->resData[4] = (uint8_t)(count & 0xFFu);
	msgContext->resDataLen = 5u;
	return E_OK;
}

/** @brief 0x19 02：按状态掩码报告 DTC 列表 */
Std_ReturnType Dem_DspReportDTCByStatusMask(Dcm_MsgContextType *msgContext,
                                            Dcm_NegativeResponseCodeType *nrc)
{
	uint8_t statusMask;
	uint8_t availableMask = 0u;
	uint16_t count = 0u;
	uint16_t index;
	uint32_t dtc;
	Dem_UdsStatusByteType status;
	Std_ReturnType ret;

	if (2u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	statusMask = msgContext->reqData[1];
	ret = Dem_SetDTCFilter(0u, statusMask, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY,
	                       FALSE, 0u, FALSE);
	if (E_OK == ret)
	{
		ret = Dem_GetNumberOfFilteredDTC(0u, &count);
	}
	if (E_OK == ret)
	{
		ret = Dem_GetDTCStatusAvailabilityMask(0u, &availableMask, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
	}
	if (E_OK != ret)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}
	if (((Dcm_MsgLenType)count * 4u + 2u) > msgContext->resMaxDataLen)
	{
		*nrc = DCM_E_RESPONSE_TOO_LONG;
		return E_NOT_OK;
	}

	msgContext->resData[0] = msgContext->reqData[0];
	msgContext->resData[1] = availableMask;
	for (index = 0u; (index < count) && (E_OK == ret); index++)
	{
		ret = Dem_GetNextFilteredDTC(0u, &dtc, &status);
		if (E_OK == ret)
		{
			msgContext->resData[2u + 4u * index] = (uint8_t)((dtc >> 16u) & 0xFFu);
			msgContext->resData[3u + 4u * index] = (uint8_t)((dtc >> 8u) & 0xFFu);
			msgContext->resData[4u + 4u * index] = (uint8_t)(dtc & 0xFFu);
			msgContext->resData[5u + 4u * index] = (uint8_t)status;
		}
	}
	if (E_OK != ret)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}
	msgContext->resDataLen = (Dcm_MsgLenType)count * 4u + 2u;
	return E_OK;
}

/** @brief 0x19 0A：报告所有支持的 DTC（不过滤状态） */
Std_ReturnType Dem_DspReportSupportedDTC(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc)
{
	uint16_t count = 0u;
	uint16_t index;
	uint32_t dtc;
	Dem_UdsStatusByteType status;
	uint8_t availableMask = 0u;
	Std_ReturnType ret;

	if (1u != msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}

	ret = Dem_SetDTCFilter(0u, 0u, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY, FALSE, 0u,
	                       FALSE);
	if (E_OK == ret)
	{
		ret = Dem_GetNumberOfFilteredDTC(0u, &count);
	}
	if (E_OK == ret)
	{
		ret = Dem_GetDTCStatusAvailabilityMask(0u, &availableMask, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
	}
	if (E_OK != ret)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}
	if (((Dcm_MsgLenType)count * 4u + 2u) > msgContext->resMaxDataLen)
	{
		*nrc = DCM_E_RESPONSE_TOO_LONG;
		return E_NOT_OK;
	}

	msgContext->resData[0] = msgContext->reqData[0];
	msgContext->resData[1] = availableMask;
	for (index = 0u; (index < count) && (E_OK == ret); index++)
	{
		ret = Dem_GetNextFilteredDTC(0u, &dtc, &status);
		if (E_OK == ret)
		{
			msgContext->resData[2u + 4u * index] = (uint8_t)((dtc >> 16u) & 0xFFu);
			msgContext->resData[3u + 4u * index] = (uint8_t)((dtc >> 8u) & 0xFFu);
			msgContext->resData[4u + 4u * index] = (uint8_t)(dtc & 0xFFu);
			msgContext->resData[5u + 4u * index] = (uint8_t)status;
		}
	}
	if (E_OK != ret)
	{
		*nrc = DCM_E_REQUEST_OUT_OF_RANGE;
		return E_NOT_OK;
	}
	msgContext->resDataLen = (Dcm_MsgLenType)count * 4u + 2u;
	return E_OK;
}

Std_ReturnType Dcm_DspReadDTCInformation(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc)
{
	Dcm_ContextType *context = Dcm_GetContext();
	P2CONST(Dcm_ReadDTCInfoConfigType, AUTOMATIC, DCM_CONST) config =
		(P2CONST(Dcm_ReadDTCInfoConfigType, AUTOMATIC, DCM_CONST))context->curService->config;
	P2CONST(Dcm_ReadDTCSubFunctionConfigType, AUTOMATIC, DCM_CONST) subFunction = NULL;
	uint8_t type;
	uint16_t index;

	if (0u == msgContext->reqDataLen)
	{
		*nrc = DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT;
		return E_NOT_OK;
	}
	type = msgContext->reqData[0];
	for (index = 0u; index < config->numOfSubFunctions; index++)
	{
		if (config->subFunctions[index].type == type)
		{
			subFunction = &config->subFunctions[index];
			break;
		}
	}
	if (NULL == subFunction)
	{
		*nrc = DCM_E_SUB_FUNCTION_NOT_SUPPORTED;
		return E_NOT_OK;
	}
	if (E_OK != Dcm_DslServiceSesSecPhyFuncCheck(context, &subFunction->SesSecAccess, nrc))
	{
		return E_NOT_OK;
	}
	return subFunction->subFnc(msgContext, nrc);
}

#endif /* DCM_USE_SERVICE_READ_DTC_INFORMATION */

/* ============================ [ 初始化/会话复位 ] ============================ */

void Dcm_DspInit(void)
{
#if defined(DCM_USE_SERVICE_COMMUNICATION_CONTROL) || \
	defined(DCM_USE_SERVICE_CONTROL_DTC_SETTING)
	Dcm_ContextType *context = Dcm_GetContext();
#endif

#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL
	Dcm_DspRoutineReset();
#endif

	/* 会话切换/回默认会话时恢复被 0x28/0x85 改变的项目状态
	 * （@SWS_Dcm_00860：离开支持该服务的会话时恢复通信/DTC 记录）。 */
#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
	if (TRUE == context->comControlActive)
	{
		Dcm_ComCtrlModeType mode;

		mode.controlType = 0x00u;       /* enableRxAndTx */
		mode.communicationType = 0x03u; /* normal + NM */
		context->comControlMode = mode;
		context->comControlActive = FALSE;
		Dcm_ComControlHook(mode);
	}
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
	if (TRUE == context->dtcSettingDisabled)
	{
		context->dtcSettingDisabled = FALSE;
		Dcm_DtcSettingHook(TRUE);
	}
#endif
}
