/**
 * @file    PduR_CanTp.c
 * @brief   CanTp ↔ PduR 的适配入口
 *
 * @details TP 型报文会过两次 PduR：
 *          N-PDU 上行（CanIf→CanTp）、SDU 上行（CanTp→Dcm）；
 *          下行同理反向。本文件只做转发，拓扑在 `PduR_Cfg.c`。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "PduR_CanTp.h"

BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType *info,
                                       const RetryInfoType *retry,
                                       PduLengthType *availableDataPtr)
{
	return PduR_CopyTxData(id, info, retry, availableDataPtr);
}

void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result)
{
	PduR_TpRxIndication(id, result);
}

void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result)
{
	PduR_TxConfirmation(id, result);
}

BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType *info,
                                             PduLengthType tpSduLength,
                                             PduLengthType *bufferSizePtr)
{
	return PduR_StartOfReception(id, info, tpSduLength, bufferSizePtr);
}

BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType *info,
                                       PduLengthType *bufferSizePtr)
{
	return PduR_CopyRxData(id, info, bufferSizePtr);
}
