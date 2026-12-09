/**
 * @file    Can_Priv.h
 * @brief   CAN 模块私有契约：配置类型 + 平台访问层（AC）接口
 *
 * @details 本文件是驱动与平台之间唯一的约定：
 *
 *          | 内容 | 谁用 |
 *          |------|------|
 *          | 通道 / 上下文 / 配置结构 | `Can_Cfg.c`（数据）、`Can.c`（驱动）、`CanAc.c`（平台） |
 *          | `CanAc_*` 接口声明 | `Can.c` 调用，`CanAc.c` 实现 |
 *
 *          **配置结构字段顺序即 `Can_Cfg.c` 的初始化顺序**；新增字段只能追加在末尾，
 *          否则历史配置表会整体错位。平台相关的邮箱表类型不在这里（见 `Can_HwCfg.h`）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_PRIV_H
#define CAN_PRIV_H

#include "ComStack_Types.h"
#include "Can_GeneralTypes.h"
#include "Dio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

/** @brief `Can_Priv.h` 被包含后，DET 上报使用本模块号 */
#define DET_THIS_MODULE_ID      MODULE_ID_CAN

/** @brief 引脚值"不适用"（该控制引脚不是输出） */
#define CAN_PIN_VALUE_NOT_USED  (0xFFu)

/* ============================ [ 配置类型 ] ============================ */

/** @brief 控制引脚的 Port 标识（`void*`：可指向寄存器基址或 Port 编号） */
typedef void *Can_CtrlPinPortType;

/** @brief 控制引脚的 IO 标识（`void*`：GPIO 引脚描述） */
typedef void *Can_CtrlPinIoType;

/**
 * @brief 收发器/控制器控制引脚
 * @note  `USE_PORT` 未定义时使用；本工程定义 `USE_PORT`，引脚由 Port/Dio 管理，
 *        配置里只存 `Dio_ChannelType`
 */
typedef struct
{
	Can_CtrlPinPortType Port;   /**< 引脚所在 Port 的标识 */
	Can_CtrlPinIoType   Pio;    /**< 引脚自身的标识 */
	uint16_t            Pin;    /**< 引脚号 */
	uint8_t             Mode;   /**< 引脚复用模式 */
	uint8_t             Value;  /**< 初始电平；`CAN_PIN_VALUE_NOT_USED` 表示非输出 */
} Can_CtrlPinType;

/**
 * @brief 单通道运行上下文（驱动运行期改写）
 * @note  状态与收发器模式放在配置里而不是驱动静态变量：CanSM/应用查询时
 *        读的是同一份，不会出现"驱动说 STARTED、查询说 STOPPED"。
 */
typedef struct
{
	CanTrcv_TrcvModeType    trcvMode;   /**< 收发器模式 */
	Can_ControllerStateType state;      /**< 控制器状态 */
#ifdef CAN_USE_CTRL_AC_CONTEXT_TYPE
	Can_CtrlAcContextType   acCtx;      /**< 平台层额外上下文（如需要） */
#endif
} Can_ChannelContextType;

/**
 * @brief 单通道配置
 * @warning 字段顺序即 `Can_Cfg.c` 的初始化顺序，只能追加。
 */
typedef struct
{
	Can_ChannelContextType *context;    /**< 运行上下文 */
#ifndef USE_PORT
	const Can_CtrlPinType  *CtrlPins;   /**< 控制引脚表 */
#endif
#ifdef CAN_USE_CTRL_AC_CONFIG_TYPE
	const Can_CtrlAcConfigType *acCfg;  /**< 平台层额外配置 */
#endif
	uint32_t                baudrate;   /**< 波特率（bps） */
#ifdef USE_PORT
	Dio_ChannelType         TrcvPinSTB; /**< 收发器 STB 引脚 */
#endif
	uint8_t                 samplePoint;/**< 采样点，单位 1% */
	uint8_t                 hwInstanceId;/**< 硬件控制器实例号 */
#ifndef USE_PORT
	uint8_t                 numOfCtrlPins; /**< 控制引脚数 */
	uint8_t                 TrcvPinSTB;    /**< STB 在控制引脚表中的下标 */
#endif
	Dio_LevelType           NormalValueOfTrcvPinSTB; /**< STB 正常态电平 */
#if defined(linux) || defined(_WIN32)
	char                    device[32]; /**< 主机模拟设备名 */
#endif
} Can_ChannelConfigType;

/**
 * @brief 驱动配置
 * @note  `hwIns2ChlMap` 描述"物理控制器实例 → 逻辑通道"的重排；
 *        本工程两路一一对应，但保留字段以支持将来换板。
 */
struct Can_Config_s
{
	const Can_ChannelConfigType *channelConfigs; /**< 通道配置表 */
	const uint8_t               *hwIns2ChlMap;   /**< 硬件实例 → 通道号 */
	uint8_t                      numOfChannels;  /**< 通道数 */
	uint8_t                      sizeOfhwIns2ChlMap; /**< 映射表长度 */
};

/* ============================ [ 数据 ] ============================ */

/** @brief 工程配置表（定义在 `Can_Cfg.c`） */
extern const Can_ConfigType Can_Config;

/* ============================ [ 平台访问接口（由 CanAc.c 实现） ] ============================ */

/*
 * 分工：驱动（Can.c）只管状态机、HTH 校验与 CAN_BUSY 语义；
 * 本组函数只管硬件与厂商 SDK，不包含任何 AUTOSAR 状态判断。
 */

Std_ReturnType CanAc_GlobalInit(const Can_ConfigType *Config);
Std_ReturnType CanAc_GlobalDeInit(const Can_ConfigType *Config);

/** @brief 配置并启动控制器 */
Std_ReturnType CanAc_Init(uint8_t Controller, const Can_ChannelConfigType *config);
/** @brief 停止控制器 */
Std_ReturnType CanAc_DeInit(uint8_t Controller, const Can_ChannelConfigType *config);
/** @brief 进入睡眠 */
Std_ReturnType CanAc_SetSleepMode(uint8_t Controller, const Can_ChannelConfigType *config);

/** @brief 配置控制引脚复用（`USE_PORT` 未定义时使用） */
Std_ReturnType CanAc_SetupPinMode(const Can_CtrlPinType *pin);
/** @brief 写控制引脚电平（`USE_PORT` 未定义时使用） */
Std_ReturnType CanAc_WritePin(const Can_CtrlPinType *pin, uint8_t value);

/** @brief 控制器是否已完成一次完整配置 */
bool CanAc_IsConfigured(uint8_t controller);

/**
 * @brief 硬件发送（占用邮箱、登记确认句柄、触发）
 * @retval CAN_BUSY 该邮箱上一帧尚未发完
 */
Std_ReturnType CanAc_Transmit(uint8_t controller, uint16_t msgBufId,
                              const uint8_t *sdu, uint8_t length,
                              PduIdType swPduHandle);

/** @brief 读错误界定状态（0=active / 1=passive / 2=bus-off） */
bool CanAc_GetFaultConf(uint8_t controller, uint8_t *fltConf);
/** @brief 读收发错误计数 */
bool CanAc_GetErrorCounters(uint8_t controller, uint16_t *rx, uint16_t *tx);
/** @brief 开/关该控制器已启用的邮箱中断 */
bool CanAc_SetInterrupts(uint8_t controller, bool enable);
/** @brief 重配置波特率（本平台不支持运行期重配，返回 `E_NOT_OK`） */
Std_ReturnType CanAc_SetBaudrate(uint8_t controller, uint32_t baudrate,
                                 uint8_t samplePoint);

#ifdef __cplusplus
}
#endif

#endif /* CAN_PRIV_H */
