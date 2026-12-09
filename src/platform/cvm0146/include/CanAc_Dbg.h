/**
 * @file    CanAc_Dbg.h
 * @brief   CVM0146 CAN 平台访问层的**调试接口**（Kconfig 可选编译）
 *
 * @details 只在 `CANAC_DEBUG_SUPPORT=y` 时声明与编译；关闭后调用点也必须
 *          用同一宏保护，否则链接失败（`can_cmd.c`、boot `main.c` 已处理）。
 *
 *          这类接口不参与正常收发路径，只用于 bring-up 与台架现场排查：
 *          - 寄存器快照：判断"帧有没有发出去、错误计数涨没涨"
 *          - 主动发帧探针：把"收不到"拆成"发得出去吗"
 *          - 接收状态：区分"硬件没收到"和"收到了没人取"
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANAC_DBG_H
#define CANAC_DBG_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef CANAC_DEBUG_SUPPORT

/**
 * @brief 打印控制器关键寄存器（bring-up 排查）
 * @details 输出 MCR / CTRL1 / ECR / ESR1 / IMASK / IFLAG
 */
void CanAc_DbgDump(uint8_t controller);

/**
 * @brief 主动发帧探针：看邮箱 CS → 连发 8 帧 → 回读错误计数
 * @note  只能在 `Can_Init()` 之后调用（依赖诊断发送邮箱已配置）
 */
void CanAc_DbgProbe(uint8_t controller);

/**
 * @brief 打印接收侧状态（中断次数 / 累计帧数 / 诊断邮箱 CS / IFLAG1）
 * @note  用于区分"硬件没收到"和"收到了没人取"
 */
void CanAc_DbgStatus(uint8_t controller);

#endif /* CANAC_DEBUG_SUPPORT */

#ifdef __cplusplus
}
#endif

#endif /* CANAC_DBG_H */
