/**
 * @file    NmStack_Types.h
 * @brief   Nm 公共类型（SWS_Nm 子集）
 *
 * @details 枚举值顺序是跨模块契约：ComM/CanNm/Nm 都按数值比较或打印，
 *          不可重排；新增状态只能追加在末尾。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef NM_STACK_TYPES_H
#define NM_STACK_TYPES_H

#include "ComStack_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 类型 ] ============================ */

/* @SWS_Nm_00274 */
typedef enum
{
	NM_MODE_BUS_SLEEP,
	NM_MODE_PREPARE_BUS_SLEEP,
	NM_MODE_SYNCHRONIZE,
	NM_MODE_NETWORK,
} Nm_ModeType;

/* @SWS_Nm_00275 */
typedef enum
{
	NM_STATE_UNINIT,
	NM_STATE_BUS_SLEEP,
	NM_STATE_PREPARE_BUS_SLEEP,
	NM_STATE_READY_SLEEP,
	NM_STATE_NORMAL_OPERATION,
	NM_STATE_REPEAT_MESSAGE,
	NM_STATE_SYNCHRONIZE,
	NM_STATE_OFFLINE,
} Nm_StateType;

#ifdef __cplusplus
}
#endif

#endif /* NM_STACK_TYPES_H */
