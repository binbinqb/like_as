/**
 * @file    PduR_Com.h
 * @brief   Com 调用的 PduR 入口（SWS_PduR_00406/00362/00365）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_COM_H
#define PDUR_COM_H

#include "ComStack_Types.h"

/** @brief 发一条信号报文（Com → 下层） */
Std_ReturnType PduR_ComTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr);

/** @brief 收到一条信号报文（PduR → Com） */
void PduR_ComRxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr);

/** @brief 发送完成（PduR → Com） */
void PduR_ComTxConfirmation(PduIdType txPduId, Std_ReturnType result);

#endif /* PDUR_COM_H */
