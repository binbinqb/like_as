/**
 * @file    PduR_CanIf.c
 * @brief   CanIf → PduR 的适配入口
 *
 * @details CanIf 只负责把帧交给 PduR；路由到哪个模块由配置表决定。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "PduR_CanIf.h"

void PduR_CanIfRxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr)
{
	PduR_RxIndication(rxPduId, pduInfoPtr);
}

void PduR_CanIfTxConfirmation(PduIdType txPduId, Std_ReturnType result)
{
	PduR_TxConfirmation(txPduId, result);
}
