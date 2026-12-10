/**
 * @file    EcuM_Externals.h
 * @brief   EcuM 集成层 callout（由项目/平台实现）
 *
 * @details 模块只定义顺序与契约，具体"初始化哪些驱动、如何进 RUN、
 *          如何休眠/关机"全部由 `ecum_callout.c` 与平台实现。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef ECUM_EXTERNALS_H
#define ECUM_EXTERNALS_H

#include "EcuM.h"

/* @SWS_EcuM_04085 */
void EcuM_AL_SetProgrammableInterrupts(void);

/* @SWS_EcuM_02905：Block 0（不能用 post-build 配置） */
void EcuM_AL_DriverInitZero(void);

/* @SWS_EcuM_02907：Block 1（可用配置） */
void EcuM_AL_DriverInitOne(void);

/** @brief Block 2（StartupTwo） */
void EcuM_AL_DriverInitTwo(void);

/* 状态迁移 hook */
void EcuM_AL_EnterRUN(void);
void EcuM_AL_EnterPOST_RUN(void);
void EcuM_AL_EnterSLEEP(void);

/* @SWS_EcuM_04137 */
void EcuM_LoopDetection(void);

/* @SWS_EcuM_02916 / 02917 */
void EcuM_OnGoOffOne(void);
void EcuM_OnGoOffTwo(void);

/* @SWS_EcuM_02920 / 04065 */
void EcuM_AL_SwitchOff(void);
void EcuM_AL_Reset(EcuM_ResetType reset);

/* @SWS_EcuM_02918 / 02929 / 02927 */
void EcuM_EnableWakeupSources(EcuM_WakeupSourceType wakeupSource);
void EcuM_CheckWakeup(EcuM_WakeupSourceType wakeupSource);
void EcuM_EndCheckWakeup(EcuM_WakeupSourceType wakeupSource);

#endif /* ECUM_EXTERNALS_H */
