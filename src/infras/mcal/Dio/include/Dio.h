/**
 * @file    Dio.h
 * @brief   数字 I/O 驱动公共接口（SWS_Dio 子集）
 *
 * @details 分工：Port 负责 MUX/方向/初始电平，Dio 只负责读写电平。
 *          通道号是**逻辑编号**，端口/引脚映射在 `Dio_Cfg.c`；
 *          换板子只改映射表，业务代码通道号不变。
 *
 * @author  binbina
 * @version V2.1.0
 */

#ifndef DIO_H
#define DIO_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#define DIO_INVALID_CHANNEL ((Dio_ChannelType)0xFFFFu)

/* @SWS_Dio_00175 */
#define DIO_E_PARAM_INVALID_CHANNEL_ID  (0x0Au)
#define DIO_E_PARAM_INVALID_PORT_ID     (0x14u)
#define DIO_E_PARAM_INVALID_GROUP       (0x1Fu)
#define DIO_E_PARAM_POINTER             (0x20u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_Dio_00182 */
typedef uint16_t Dio_ChannelType;

/* @SWS_Dio_00183 */
typedef uint32_t Dio_PortType;

/* @SWS_Dio_00184 */
typedef struct
{
	uint32_t     mask;
	uint8_t      offset;
	Dio_PortType port;
} Dio_ChannelGroupType;

/* @SWS_Dio_00185 */
typedef uint8_t Dio_LevelType;

/* @SWS_Dio_00186 */
typedef uint32_t Dio_PortLevelType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_Dio_00133 */
Dio_LevelType Dio_ReadChannel(Dio_ChannelType ChannelId);

/* @SWS_Dio_00134 */
void Dio_WriteChannel(Dio_ChannelType ChannelId, Dio_LevelType Level);

/* @SWS_Dio_00135 */
Dio_PortLevelType Dio_ReadPort(Dio_PortType PortId);

/* @SWS_Dio_00136 */
void Dio_WritePort(Dio_PortType PortId, Dio_PortLevelType Level);

/* @SWS_Dio_00137 */
/**
 * @brief Read a channel group and right-align the result to bit 0.
 * @param[in] ChannelGroupIdPtr Configured channel group; must not be NULL.
 * @return Group level, bit 0 being the channel at the group's offset.
 * @note `mask` holds physical port positions (ECUC_Dio_00150) and `offset` is
 *       the group's LSB position (ECUC_Dio_00151). With DET enabled an invalid
 *       group reports DIO_E_PARAM_INVALID_GROUP and the result is 0.
 */
Dio_PortLevelType Dio_ReadChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr);

/* @SWS_Dio_00138 */
/**
 * @brief Write a channel group without touching the other port channels.
 * @param[in] ChannelGroupIdPtr Configured channel group; must not be NULL.
 * @param[in] Level Group value; bit 0 sets the channel at the group's offset,
 *                  bits outside the group mask are ignored.
 * @note Channels outside the group are neither read nor written, so concurrent
 *       updates to them are preserved. With DET enabled an invalid group
 *       reports DIO_E_PARAM_INVALID_GROUP and nothing is written.
 */
void Dio_WriteChannelGroup(const Dio_ChannelGroupType *ChannelGroupIdPtr, Dio_PortLevelType Level);

#ifdef __cplusplus
}
#endif

#endif /* DIO_H */
