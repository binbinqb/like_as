/**
 * @file    Port.c
 * @brief   Port 驱动实现：初始化、方向/模式变更与方向刷新
 *
 * @details 引脚表来自 `Port_Cfg.c`（board.yaml 生成）；本层只做参数检查与
 *          遍历，真正写 MUX/方向/电平的是平台 `PortAc_PinInit`。
 *          `Port_SetPinDirection` / `Port_RefreshPortDirection` 走方向专用
 *          平台接口（只写 MUX/方向），不重写配置初始电平，运行期 Dio 写的
 *          输出值不会被刷回；`Port_SetPinMode` 仍通过"复制配置 + 重新初始化"
 *          实现，保持 AUTOSAR 语义。
 *          `Port_RefreshPortDirection` 跳过运行期改过方向的脚（SWS_Port_00061）；
 *          当前配置结构没有"方向可变"静态字段，故按运行期事实记录，不改变
 *          配置表 ABI。
 *
 * @author  binbina
 * @version V2.1.0
 */

#ifdef USE_PORT

#include "Port.h"
#include "Port_Cfg.h"
#include "Port_Priv.h"
#include "Det.h"

/* ============================ [ 数据 ] ============================ */

extern const Port_ConfigType Port_Config;

#define PORT_CONFIG (&Port_Config)

/* 容量取配置表规模 `PORT_CFG_NUM_PINS`；若 `Port_Config.numOfPortPins` 配得
 * 更大，越界脚按"未被运行期改向"处理，既不扩表也不越界。 */
#define PORT_RUNTIME_DIR_WORDS  (((PORT_CFG_NUM_PINS) + 31u) / 32u)

/** @brief 运行期改过方向的引脚位图（每 bit 一个脚，脚号即下标） */
static uint32_t s_runtimeDirMask[PORT_RUNTIME_DIR_WORDS];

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

/**
 * @brief Record that a pin direction was changed at runtime.
 * @param[in] pin Port pin index; indices beyond the configured table are ignored.
 */
static void Port_MarkRuntimeDirection(Port_PinType pin)
{
	if (pin < (Port_PinType)PORT_CFG_NUM_PINS)
	{
		s_runtimeDirMask[pin >> 5] |= ((uint32_t)1u << (pin & 0x1Fu));
	}
}

/**
 * @brief Query whether a pin direction was changed at runtime.
 * @param[in] pin Port pin index.
 * @return TRUE when the pin must be excluded from Port_RefreshPortDirection.
 */
static boolean Port_IsRuntimeDirection(Port_PinType pin)
{
	if (pin >= (Port_PinType)PORT_CFG_NUM_PINS)
	{
		return FALSE;
	}
	return (0u != (s_runtimeDirMask[pin >> 5] & ((uint32_t)1u << (pin & 0x1Fu))))
	           ? TRUE : FALSE;
}

/* ============================ [ 接口 ] ============================ */

void Port_Init(const Port_ConfigType *configPtr)
{
	uint16_t index;
	uint16_t word;

	(void)configPtr;   /* 单配置集：忽略入参，使用编译期 Port_Config */

	/* 重新初始化会把方向恢复成配置值，运行期改向记录随之作废 */
	for (word = 0u; word < PORT_RUNTIME_DIR_WORDS; word++)
	{
		s_runtimeDirMask[word] = 0u;
	}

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

	/* 只写方向（平台同时重申 MUX），不写输出电平：运行期切换方向不应把
	 * Dio 已写的电平刷回配置初始值（初始化电平只属于 Port_Init）。 */
	PortAc_SetPinDirection(pin, &config);

	/* 与配置方向不同的调用即"运行期可变方向"的脚：刷新时必须跳过，
	 * 否则会被刷回配置方向（SWS_Port_00061）；标记保持到下一次 Port_Init。 */
	if (direction != PORT_CONFIG->portPinConfigs[pin].pinDirection)
	{
		Port_MarkRuntimeDirection(pin);
	}
}

void Port_RefreshPortDirection(void)
{
	uint16_t index;

	for (index = 0u; index < PORT_CONFIG->numOfPortPins; index++)
	{
		/* 运行期改过方向的脚由应用自己管理，刷新不得覆盖（SWS_Port_00061） */
		if (TRUE == Port_IsRuntimeDirection((Port_PinType)index))
		{
			continue;
		}

		/* 只刷方向：用方向专用接口，不重写配置初始电平，
		 * 运行期 Dio 写过的输出值因此保持（SWS_Port_00060）。 */
		PortAc_SetPinDirection((Port_PinType)index, &PORT_CONFIG->portPinConfigs[index]);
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
