/**
 * @file    Dio_Priv.h
 * @brief   Dio 私有契约：通道配置与平台访问层接口
 *
 * @details `DioAc_*` 只有声明，实现由平台层提供（`src/platform/cvm0146/src/DioAc.c`），
 *          靠链接绑定；infras 层不引用任何厂商头。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef DIO_PRIV_H
#define DIO_PRIV_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DET_THIS_MODULE_ID  MODULE_ID_DIO

/* ============================ [ 类型 ] ============================ */

/** @brief 逻辑通道 → 物理端口/引脚 */
typedef struct
{
	uint8_t port;   /**< 平台端口号 0=A..4=E */
	uint8_t pin;    /**< 端口内引脚号 */
} Dio_ChannelConfigType;

/** @brief Dio 配置表 */
typedef struct
{
	const Dio_ChannelConfigType *channels;
	uint16_t                     numOfChannels;
} Dio_ConfigType;

/* ============================ [ 平台访问层 ] ============================ */

/** @brief 写一个通道电平（平台实现） */
void DioAc_WriteChannel(Dio_ChannelType ChannelId, const Dio_ChannelConfigType *config,
                        Dio_LevelType Level);

/** @brief 读一个通道电平（平台实现） */
Dio_LevelType DioAc_ReadChannel(Dio_ChannelType ChannelId, const Dio_ChannelConfigType *config);

#ifdef __cplusplus
}
#endif

#endif /* DIO_PRIV_H */
