/**
 * @file    CanAc_Local.h
 * @brief   CanAc.c / CanAcDbg.c 之间的内部契约（仅平台层使用）
 *
 * @details 调试代码通过只读访问器取核心状态，不直接引用静态表：
 *          - `CanAc_DriverObj()` 取厂商驱动对象（寄存器基址）
 *          - `CanAc_MsgCount()` / `CanAc_MsgCfg()` 取已翻译的邮箱配置
 *          - 压测计数走 `Platform_CanRx*()`（定义在 CanAc.c）
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANAC_LOCAL_H
#define CANAC_LOCAL_H

#include "Can_Cfg.h"
#include "Can_Priv.h"
#include "Can_HwCfg.h"

#include "platform_priv.h"
#include "platform_cvm0146.h"


/** @brief 单控制器统计支持的最大邮箱号（压测计数数组维度） */
#define CANAC_MAX_MB    (32u)

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 通道号 → 厂商驱动对象；越界返回 NULL */
FlexCanDrvType *CanAc_DriverObj(uint8_t controller);

/** @brief 通道已翻译的邮箱条数；越界返回 0 */
uint8_t CanAc_MsgCount(uint8_t controller);

/** @brief 第 index 条已翻译邮箱配置；越界返回 NULL */
const FlexCanDrv_MsgCfgType *CanAc_MsgCfg(uint8_t controller, uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* CANAC_LOCAL_H */
