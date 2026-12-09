/**
 * @file    CanAc.h
 * @brief   CVM0146 CAN 平台访问层的**功能扩展**接口
 *
 * @details AUTOSAR 标准接口在 `Can.h`，配置契约在 `Can_Cfg.h` / `Can_Priv.h`。
 *          本文件只放"标准接口之外、但运行时业务需要"的能力：
 *
 *          | 能力 | 使用方 |
 *          |------|--------|
 *          | bus-off 统计与首次现场 | `can_test.c` 的 `Fault_PollBusOff`（监控 + Dem 上报） |
 *          | bus-off 实时状态 | 同上，用于区分"发生过"与"此刻仍在" |
 *          | 现场清零 | 验收工具（清故障表） |
 *
 *          @note 调试类接口（寄存器快照/发帧探针/接收状态）在 `CanAc_Dbg.h`，
 *                与功能面分开；它们由 `CANAC_DEBUG_SUPPORT` 控制编译。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANAC_H
#define CANAC_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ bus-off 现场 ] ============================ */

/**
 * @brief bus-off 现场信息
 * @note  只有 `count` 是累计值，其余三项都是**首次** bus-off 那一刻的快照
 *        （`ESR1` 在硬件自动恢复后立刻回到 error-active，事后再读全是 0）。
 */
typedef struct
{
	uint16_t count;     /**< 累计 bus-off 次数（饱和 0xFFFF，不回零） */
	uint8_t  fltConf;   /**< 首次发生时的 FLTCONF：0=error active, 1=error passive, 2=bus-off */
	uint8_t  errBits;   /**< 首次发生时观察到的错误类型，取值见 `CAN_BUSOFF_ERR_*` */
} Can_BusOffInfoType;

#define CAN_BUSOFF_ERR_BIT1     (0x01u)  /**< bit1 错误 */
#define CAN_BUSOFF_ERR_BIT0     (0x02u)  /**< bit0 错误 */
#define CAN_BUSOFF_ERR_ACK      (0x04u)  /**< ACK 错误（总线上没有其它节点应答） */
#define CAN_BUSOFF_ERR_CRC      (0x08u)  /**< CRC 错误 */
#define CAN_BUSOFF_ERR_FORM     (0x10u)  /**< 格式错误 */
#define CAN_BUSOFF_ERR_STUFF    (0x20u)  /**< 填充错误 */

/**
 * @brief 取某通道的 bus-off 统计与首次快照
 * @param[in]  controller 通道号
 * @param[out] info       输出结构；通道号越界或 `info` 为 NULL 时不写
 * @retval true  已填充
 * @retval false 参数非法
 */
bool CanAc_GetBusOffInfo(uint8_t controller, Can_BusOffInfoType *info);

/**
 * @brief 控制器**当前**是否处于 bus-off
 * @note  读实时 `ESR1.FLTCONF`；硬件开了自动恢复，正常情况下几毫秒后变回 false
 */
bool CanAc_IsBusOff(uint8_t controller);

/**
 * @brief 清零 bus-off 计数与快照
 * @warning 会清掉唯一的现场证据，只在验收工具要求"从零开始"时用
 */
void CanAc_ClearBusOffInfo(uint8_t controller);

#ifdef __cplusplus
}
#endif

#endif /* CANAC_H */
