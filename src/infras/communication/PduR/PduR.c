/**
 * @file    PduR.c
 * @brief   PDU Router 路由引擎（SWS_PduR 子集）
 *
 * @details 路由表是静态的：`pathId` 直接索引 `RoutingPaths[]`。
 *          五类动作各自只做"查表 → 调回调"：
 *
 *          | 动作 | 用哪个端点 | 说明 |
 *          |------|-----------|------|
 *          | 接收指示 / 开始接收 / 拷贝接收数据 / TP 接收完成 | Dest | 往下游走 |
 *          | 发送 / TP 发送 / 拷贝发送数据 | Dest（CopyTxData 用 Src） | 往下游走 |
 *          | 发送确认 | **Src** | 确认永远往上游走 |
 *
 *          @note 网关缓冲、多播、路由组开关未实现（项目未使用）；
 *                配置里的缓冲字段保留但引擎不访问。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "Det.h"

/* ============================ [ 内部 ] ============================ */

static const PduR_RoutingPathType *PduR_GetPath(PduIdType pathId, uint8_t apiId)
{
	DET_VALIDATE(NULL != PDUR_CONFIG, apiId, PDUR_E_PARAM_POINTER, return NULL);
	DET_VALIDATE(pathId < PDUR_CONFIG->numOfRoutingPaths, apiId,
	             PDUR_E_PDU_ID_INVALID, return NULL);

	return &PDUR_CONFIG->routingPaths[pathId];
}

/* ============================ [ 公共：初始化与版本 ] ============================ */

void PduR_Init(const PduR_ConfigType *configPtr)
{
	/* 配置是编译期静态表；参数留给 Post-Build 变体，当前忽略。 */
	(void)configPtr;
}

void PduR_EnableRouting(PduR_RoutingPathGroupIdType id)
{
	/* 本工程没有配置路由组；保留接口，不做动作。 */
	(void)id;
}

void PduR_DisableRouting(PduR_RoutingPathGroupIdType id, boolean initialize)
{
	(void)id;
	(void)initialize;
}

void PduR_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x10, PDUR_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_PDUR;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}

/* ============================ [ 内部：接收方向 ] ============================ */

void PduR_RxIndication(PduIdType pathId, const PduInfoType *pduInfoPtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x42);
	uint16_t i;

	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x42,
	             PDUR_E_PARAM_POINTER, return);
	if (NULL == path)
	{
		return;
	}

	for (i = 0u; i < path->numOfDestPdus; i++)
	{
		const PduR_PduType *dest = &path->destPduRef[i];
		if (NULL != dest->api->RxIndication)
		{
			dest->api->RxIndication(dest->pduHandleId, pduInfoPtr);
		}
	}
}

BufReq_ReturnType PduR_StartOfReception(PduIdType pathId, const PduInfoType *info,
                                        PduLengthType tpSduLength,
                                        PduLengthType *bufferSizePtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x46);
	const PduR_PduType *dest;

	if (NULL == path)
	{
		return BUFREQ_E_NOT_OK;
	}
	dest = &path->destPduRef[0];
	if (NULL == dest->api->StartOfReception)
	{
		return BUFREQ_E_NOT_OK;
	}

	return dest->api->StartOfReception(dest->pduHandleId, info, tpSduLength,
	                                   bufferSizePtr);
}

BufReq_ReturnType PduR_CopyRxData(PduIdType pathId, const PduInfoType *info,
                                  PduLengthType *bufferSizePtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x44);
	const PduR_PduType *dest;

	if (NULL == path)
	{
		return BUFREQ_E_NOT_OK;
	}
	dest = &path->destPduRef[0];
	if (NULL == dest->api->CopyRxData)
	{
		return BUFREQ_E_NOT_OK;
	}

	return dest->api->CopyRxData(dest->pduHandleId, info, bufferSizePtr);
}

void PduR_TpRxIndication(PduIdType pathId, Std_ReturnType result)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x45);
	const PduR_PduType *dest;

	if (NULL == path)
	{
		return;
	}
	dest = &path->destPduRef[0];
	if (NULL != dest->api->TpRxIndication)
	{
		dest->api->TpRxIndication(dest->pduHandleId, result);
	}
}

/* ============================ [ 内部：发送方向 ] ============================ */

Std_ReturnType PduR_Transmit(PduIdType pathId, const PduInfoType *pduInfoPtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x49);
	Std_ReturnType ret = E_NOT_OK;
	uint16_t i;

	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x49,
	             PDUR_E_PARAM_POINTER, return E_NOT_OK);
	if (NULL == path)
	{
		return E_NOT_OK;
	}

	for (i = 0u; i < path->numOfDestPdus; i++)
	{
		const PduR_PduType *dest = &path->destPduRef[i];
		if (NULL != dest->api->Transmit)
		{
			Std_ReturnType one = dest->api->Transmit(dest->pduHandleId, pduInfoPtr);
			if (E_OK == one)
			{
				ret = E_OK;
			}
		}
	}

	return ret;
}

Std_ReturnType PduR_TpTransmit(PduIdType pathId, const PduInfoType *pduInfoPtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0xF1);
	const PduR_PduType *dest;

	if (NULL == path)
	{
		return E_NOT_OK;
	}
	dest = &path->destPduRef[0];
	if (NULL == dest->api->Transmit)
	{
		return E_NOT_OK;
	}

	return dest->api->Transmit(dest->pduHandleId, pduInfoPtr);
}

BufReq_ReturnType PduR_CopyTxData(PduIdType pathId, const PduInfoType *info,
                                  const RetryInfoType *retry,
                                  PduLengthType *availableDataPtr)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x43);
	const PduR_PduType *src;

	if (NULL == path)
	{
		return BUFREQ_E_NOT_OK;
	}
	src = path->srcPduRef;
	if (NULL == src->api->CopyTxData)
	{
		return BUFREQ_E_NOT_OK;
	}

	return src->api->CopyTxData(src->pduHandleId, info, retry, availableDataPtr);
}

void PduR_TxConfirmation(PduIdType pathId, Std_ReturnType result)
{
	const PduR_RoutingPathType *path = PduR_GetPath(pathId, 0x40);
	const PduR_PduType *src;

	if (NULL == path)
	{
		return;
	}
	src = path->srcPduRef;
	if (NULL != src->api->TxConfirmation)
	{
		src->api->TxConfirmation(src->pduHandleId, result);
	}
}
