/**
 * @file    CanSM_CanIf.h
 * @brief   CanIf → CanSM 的回调（SWS_CanSM_00064 / 00396 / 00410）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_SM_CANIF_H
#define CAN_SM_CANIF_H

#include "ComStack_Types.h"
#include "Can_GeneralTypes.h"

/** @brief 控制器进入 bus-off（CanIf 错误中断里调用） */
void CanSM_ControllerBusOff(uint8_t ControllerId);

/** @brief 控制器模式变化指示（只记录，不驱动状态机） */
void CanSM_ControllerModeIndication(uint8_t ControllerId,
                                    Can_ControllerStateType ControllerMode);

/** @brief 发送超时异常（CanIf 的 TX 超时监控上报） */
void CanSM_TxTimeoutException(NetworkHandleType Channel);

/** @brief 收发器模式变化指示（当前无 PN/唤醒消费者，保留接口） */
void CanSM_TransceiverModeIndication(uint8_t TransceiverId,
                                     CanTrcv_TrcvModeType TransceiverMode);

#endif /* CAN_SM_CANIF_H */
