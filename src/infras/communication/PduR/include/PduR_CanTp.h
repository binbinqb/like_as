/**
 * @file    PduR_CanTp.h
 * @brief   CanTp 调用的 PduR 入口（SWS_PduR_00375/00381/00507/00512/00518）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_CANTP_H
#define PDUR_CANTP_H

#include "ComStack_Types.h"

/** @brief 开始接收一个分段报文（向 Dcm 申请缓冲） */
BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType *info,
                                             PduLengthType tpSduLength,
                                             PduLengthType *bufferSizePtr);

/** @brief 拷贝一帧接收数据 */
BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType *info,
                                       PduLengthType *bufferSizePtr);

/** @brief 接收完成（成功/失败） */
void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result);

/** @brief 发送前向上游取数据 */
BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType *info,
                                       const RetryInfoType *retry,
                                       PduLengthType *availableDataPtr);

/** @brief 发送完成确认 */
void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result);

#endif /* PDUR_CANTP_H */
