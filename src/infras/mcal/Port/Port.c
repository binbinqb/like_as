/**
 * @file    Port.c
 * @brief   Port 驱动实现：初始化、方向/模式变更
 *
 * @details 引脚表来自 `Port_Cfg.c`（board.yaml 生成）；本层只做参数检查与
 *          遍历，真正写 MUX/方向/电平的是平台 `PortAc_PinInit`。
 *          未使用的 SetPinDirection/SetPinMode 通过"复制配置 + 改字段 +
 *          重新初始化"实现，保持 AUTOSAR 语义。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifdef USE_PORT

#include "Port.h"
#include "Port_Cfg.h"
#include "Port_Priv.h"
#include "Det.h"

/* ============================ [ 数据 ] ============================ */

extern const Port_ConfigType Port_Config;

#define PORT_CONFIG (&Port_Config)

/* ============================ [ 内部 ] ============================ */

static Std_ReturnType Port_CheckPin(Port_PinType pin)
{
	if (pin >= PORT_CONFIG->numOfPortPins)
	{
		Det_ReportError(DET_THIS_MODULE_ID, 0u, 0x00u, PORT_E_PARAM_PIN);
		return E_NOT_OK;
	}
	return E_OK;
}

/* ============================ [ 接口 ] ============================ */

void Port_Init(const Port_ConfigType *configPtr)
{
	uint16_t index;

	(void)configPtr;   /* 单配置集：忽略入参，使用编译期 Port_Config */
	for (index = 0u; index < PORT_CONFIG->numOfPortPins; index++)
	{
		PortAc_PinInit((Port_PinType)index, &PORT_CONFIG->portPinConfigs[index]);
	}
}

void Port_SetPinDirection(Port_PinType pin, Port_PinDirectionType direction)
{
	Port_PortPinConfigType config;

	if (E_OK != Port_CheckPin(pin))
	{
		return;
	}
	if ((PORT_PIN_IN != direction) && (PORT_PIN_OUT != direction) &&
	    (PORT_PIN_UNUSED != direction))
	{
		return;
	}

	config = PORT_CONFIG->portPinConfigs[pin];
	config.pinDirection = direction;
	PortAc_PinInit(pin, &config);
}

void Port_RefreshPortDirection(void)
{
	uint16_t index;

	for (index = 0u; index < PORT_CONFIG->numOfPortPins; index++)
	{
		PortAc_PinInit((Port_PinType)index, &PORT_CONFIG->portPinConfigs[index]);
	}
}

void Port_SetPinMode(Port_PinType pin, Port_PinModeType mode)
{
	Port_PortPinConfigType config;

	if (E_OK != Port_CheckPin(pin))
	{
		return;
	}
	/* 只允许切回该脚配置里声明的模式；MUX 值由 board.yaml 决定 */
	if (PORT_CONFIG->portPinConfigs[pin].pinMode != mode)
	{
		Det_ReportError(DET_THIS_MODULE_ID, 0u, 0x03u, PORT_E_PARAM_INVALID_MODE);
		return;
	}

	config = PORT_CONFIG->portPinConfigs[pin];
	PortAc_PinInit(pin, &config);
}

#endif /* USE_PORT */
