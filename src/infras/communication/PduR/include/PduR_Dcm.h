/**
 * @file    PduR_Dcm.h
 * @brief   Dcm 调用的 PduR 入口（SWS_PduR_00406/00769/00767）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_DCM_H
#define PDUR_DCM_H

#include "ComStack_Types.h"

/** @brief 发诊断响应（Dcm → CanTp 分段） */
Std_ReturnType PduR_DcmTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr);

/** @brief 取消发送（暂未实现） */
Std_ReturnType PduR_DcmCancelTransmit(PduIdType txPduId);

/** @brief 取消接收（暂未实现） */
Std_ReturnType PduR_DcmCancelReceive(PduIdType rxPduId);

#endif /* PDUR_DCM_H */
