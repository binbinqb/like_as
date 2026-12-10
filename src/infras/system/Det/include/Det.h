/**
 * @file    Det.h
 * @brief   默认错误追踪器公共接口（SWS_Det 子集）
 *
 * @details 各模块用 `DET_VALIDATE()` 做参数检查，错误统一落到 `Det_ReportError`。
 *          工程约定：只有定义 `USE_DET` 且模块定义了 `DET_THIS_MODULE_ID`
 *          时 `DET_VALIDATE` 才生效；未定义时宏为空，不产生运行时代价。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef DET_H
#define DET_H

#include "Std_Types.h"

/* ============================ [ 宏 ] ============================ */

#if defined(USE_DET) && defined(DET_THIS_MODULE_ID)
#define DET_VALIDATE(condition, ApiId, ErrorId, ret) \
	do { \
		if (FALSE == (condition)) { \
			Det_ReportError(DET_THIS_MODULE_ID, 0u, ApiId, ErrorId); \
			ret; \
		} \
	} while (0)
#else
#define DET_VALIDATE(condition, ApiId, ErrorId, ret)
#endif

/* ============================ [ 类型 ] ============================ */

typedef struct Det_Config_s Det_ConfigType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_Det_00008 */
void Det_Init(const Det_ConfigType *configPtr);

/* @SWS_Det_00009：开发错误上报（四元组） */
Std_ReturnType Det_ReportError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                               uint8_t ErrorId);

/* @SWS_Det_00010 */
void Det_Start(void);

/* @SWS_Det_01001：运行时错误 */
Std_ReturnType Det_ReportRuntimeError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                                      uint8_t ErrorId);

/* @SWS_Det_01003：瞬态故障 */
Std_ReturnType Det_ReportTransientFault(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                                        uint8_t FaultId);

/* @SWS_Det_00011 */
void Det_GetVersionInfo(Std_VersionInfoType *versioninfo);

#endif /* DET_H */
