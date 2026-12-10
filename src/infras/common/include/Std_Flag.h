/**
 * @file    Std_Flag.h
 * @brief   标志位操作宏（置位/清位/查询，带可选临界区）
 *
 * @details 宏参数是左值（如 context->flags），不是指针。临界区由
 *          `USE_STD_FLAG_CRITICAL` 控制，中断与主循环共享标志时才打开。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef STD_FLAG_H
#define STD_FLAG_H

#include "Std_Critical.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#ifdef USE_STD_FLAG_CRITICAL
#define sfEnterCritical()   EnterCritical()
#define sfExitCritical()    ExitCritical()
#else
#define sfEnterCritical()
#define sfExitCritical()
#endif

/** @brief 所有给定位都置位才为真 */
#define Std_IsFlagSet(flag, mask) ((mask) == ((flag) & (mask)))

/** @brief 任一给定位置位即为真 */
#define Std_IsAnyFlagSet(flag, mask) (0u != ((flag) & (mask)))

#define Std_FlagSet(flag, mask) \
	do { \
		sfEnterCritical(); \
		(flag) |= (mask); \
		sfExitCritical(); \
	} while (0)

#define Std_FlagClear(flag, mask) \
	do { \
		sfEnterCritical(); \
		(flag) &= ~(mask); \
		sfExitCritical(); \
	} while (0)

#define Std_FlagClearAndSet(flag, maskClear, maskSet) \
	do { \
		sfEnterCritical(); \
		(flag) &= ~(maskClear); \
		(flag) |= (maskSet); \
		sfExitCritical(); \
	} while (0)

#ifdef __cplusplus
}
#endif

#endif /* STD_FLAG_H */
