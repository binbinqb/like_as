/**
 * @file    CanTrcv_Cfg.h
 * @brief   CAN 收发器配置：每通道 STB 引脚与正常态电平
 *
 * @generated
 *
 * @details 由 tools/new_config_tool 从 cantrcv.yaml 生成，不要手改。
 *          CanTrcv 驱动只认引脚与电平，不认波特率/邮箱（那些归 Can 层）。
 *
 * @author  binbina
 * @version V2.0.0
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
