/**
 * @file    EcuM.h
 * @brief   ECU 状态管理公共接口（SWS_EcuM 子集）
 *
 * @details 本工程 EcuM 只做"启动三阶段 + RUN/POST_RUN 引用计数 + 睡眠/唤醒保持"；
 *          真正的初始化内容与周期任务由项目 `EcuM_Cfg.c` 的表和
 *          `ecum_callout.c` 的 AL 回调决定，模块本身不感知具体驱动。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef ECUM_H
#define ECUM_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 模式 ] ============================ */

#define ECUM_MODE_OFF           ((EcuM_ModeType)0u)
#define ECUM_MODE_STARTUP       ((EcuM_ModeType)1u)
#define ECUM_MODE_RUN           ((EcuM_ModeType)2u)
#define ECUM_MODE_POST_RUN      ((EcuM_ModeType)3u)
#define ECUM_MODE_SHUTDOWN      ((EcuM_ModeType)4u)
#define ECUM_MODE_SLEEP         ((EcuM_ModeType)5u)
#define ECUM_MODE_WAKE_SLEEP    ((EcuM_ModeType)6u)

/* ============================ [ 关机目标 ] ============================ */

#define ECUM_SHUTDOWN_TARGET_SLEEP  ((EcuM_ShutdownTargetType)0u)
#define ECUM_SHUTDOWN_TARGET_RESET  ((EcuM_ShutdownTargetType)1u)
#define ECUM_SHUTDOWN_TARGET_OFF    ((EcuM_ShutdownTargetType)2u)

/* ============================ [ 唤醒源 ] ============================ */

#define ECUM_WKSOURCE_POWER             ((EcuM_WakeupSourceType)0x01u)
#define ECUM_WKSOURCE_RESET             ((EcuM_WakeupSourceType)0x02u)
#define ECUM_WKSOURCE_INTERNAL_RESET    ((EcuM_WakeupSourceType)0x04u)
#define ECUM_WKSOURCE_INTERNAL_WDG      ((EcuM_WakeupSourceType)0x08u)
#define ECUM_WKSOURCE_EXTERNAL_WDG      ((EcuM_WakeupSourceType)0x10u)

/* ============================ [ 复位类型 ] ============================ */

#define ECUM_RESET_MCU  ((EcuM_ResetType)0u)
#define ECUM_RESET_WDG  ((EcuM_ResetType)1u)
#define ECUM_RESET_IO   ((EcuM_ResetType)2u)

/* ============================ [ 状态编码 ] ============================ */

#define ECUM_SUBSTATE_MASK          ((EcuM_StateType)0x0Fu)
#define ECUM_STATE_STARTUP          ((EcuM_StateType)0x10u)
#define ECUM_STATE_RUN              ((EcuM_StateType)0x20u)
#define ECUM_STATE_POST_RUN         ((EcuM_StateType)0x30u)
#define ECUM_STATE_POST_SHUTDOWN    ((EcuM_StateType)0x40u)
#define ECUM_STATE_SLEEP            ((EcuM_StateType)0x50u)
#define ECUM_STATE_WAKEUP           ((EcuM_StateType)0x60u)

#define ECUM_STATE_STARTUP_ONE      (ECUM_STATE_STARTUP | 1u)
#define ECUM_STATE_STARTUP_TWO      (ECUM_STATE_STARTUP | 2u)

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_EcuM_04032 */
#define ECUM_E_MULTIPLE_RUN_REQUESTS    (0x01u)
#define ECUM_E_SERVICE_DISABLED         (0x02u)
#define ECUM_E_UNINIT                   (0x03u)
#define ECUM_E_UNKNOWN_WAKEUP_SOURCE    (0x04u)
#define ECUM_E_INIT_FAILED              (0x05u)
#define ECUM_E_STATE_PAR_OUT_OF_RANGE   (0x06u)
#define ECUM_E_INVALID_PAR              (0x07u)
#define ECUM_E_PARAM_POINTER            (0x08u)
#define ECUM_E_MISMATCHED_RUN_RELEASE   (0x09u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_EcuM_04107 */
typedef uint8_t EcuM_ModeType;

/* @SWS_EcuM_91005 */
typedef uint8_t EcuM_StateType;

typedef uint8_t EcuM_UserType;

/* @SWS_EcuM_04044 */
typedef uint8_t EcuM_ResetType;

/* @SWS_EcuM_04136 */
typedef uint8_t EcuM_ShutdownTargetType;

/* @SWS_EcuM_04040 */
typedef uint32_t EcuM_WakeupSourceType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_EcuM_02811 */
void EcuM_Init(void);

/* @SWS_EcuM_02838 */
void EcuM_StartupTwo(void);

/* @SWS_EcuM_02812 */
void EcuM_Shutdown(void);

/* @SWS_EcuM_04122 */
void EcuM_SetState(EcuM_ShutdownTargetType state);

/* @SWS_EcuM_04124 / 04127 */
Std_ReturnType EcuM_RequestRUN(EcuM_UserType user);
Std_ReturnType EcuM_ReleaseRUN(EcuM_UserType user);

/* @SWS_EcuM_04128 / 04129 */
Std_ReturnType EcuM_RequestPOST_RUN(EcuM_UserType user);
Std_ReturnType EcuM_ReleasePOST_RUN(EcuM_UserType user);

/* @SWS_EcuM_02837 */
void EcuM_MainFunction(void);

/* @SWS_EcuM_04108 */
EcuM_ModeType EcuM_GetCurrentMode(void);

/* 项目集成层提供（ecum_callout.c）：按配置表跑 BSW 周期任务 */
void EcuM_BswService(void);
void EcuM_BswServiceFast(void);

/* @SWS_EcuM_02813 */
void EcuM_GetVersionInfo(Std_VersionInfoType *versionInfo);

/* 项目集成层提供：等待 NvM 空闲 */
void EcuM_EnsureMemoryIdle(void);

#ifdef __cplusplus
}
#endif

#endif /* ECUM_H */
