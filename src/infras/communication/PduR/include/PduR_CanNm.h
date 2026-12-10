/**
 * @file    PduR_CanNm.h
 * @brief   CanNm 调用的 PduR 入口（SWS_PduR：NM 用户数据 / 确认 / 接收）
 *
 * @note   本工程 `CANNM_COM_USER_DATA_SUPPORT` 关闭，发送不经过 PduR；
 *         接收与确认由配置表的 API 表直接回调 CanNm。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_CANNM_H
#define PDUR_CANNM_H

#include "ComStack_Types.h"

/** @brief 从 Com/NM 侧触发发送（当前未使用） */
Std_ReturnType PduR_CanNmTriggerTransmit(PduIdType txPduId, PduInfoType *pduInfoPtr);

/** @brief NM 报文发送完成 */
void PduR_CanNmTxConfirmation(PduIdType txPduId, Std_ReturnType result);

/** @brief NM 报文接收 */
void PduR_CanNmRxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr);

#endif /* PDUR_CANNM_H */
