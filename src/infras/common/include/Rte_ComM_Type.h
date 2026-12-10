/**
 * @file    Rte_ComM_Type.h
 * @brief   ComM 模式类型（RTE 接口可见部分）
 *
 * @details CanSM/Nm/ComM 都用这里的模式常量；数值是跨模块契约。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef RET_COMM_TYPES_H
#define RET_COMM_TYPES_H

#include "Std_Types.h"

/* ============================ [ 宏 ] ============================ */

#define COMM_NO_COMMUNICATION                       ((ComM_ModeType)0u)
#define COMM_SILENT_COMMUNICATION                   ((ComM_ModeType)1u)
#define COMM_FULL_COMMUNICATION                     ((ComM_ModeType)2u)
#define COMM_FULL_COMMUNICATION_WITH_WAKEUP_REQUEST ((ComM_ModeType)3u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_ComM_00672 */
typedef uint8_t ComM_ModeType;

#endif /* RET_COMM_TYPES_H */
