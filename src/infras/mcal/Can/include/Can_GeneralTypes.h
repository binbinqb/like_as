/**
 * @file    Can_GeneralTypes.h
 * @brief   CAN 驱动/收发器公共类型（SWS_Can、SWS_CanTrcv 子集）
 *
 * @details 控制器状态常量按 AUTOSAR 默认编号（UNINIT=0/STARTED=1/
 *          STOPPED=2/SLEEP=3）；若平台使用 RH850 v422 可变体，定义
 *          `CAN_VERSION_422` 切换编号。ID 类型标志位不可改。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_GENERAL_TYPES_H
#define CAN_GENERAL_TYPES_H

#include "ComStack_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

/* @SWS_Can_00039 */
#define CAN_BUSY    ((Std_ReturnType)0x02u)

#ifdef CAN_VERSION_422
#define CAN_CS_UNINIT   ((Can_ControllerStateType)0xFFu)
#define CAN_CS_STARTED  ((Can_ControllerStateType)0u)
#define CAN_CS_STOPPED  ((Can_ControllerStateType)1u)
#define CAN_CS_SLEEP    ((Can_ControllerStateType)2u)
#else
#define CAN_CS_UNINIT   ((Can_ControllerStateType)0u)
#define CAN_CS_STARTED  ((Can_ControllerStateType)1u)
#define CAN_CS_STOPPED  ((Can_ControllerStateType)2u)
#define CAN_CS_SLEEP    ((Can_ControllerStateType)3u)
#endif

#define CANTRCV_TRCVMODE_SLEEP      ((CanTrcv_TrcvModeType)0u)
#define CANTRCV_TRCVMODE_STANDBY    ((CanTrcv_TrcvModeType)1u)
#define CANTRCV_TRCVMODE_NORMAL     ((CanTrcv_TrcvModeType)2u)

#define CAN_ERRORSTATE_ACTIVE       ((Can_ErrorStateType)0u)
#define CAN_ERRORSTATE_PASSIVE      ((Can_ErrorStateType)1u)
#define CAN_ERRORSTATE_BUSOFF       ((Can_ErrorStateType)2u)

/* @SWS_Can_00416 */
#define CAN_STANDARD_ID_TYPE        ((Can_IdType)0x00000000u)
#define CAN_EXTENDED_ID_TYPE        ((Can_IdType)0x80000000u)

#define CAN_CAN_ID_TYPE             ((Can_IdType)0x00000000u)
#define CAN_CANFD_ID_TYPE           ((Can_IdType)0x40000000u)

#define CAN_CANID_MASK              ((Can_IdType)0x1FFFFFFFu)

/* ============================ [ 类型 ] ============================ */

typedef uint8_t Can_ControllerStateType;

/* @SWS_Can_00429 */
typedef uint16_t Can_HwHandleType;

/* @SWS_Can_00416 */
typedef uint32_t Can_IdType;

/* @SWS_Can_00415 */
typedef struct
{
	uint8_t     *sdu;
	Can_IdType   id;
	PduIdType    swPduHandle;
	uint8_t      length;
} Can_PduType;

/* @SWS_CAN_00496 */
typedef struct
{
	Can_IdType       CanId;
	Can_HwHandleType Hoh;
	uint8_t          ControllerId;
} Can_HwType;

/* @SWS_Can_91021 */
typedef enum
{
	CAN_ERROR_BIT_MONITORING1 = 0x01,  /* 发 0 读回 1 */
	CAN_ERROR_BIT_MONITORING0,         /* 发 1 读回 0 */
	CAN_ERROR_BIT,                     /* 硬件只报位错 */
	CAN_ERROR_CHECK_ACK_FAILED,
	CAN_ERROR_CHECK_ACK_DELIMITER,
	CAN_ERROR_CHECK_ARBITRATION_LOST,
	CAN_ERROR_CHECK_OVERLOAD,
	CAN_ERROR_CHECK_FORM_FAILED,
	CAN_ERROR_CHECK_STUFFING_FAILED,
	CAN_ERROR_CHECK_CRC_FAILED,
	CAN_ERROR_BUS_LOCK,
} Can_ErrorType;

/* @SWS_CanTrcv_00163 */
typedef uint8_t CanTrcv_TrcvModeType;

/* @SWS_Can_91003 */
typedef uint8_t Can_ErrorStateType;

#ifdef __cplusplus
}
#endif

#endif /* CAN_GENERAL_TYPES_H */
