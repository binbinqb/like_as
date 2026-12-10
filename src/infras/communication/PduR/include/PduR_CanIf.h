/**
 * @file    PduR_CanIf.h
 * @brief   CanIf 调用的 PduR 入口（SWS_PduR_00334 系列）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_CANIF_H
#define PDUR_CANIF_H

#include "ComStack_Types.h"

/** @brief 收到一帧，按路由表交给下游 */
void PduR_CanIfRxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr);

/** @brief 一帧发送完成，把确认往上游送 */
void PduR_CanIfTxConfirmation(PduIdType txPduId, Std_ReturnType result);

#endif /* PDUR_CANIF_H */
