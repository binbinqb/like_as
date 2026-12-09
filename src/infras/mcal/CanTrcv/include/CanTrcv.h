/**
 * @file    CanTrcv.h
 * @brief   CAN 收发器驱动接口（SWS_CANTRCV 子集）
 *
 * @details 本移植实现：
 *
 *          | API | 说明 |
 *          |-----|------|
 *          | `CanTrcv_Init`       | 按配置把各通道置 SLEEP（STB 无效电平） |
 *          | `CanTrcv_SetOpMode`  | NORMAL / STANDBY / SLEEP，写 STB 引脚 |
 *          | `CanTrcv_GetOpMode`  | 读回当前模式 |
 *          | `CanTrcv_DeInit`     | 回到 SLEEP |
 *          | `CanTrcv_MainFunction` | 空实现（无轮询状态） |
 *          | `CanTrcv_GetVersionInfo` | 版本信息 |
 *
 *          **不实现**：唤醒（`CanTrcv_CheckWakeup`）、PN、WUF 标志类接口。
 *          由 `CanIf_SetTrcvMode()` 按 SWS_CANIF_00358 转调本模块。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_TRCV_H
#define CAN_TRCV_H

#include "Can_GeneralTypes.h"
#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 类型 ] ============================ */

/** @brief 收发器驱动配置（定义在 CanTrcv_Cfg.h / CanTrcv_Cfg.c） */
typedef struct CanTrcv_Config_s CanTrcv_ConfigType;

/* ============================ [ 接口 ] ============================ */

/**
 * @brief 初始化：按配置把每个通道置 SLEEP
 * @param[in] ConfigPtr 配置指针；传 NULL 表示使用工程内静态配置
 * @note  SWS_CanTrcv_00001
 */
void CanTrcv_Init(const CanTrcv_ConfigType *ConfigPtr);

/**
 * @brief 反初始化：所有通道回到 SLEEP
 * @note  SWS_CanTrcv_91001
 */
void CanTrcv_DeInit(void);

/**
 * @brief 切换收发器操作模式
 * @param[in] Transceiver 通道号
 * @param[in] OpMode      `CANTRCV_TRCVMODE_NORMAL` / `_STANDBY` / `_SLEEP`
 * @return `E_OK` 已切换；`E_NOT_OK` 未初始化、通道或模式非法
 * @note  SWS_CanTrcv_00002
 */
Std_ReturnType CanTrcv_SetOpMode(uint8_t Transceiver, CanTrcv_TrcvModeType OpMode);

/**
 * @brief 读当前操作模式
 * @param[in]  Transceiver 通道号
 * @param[out] OpMode      当前模式
 * @note  SWS_CanTrcv_00005
 */
Std_ReturnType CanTrcv_GetOpMode(uint8_t Transceiver, CanTrcv_TrcvModeType *OpMode);

/**
 * @brief 周期任务（空实现：本方案由 STB 引脚直接控制，无轮询状态）
 */
void CanTrcv_MainFunction(void);

/** @brief 版本信息 */
void CanTrcv_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* CAN_TRCV_H */
