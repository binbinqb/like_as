/**
 * @file    CanTrcv_Cfg.h
 * @brief   CAN 收发器配置：每通道的 STB 引脚与正常态电平
 *
 * @details 这是**层配置**：CanTrcv 只认引脚，不认 CAN 通道的波特率/邮箱。
 *          当前手写；后续由配置工具从通信矩阵生成（见配置组织方案）。
 *
 * @note   TJA1044 极性：STB 低 = NORMAL，高 = STANDBY/SLEEP。
 *
 * @author  binbina
 * @version V1.0.0
 */

#ifndef CANTRCV_CFG_H
#define CANTRCV_CFG_H

#include "CanTrcv.h"
#include "Dio.h"

/** @brief 收发器通道数（与 Can 通道一一对应） */
#define CANTRCV_CFG_NUM_CHANNELS    (2u)

/** @brief 单通道收发器配置 */
typedef struct
{
	Dio_ChannelType stbPin;      /**< STB 引脚 */
	Dio_LevelType   normalLevel; /**< NORMAL 态电平（TJA1044 = STD_LOW） */
} CanTrcv_ChannelCfgType;

/** @brief 收发器驱动配置 */
struct CanTrcv_Config_s
{
	const CanTrcv_ChannelCfgType *channels;
	uint8_t                       numOfChannels;
};

/** @brief 工程配置表（定义在 CanTrcv_Cfg.c） */
extern const CanTrcv_ConfigType CanTrcv_Config;

#endif /* CANTRCV_CFG_H */
