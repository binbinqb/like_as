/**
 * @file    MemIf.h
 * @brief   存储抽象接口类型（SWS_MemIf 子集）
 *
 * @details 本工程存储栈只有"厂商 FEE 引擎"一条路径，MemIf 的转发 API
 *          未被使用；对外真正用到的只有 `MemIf_StatusType`（NvM_GetStatus
 *          的返回类型）。保留 JobResult/Mode 枚举以兼容 AUTOSAR 语义，
 *          但不再声明未实现的转发函数。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef MEMIF_H
#define MEMIF_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 类型 ] ============================ */

/* @SWS_MemIf_00064 */
typedef enum
{
	MEMIF_UNINIT,
	MEMIF_IDLE,
	MEMIF_BUSY,
	MEMIF_BUSY_INTERNAL
} MemIf_StatusType;

/* @SWS_MemIf_00065 */
typedef enum
{
	MEMIF_JOB_OK,
	MEMIF_JOB_FAILED,
	MEMIF_JOB_PENDING,
	MEMIF_JOB_CANCELED,
	MEMIF_BLOCK_INCONSISTENT,
	MEMIF_BLOCK_INVALID
} MemIf_JobResultType;

/* @SWS_MemIf_00066 */
typedef enum
{
	MEMIF_MODE_SLOW,
	MEMIF_MODE_FAST
} MemIf_ModeType;

#ifdef __cplusplus
}
#endif

#endif /* MEMIF_H */
