/**
 * @file    Port_Priv.h
 * @brief   Port 私有契约：引脚配置表与平台访问层
 *
 * @details `PORT_PIN_DEF()` 的字段顺序即配置表 ABI（`Port_Cfg.c` 用宏生成表体），
 *          不可调整；`PortAc_PinInit` 由平台层实现（MUX→方向→初始电平）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PORT_PRIV_H
#define PORT_PRIV_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DET_THIS_MODULE_ID  MODULE_ID_PORT

#define PORT_PIN_LEVEL_HIGH ((Port_PinLevelType)STD_HIGH)
#define PORT_PIN_LEVEL_LOW  ((Port_PinLevelType)STD_LOW)

#define PORT_PIN_DEF(pinMode, pinDirection, pinLevel, port, pin, mode) \
	{ \
		PORT_PIN_MODE_##pinMode, PORT_PIN_##pinDirection, PORT_PIN_LEVEL_##pinLevel, \
		(uint8_t)(port), (uint8_t)(pin), (uint8_t)(mode) \
	}

/* ============================ [ 类型 ] ============================ */

typedef uint8_t Port_PinLevelType;

/** @brief 单引脚配置（字段顺序即 ABI） */
typedef struct
{
	Port_PinModeType      pinMode;        /**< 期望的模式（与 Port_SetPinMode 比对） */
	Port_PinDirectionType pinDirection;   /**< IN/OUT/UNUSED */
	Port_PinLevelType     pinLevel;       /**< 输出初始电平 */
	uint8_t               port;           /**< 平台端口号 0=A..4=E */
	uint8_t               pin;            /**< 端口内引脚号 */
	uint8_t               mode;           /**< 厂商 MUX 值：1=GPIO，2..7=ALTn */
} Port_PortPinConfigType;

/** @brief Port 配置表 */
struct Port_Config_s
{
	const Port_PortPinConfigType *portPinConfigs;
	uint16_t                      numOfPortPins;
};

/* ============================ [ 平台访问层 ] ============================ */

/** @brief 配置一根引脚：MUX → 方向 → 初始电平（平台实现） */
void PortAc_PinInit(Port_PinType pinId, const Port_PortPinConfigType *config);

#ifdef __cplusplus
}
#endif

#endif /* PORT_PRIV_H */
