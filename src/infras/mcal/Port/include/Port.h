/**
 * @file    Port.h
 * @brief   端口驱动公共接口（SWS_Port 子集）
 *
 * @details Port 负责引脚 MUX、方向和初始电平；Dio 只负责读写电平。
 *          配置表在 `Port_Cfg.c`（由 board.yaml 生成），本层不感知厂商寄存器。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PORT_H
#define PORT_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#define PORT_PIN_IN     ((Port_PinDirectionType)0x00u)
#define PORT_PIN_OUT    ((Port_PinDirectionType)0x01u)
/* 只配 MUX（如 CAN TX/RX），不碰 GPIO 方向 */
#define PORT_PIN_UNUSED ((Port_PinDirectionType)0x02u)

#define PORT_PIN_MODE_ADC      ((Port_PinModeType)0u)
#define PORT_PIN_MODE_CAN      ((Port_PinModeType)1u)
#define PORT_PIN_MODE_DIO      ((Port_PinModeType)2u)
#define PORT_PIN_MODE_DIO_GPT  ((Port_PinModeType)3u)
#define PORT_PIN_MODE_DIO_WDG  ((Port_PinModeType)4u)
#define PORT_PIN_MODE_FLEXRAY  ((Port_PinModeType)5u)
#define PORT_PIN_MODE_ICU      ((Port_PinModeType)6u)
#define PORT_PIN_MODE_LIN      ((Port_PinModeType)7u)
#define PORT_PIN_MODE_MEM      ((Port_PinModeType)8u)
#define PORT_PIN_MODE_PWM      ((Port_PinModeType)9u)
#define PORT_PIN_MODE_SPI      ((Port_PinModeType)10u)

/* @SWS_Port_00051 */
#define PORT_E_PARAM_PIN                (0x0Au)
#define PORT_E_DIRECTION_UNCHANGEABLE   (0x0Bu)
#define PORT_E_INIT_FAILED              (0x0Cu)
#define PORT_E_PARAM_INVALID_MODE       (0x0Du)
#define PORT_E_MODE_UNCHANGEABLE        (0x0Eu)
#define PORT_E_UNINIT                   (0x0Fu)
#define PORT_E_PARAM_POINTER            (0x10u)

/* ============================ [ 类型 ] ============================ */

typedef struct Port_Config_s Port_ConfigType;

/* @SWS_Port_00229 */
typedef uint16_t Port_PinType;

/* @SWS_Port_00230 */
typedef uint8_t Port_PinDirectionType;

/* @SWS_Port_00231 */
typedef uint8_t Port_PinModeType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_Port_00140 */
void Port_Init(const Port_ConfigType *configPtr);

/* @SWS_Port_00141 */
void Port_SetPinDirection(Port_PinType pin, Port_PinDirectionType direction);

/* @SWS_Port_00142 */
void Port_RefreshPortDirection(void);

/* @SWS_Port_00145 */
void Port_SetPinMode(Port_PinType pin, Port_PinModeType mode);

#ifdef __cplusplus
}
#endif

#endif /* PORT_H */
