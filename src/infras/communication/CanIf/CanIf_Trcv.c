/**
 * @file    CanIf_Trcv.c
 * @brief   CanIf → CanTrcv 的收发器模式接口（SWS_CANIF_00287 / SWS_CANIF_00358）
 *
 * @details 单独成文件而不是塞进 `CanIf.c`：`CanIf.c` 是 AS 上游实现，保持原样
 *          便于后续收编；本文件只补"转调 CanTrcv"这一层薄封装。
 *
 *          @note 参数合法性（通道号范围、模式枚举）由 CanTrcv 驱动校验；
 *                CanIf 这里只负责按规范转调，不复制第二套判断。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanIf.h"
#include "CanTrcv.h"

/**
 * @brief 切换收发器模式
 * @param[in] TransceiverId   收发器通道号
 * @param[in] TransceiverMode 目标模式
 * @return CanTrcv 的返回值；`E_NOT_OK` 表示未初始化或参数非法
 * @note  SWS_CANIF_00287 / SWS_CANIF_00358
 */
Std_ReturnType CanIf_SetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType TransceiverMode)
{
	return CanTrcv_SetOpMode(TransceiverId, TransceiverMode);
}

/**
 * @brief 读收发器当前模式
 * @param[in]  TransceiverId 收发器通道号
 * @param[out] TransceiverModePtr 当前模式
 * @note  SWS_CANIF_00359
 */
Std_ReturnType CanIf_GetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType *TransceiverModePtr)
{
	return CanTrcv_GetOpMode(TransceiverId, TransceiverModePtr);
}
