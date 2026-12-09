/**
 * @file    CanAc_Priv.h
 * @brief   CanAc.c 与 CanAcDbg.c 之间的内部契约（私有头，命名对齐 *_Priv.h 惯例）
 *
 * @details 调试文件不直接访问核心的静态表，只通过这里声明的只读访问器取
 *          "驱动对象 / 邮箱条数 / 邮箱条目"。这样核心状态的写入口仍然只有
 *          中断与发送两条路径。
 *
 * @note    本头只给平台层两个 .c 用，不属于 CanIf/应用的接口；应用侧使用
 *          `CanAc.h`（功能扩展）与 `CanAc_Dbg.h`（调试）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANAC_PRIV_H
#define CANAC_PRIV_H

#include "Can_Cfg.h"
#include "Can_Priv.h"
#include "Can_HwCfg.h"
#include "platform_priv.h"
#include "platform_cvm0146.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 压测计数数组维度：覆盖 CAN0 两组中断线用到的最大邮箱号 */
#define CANAC_MAX_MB    (32u)

/** @brief 通道号 → 厂商驱动对象；越界返回 NULL */
FlexCanDrvType *CanAc_DriverObj(uint8_t controller);

/** @brief 已翻译的邮箱条数；越界返回 0 */
uint8_t CanAc_MsgCount(uint8_t controller);

/** @brief 第 index 条已翻译邮箱；越界返回 NULL */
const FlexCanDrv_MsgCfgType *CanAc_MsgCfg(uint8_t controller, uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* CANAC_PRIV_H */
