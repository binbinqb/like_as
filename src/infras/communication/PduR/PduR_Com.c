/**
 * @file    PduR_Com.c
 * @brief   Com ↔ PduR 的适配入口
 *
 * @details Com 主动调用 `PduR_ComTransmit()` 发信号报文；
 *          接收解包与发送确认由 PduR 反向回调 Com。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "PduR_Com.h"

Std_ReturnType PduR_ComTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	return PduR_Transmit(txPduId, pduInfoPtr);
}

void PduR_ComRxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr)
{
	PduR_RxIndication(rxPduId, pduInfoPtr);
}

void PduR_ComTxConfirmation(PduIdType txPduId, Std_ReturnType result)
{
	PduR_TxConfirmation(txPduId, result);
}
