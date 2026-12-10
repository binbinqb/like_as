/**
 * @file    PduR_Dcm.c
 * @brief   Dcm → PduR 的适配入口
 *
 * @details Dcm 的响应走 TP 路由（PduR → CanTp → CanIf）；
 *          取消类接口保留，当前项目未使用。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "PduR_Dcm.h"

Std_ReturnType PduR_DcmTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	return PduR_TpTransmit(txPduId, pduInfoPtr);
}

Std_ReturnType PduR_DcmCancelTransmit(PduIdType txPduId)
{
	(void)txPduId;
	return E_NOT_OK;   /* 未实现：当前没有取消发送需求 */
}

Std_ReturnType PduR_DcmCancelReceive(PduIdType rxPduId)
{
	(void)rxPduId;
	return E_NOT_OK;   /* 未实现：当前没有取消接收需求 */
}
