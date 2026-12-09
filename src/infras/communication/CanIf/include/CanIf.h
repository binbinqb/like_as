/**
 * @file    CanIf.h
 * @brief   CAN 接口层公共接口（SWS_CANIF 子集）
 *
 * @details 本模块负责 Can 驱动与上层（PduR/CanTp/Dcm）之间的 PDU 路由：
 *
 *          | 能力 | 接口 |
 *          |------|------|
 *          | 初始化与模式 | `CanIf_Init` / `Set·GetControllerMode` / `Set·GetPduMode` |
 *          | 发送与确认 | `CanIf_Transmit` / `CanIf_TxConfirmation` / `CanIf_SetDynamicTxId` |
 *          | 接收 | `CanIf_RxIndication`（回调声明在 `CanIf_Can.h`） |
 *          | 收发器 | `CanIf_SetTrcvMode` / `GetTrcvMode`（转调 CanTrcv） |
 *          | 查询 | `GetControllerErrorState` / `GetControllerTxErrorCounter` / `GetVersionInfo` |
 *
 *          @warning PDU 编号与回调的对应关系由 `CanIf_Cfg.c` 决定；
 *          本头不暴露配置结构（见 `CanIf_Priv.h`）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANIF_H
#define CANIF_H

#include "ComStack_Types.h"
#include "Can.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏：DET 错误码 ] ============================ */

/* @SWS_CANIF_91006 */
#define CANIF_E_PARAM_CANID             (10u)
#define CANIF_E_PARAM_HOH               (12u)
#define CANIF_E_PARAM_LPDU              (13u)
#define CANIF_E_PARAM_CONTROLLERID      (15u)
#define CANIF_E_PARAM_WAKEUPSOURCE      (16u)
#define CANIF_E_PARAM_TRCV              (17u)
#define CANIF_E_PARAM_TRCVMODE          (18u)
#define CANIF_E_PARAM_TRCVWAKEUPMODE    (19u)
#define CANIF_E_PARAM_POINTER           (20u)
#define CANIF_E_PARAM_CTRLMODE          (21u)
#define CANIF_E_PARAM_PDU_MODE          (22u)
#define CANIF_E_PARAM_CAN_ERROR         (23u)
#define CANIF_E_UNINIT                  (30u)
#define CANIF_E_INVALID_TXPDUID         (50u)
#define CANIF_E_INVALID_RXPDUID         (60u)
#define CANIF_E_INIT_FAILED             (80u)

/* ============================ [ 类型 ] ============================ */

/** @brief PDU 模式：OFFLINE / TX_OFFLINE / TX_OFFLINE_ACTIVE / ONLINE */
typedef uint8_t CanIf_PduModeType;

#define CANIF_OFFLINE               ((CanIf_PduModeType)0u)  /**< 收发全停 */
#define CANIF_TX_OFFLINE            ((CanIf_PduModeType)1u)  /**< 只停发送 */
#define CANIF_TX_OFFLINE_ACTIVE     ((CanIf_PduModeType)2u)  /**< 发送离线但保留确认 */
#define CANIF_ONLINE                ((CanIf_PduModeType)3u)  /**< 正常收发 */

/** @brief 配置（定义在 CanIf_Cfg.c，结构见 CanIf_Priv.h） */
typedef struct CanIf_Config_s CanIf_ConfigType;

/* ============================ [ 初始化与模式 ] ============================ */

/** @brief 初始化（SWS_CANIF_00001） */
void CanIf_Init(const CanIf_ConfigType *ConfigPtr);

/**
 * @brief 切换控制器模式（SWS_CANIF_00003）
 * @note  转调 `Can_SetControllerMode`；成功后 Can 驱动会回调
 *        `CanIf_ControllerModeIndication`
 */
Std_ReturnType CanIf_SetControllerMode(uint8_t ControllerId,
                                       Can_ControllerStateType ControllerMode);

/** @brief 读控制器模式（SWS_CANIF_00229） */
Std_ReturnType CanIf_GetControllerMode(uint8_t ControllerId,
                                       Can_ControllerStateType *ControllerModePtr);

/**
 * @brief 设置控制器 PDU 模式（SWS_CANIF_00008）
 * @note  离线时会清空 TX 池，避免上线瞬间发出旧帧
 */
Std_ReturnType CanIf_SetPduMode(uint8_t ControllerId, CanIf_PduModeType PduModeRequest);

/** @brief 读 PDU 模式（SWS_CANIF_00009） */
Std_ReturnType CanIf_GetPduMode(uint8_t ControllerId, CanIf_PduModeType *PduModePtr);

/* ============================ [ 发送与确认 ] ============================ */

/**
 * @brief 发送一个 PDU（SWS_CANIF_00005）
 * @return `E_OK` 已受理；`CAN_BUSY` 驱动忙且池满/未开池；`E_NOT_OK` 参数或 PDU 模式不允许
 */
Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType *PduInfoPtr);

/** @brief 动态修改发送 ID（SWS_CANIF_00189） */
void CanIf_SetDynamicTxId(PduIdType CanIfTxSduId, Can_IdType CanId);

/**
 * @brief 发送完成回调（Can → CanIf，SWS_CANIF_00007）
 * @note  由 Can 驱动在发送完成中断里调用；转调该 PDU 的 `txConfirm`
 */
void CanIf_TxConfirmation(PduIdType CanTxPduId);

/* ============================ [ 收发器 ] ============================ */

/** @brief 切换收发器模式（SWS_CANIF_00287），转调 CanTrcv */
Std_ReturnType CanIf_SetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType TransceiverMode);

/** @brief 读收发器模式（SWS_CANIF_00288） */
Std_ReturnType CanIf_GetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType *TransceiverModePtr);

/* ============================ [ 周期处理 ] ============================ */

/** @brief 1 ms 节拍：RX/TX 池重投（SWS_CANIF_00012） */
void CanIf_MainFunction_Fast(void);

/** @brief 10 ms 节拍：发送超时监控（SWS_CANIF_00013） */
void CanIf_MainFunction(void);

/* ============================ [ 查询与杂项 ] ============================ */

/** @brief 总线镜像开关（SWS_CANIF_91005；仅 USE_MIRROR） */
Std_ReturnType CanIf_EnableBusMirroring(uint8_t ControllerId, boolean MirroringActive);

/** @brief 发送前用户回调（CANIF_USE_TX_CALLOUT 打开时由项目提供） */
Std_ReturnType CanIf_UserTxCallout(uint8_t ControllerId, Can_PduType *canPdu);

/** @brief 接收前用户回调（CANIF_USE_RX_CALLOUT 打开时由项目提供） */
Std_ReturnType CanIf_UserRxCallout(const Can_HwType *Mailbox,
                                   const PduInfoType *PduInfoPtr);

/** @brief 读控制器错误状态（SWS_CANIF_91001），转调 Can */
Std_ReturnType CanIf_GetControllerErrorState(uint8_t ControllerId,
                                             Can_ErrorStateType *ErrorStatePtr);

/** @brief 读发送错误计数（SWS_CANIF_91004），转调 Can（16 位饱和到 8 位） */
Std_ReturnType CanIf_GetControllerTxErrorCounter(uint8_t ControllerId,
                                                 uint8_t *TxErrorCounterPtr);

/** @brief 读版本信息（SWS_CANIF_00158） */
void CanIf_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* CANIF_H */
