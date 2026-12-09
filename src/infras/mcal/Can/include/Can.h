/**
 * @file    Can.h
 * @brief   CAN 驱动对外接口（AUTOSAR Can Driver，SWS_CAN R25-11）
 *
 * @details 本工程 CAN 驱动为自研实现，接口按 AUTOSAR 规范裁剪：
 *
 *          | 实现 | 说明 |
 *          |------|------|
 *          | 初始化与模式 | `Can_Init` / `Can_DeInit` / `Can_SetControllerMode` / `Can_GetControllerMode` |
 *          | 发送 | `Can_Write`（校验 HTH 的固定 ID/DLC，忙时返回 `CAN_BUSY`） |
 *          | 错误与计数 | `Can_GetControllerErrorState` / `Can_GetController{Rx,Tx}ErrorCounter` |
 *          | 其它 | `Can_SetBaudrate` / `Can_Disable·EnableControllerInterrupts` / `Can_GetVersionInfo` |
 *          | 周期函数 | `Can_MainFunction_*` 保留空实现（本驱动纯中断驱动） |
 *
 *          **不实现**：PN、时间戳、唤醒（`Can_CheckWakeup` 返回 `E_NOT_OK`）。
 *          支持范围与偏差登记见 `doc/设计评审/CAN协议栈规范符合性与重写方案.md`。
 *
 * @note    驱动不检查控制器状态：SWS_CAN 明确状态由 CanIf/CanSM 保证。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_H
#define CAN_H

#include "Can_GeneralTypes.h"
#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

/* 调试/跟踪通道的保留 ID 与句柄（stdio、trace 模块使用） */
#ifndef STDIO_TX_CANID
#define STDIO_TX_CANID          (0x7FFu)
#endif
#ifndef STDIO_RX_CANID
#define STDIO_RX_CANID          (0x7FEu)
#endif
#ifndef STDIO_TX_CAN_HANDLE
#define STDIO_TX_CAN_HANDLE     (0xFFFEu)
#endif
#ifndef STDIO_TX_CAN_HTH
#define STDIO_TX_CAN_HTH        (0u)
#endif
#ifndef TRACE_TX_CANID
#define TRACE_TX_CANID          (0x7FDu)
#endif
#ifndef TRACE_TX_CAN_HANDLE
#define TRACE_TX_CAN_HANDLE     STDIO_TX_CAN_HANDLE
#endif

/* DET 错误码（SWS_Can_91019） */
#define CAN_E_PARAM_POINTER         (0x01u)  /**< 空指针 */
#define CAN_E_PARAM_HANDLE          (0x02u)  /**< HTH 非法 */
#define CAN_E_PARAM_DATA_LENGTH     (0x03u)  /**< 长度超过邮箱固定 DLC */
#define CAN_E_PARAM_CONTROLLER      (0x04u)  /**< 通道号非法 */
#define CAN_E_UNINIT                (0x05u)  /**< 未初始化 */
#define CAN_E_TRANSITION            (0x06u)  /**< 状态迁移非法 */
#define CAN_E_PARAM_BAUDRATE        (0x07u)  /**< 波特率配置号非法 */
#define CAN_E_INIT_FAILED           (0x09u)  /**< 初始化失败 */
#define CAN_E_PARAM_LPDU            (0x0Au)  /**< L-PDU 非法 */

/* ============================ [ 类型 ] ============================ */

/** @brief 驱动配置（定义在 Can_Cfg.c） */
typedef struct Can_Config_s Can_ConfigType;

/* ============================ [ 初始化与模式 ] ============================ */

/**
 * @brief 初始化驱动
 * @param[in] Config 配置指针；传 `NULL` 表示使用工程内静态配置
 * @note  初始化后各控制器处于 `CAN_CS_STOPPED`
 */
void Can_Init(const Can_ConfigType *Config);

/** @brief 反初始化：已启动的控制器先停机，再置 `CAN_CS_UNINIT` */
void Can_DeInit(void);

/**
 * @brief 请求控制器模式迁移
 * @param[in] Controller 通道号
 * @param[in] Transition 目标状态：`CAN_CS_STARTED` / `CAN_CS_STOPPED` / `CAN_CS_SLEEP`
 * @return `E_OK` 迁移成功；`E_NOT_OK` 参数非法或硬件启动失败
 * @note  `CAN_CS_UNINIT` 下拒绝迁移，需先 `Can_Init()`
 */
Std_ReturnType Can_SetControllerMode(uint8_t Controller, Can_ControllerStateType Transition);

/**
 * @brief 读当前控制器模式
 * @param[in]  Controller      通道号
 * @param[out] ControllerModePtr 当前状态
 */
Std_ReturnType Can_GetControllerMode(uint8_t Controller,
                                     Can_ControllerStateType *ControllerModePtr);

/* ============================ [ 发送 ] ============================ */

/**
 * @brief 发送一帧
 * @param[in] Hth     硬件发送对象句柄（`CanHw_Hohs[]` 下标）
 * @param[in] PduInfo 数据、长度、发送句柄
 * @return `E_OK` 已受理；`CAN_BUSY` 邮箱忙；`E_NOT_OK` 参数/ID/DLC 非法
 *
 * @note   HTH 的报文 ID 与 DLC 在配置期写死，传错 ID 直接返回 `E_NOT_OK`，
 *         不会静默发出一帧"ID 不对"的报文。
 * @warning 只表示"已交给硬件"，真正的发送完成由 `CanIf_TxConfirmation` 通知。
 */
Std_ReturnType Can_Write(Can_HwHandleType Hth, const Can_PduType *PduInfo);

/* ============================ [ 错误状态与计数 ] ============================ */

#ifdef CAN_SET_BAUDRATE_API
/**
 * @brief 重配置波特率（ECUC_Can_00095 CanSetBaudrateApi）
 * @param[in] Controller       通道号
 * @param[in] BaudRateConfigID 波特率配置号；本工程单配置，只接受 0
 * @return `E_OK` 已应用；`E_NOT_OK` 非 STOPPED 或本平台不支持运行期重配
 * @note  SWS_Can_91022；由 `CONFIG_CAN_SET_BAUDRATE_API` 决定是否存在
 */
Std_ReturnType Can_SetBaudrate(uint8_t Controller, uint16_t BaudRateConfigID);
#endif

/**
 * @brief 读控制器错误状态（error active / passive / bus-off）
 */
Std_ReturnType Can_GetControllerErrorState(uint8_t Controller,
                                           Can_ErrorStateType *ErrorStatePtr);

/** @brief 读接收错误计数（ECR.RXERRCNT） */
Std_ReturnType Can_GetControllerRxErrorCounter(uint8_t Controller,
                                               uint16_t *RxErrorCounterPtr);

/** @brief 读发送错误计数（ECR.TXERRCNT） */
Std_ReturnType Can_GetControllerTxErrorCounter(uint8_t Controller,
                                               uint16_t *TxErrorCounterPtr);

/* ============================ [ 中断与唤醒 ] ============================ */

/**
 * @brief 关闭控制器邮箱中断（临界区保护用）
 * @note  只翻转配置中启用了中断的邮箱，未用邮箱保持关闭
 */
Std_ReturnType Can_DisableControllerInterrupts(uint8_t Controller);

/** @brief 恢复控制器邮箱中断 */
Std_ReturnType Can_EnableControllerInterrupts(uint8_t Controller);

/**
 * @brief 检查唤醒事件
 * @return 本工程无收发器唤醒源，恒返回 `E_NOT_OK`
 */
Std_ReturnType Can_CheckWakeup(uint8_t Controller);

/* ============================ [ 版本 ] ============================ */

#ifdef CAN_VERSION_INFO_API
/**
 * @brief 读驱动版本信息（ECUC_Can_00106 CanVersionInfoApi，SWS_Can_00221）
 * @param[out] versionInfo 版本信息
 * @note 由 `CONFIG_CAN_VERSION_INFO_API` 决定是否存在
 */
void Can_GetVersionInfo(Std_VersionInfoType *versionInfo);
#endif

/* ============================ [ 周期函数 ] ============================ */
/*
 * 本驱动纯中断驱动：收帧、发送完成、bus-off 都在中断里处理。
 * 以下函数保留空实现，保证上层按 AUTOSAR 方式调用时不必加条件编译。
 */

void Can_MainFunction_Write(void);
void Can_MainFunction_Read(void);
void Can_MainFunction_WriteChannel(uint8_t Channel);
void Can_MainFunction_ReadChannel(uint8_t Channel);
void Can_MainFunction_BusOff(void);
void Can_MainFunction_WakeUp(void);
void Can_MainFunction_Mode(void);

#ifdef __cplusplus
}
#endif

#endif /* CAN_H */
