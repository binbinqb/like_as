/**
 * @file    CanIf_Can.h
 * @brief   Can 驱动 → CanIf 的回调声明（SWS_CANIF 回调接口）
 *
 * @details 这些函数由 CanIf 实现、由 Can 驱动（或调试工具）调用：
 *
 *          | 回调 | 触发 | 本工程实现状态 |
 *          |------|------|----------------|
 *          | `CanIf_RxIndication`             | 邮箱中断收到帧 | 已实现 |
 *          | `CanIf_TxConfirmation`           | 发送完成中断 | 已实现 |
 *          | `CanIf_ControllerBusOff`         | 错误中断进 bus-off | 已实现，转 CanSM |
 *          | `CanIf_ControllerModeIndication` | 控制器模式变化 | 已实现，转 CanSM（记录模式） |
 *          | `CanIf_TrcvModeIndication`       | 收发器模式变化 | 已实现，无上层消费者 |
 *          | `CanIf_ControllerErrorStatePassive` | 进入 error-passive | 已实现，无 Dem 消费者 |
 *          | `CanIf_ErrorNotification`        | 总线错误事件 | 已实现，无 Dem 消费者 |
 *
 * @note  上层消费者的缺口登记在 `doc/设计评审/CAN协议栈规范符合性与重写方案.md`。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANIF_CAN_H
#define CANIF_CAN_H

#include "Can_GeneralTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 收到一帧（Can → CanIf），数据在回调返回前有效
 *  @note  SWS_CANIF_00006 */
void CanIf_RxIndication(const Can_HwType *Mailbox, const PduInfoType *PduInfoPtr);

/** @brief 发送完成（Can → CanIf）
 *  @note  SWS_CANIF_00007 */
void CanIf_TxConfirmation(PduIdType CanTxPduId);

/** @brief 控制器进入 bus-off（Can → CanIf）
 *  @note  SWS_CANIF_00218 */
void CanIf_ControllerBusOff(uint8_t ControllerId);

/** @brief 控制器模式变化指示（Can → CanIf）
 *  @note  SWS_CANIF_00699 */
void CanIf_ControllerModeIndication(uint8_t ControllerId,
                                    Can_ControllerStateType ControllerMode);

/** @brief 收发器模式变化指示（CanTrcv → CanIf）
 *  @note  SWS_CANIF_00764 */
void CanIf_TrcvModeIndication(uint8_t TransceiverId,
                              CanTrcv_TrcvModeType TransceiverMode);

/** @brief 控制器进入 error-passive（Can → CanIf）
 *  @note  SWS_CANIF_91008 */
void CanIf_ControllerErrorStatePassive(uint8_t ControllerId,
                                       uint16_t RxErrorCounter,
                                       uint16_t TxErrorCounter);

/** @brief 总线错误事件（Can → CanIf）
 *  @note  SWS_CANIF_91009 */
void CanIf_ErrorNotification(uint8_t ControllerId, Can_ErrorType Can_ErrorType);

#ifdef __cplusplus
}
#endif

#endif /* CANIF_CAN_H */
