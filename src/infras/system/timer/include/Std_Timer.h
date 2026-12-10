/**
 * @file    Std_Timer.h
 * @brief   软件计时接口（微秒时间源 + 起停/超时）
 *
 * @details 时间单位统一为**微秒**（`std_time_t`）；MCU 上默认 32 位
 *          （约 71 分钟回绕），Host 可用 64 位。定时器状态由 `status`
 *          维护：`Std_TimerInit/Set` 装载，`Std_IsTimerTimeout` 查询。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef STD_TIMER_H
#define STD_TIMER_H

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#if !defined(USE_STD_TIME_64) && !defined(USE_STD_TIME_32)
#if defined(linux) || defined(_WIN32)
#define USE_STD_TIME_64
#else
#define USE_STD_TIME_32
#endif
#endif

#if defined(USE_STD_TIME_64)
#define STD_TIME_MAX    ((std_time_t)0xFFFFFFFFFFFFFFFFULL)
#else
#define STD_TIME_MAX    ((std_time_t)0xFFFFFFFFUL)
#endif

/* 性能计时辅助（Host/台架用；MCU 上 printf 由 PRINTF 宏消隐） */
#define PERF_BEGIN() \
	do { \
		Std_TimerType _perfTimer; \
		Std_TimerStart(&_perfTimer)

#define PERF_END(desc) \
		PRINTF("\n%s: cost %.2f ms\n", desc, \
		       (float)Std_GetTimerElapsedTime(&_perfTimer) / 1000.0); \
	} while (0)

#define STD_TIMER_ONE_SECOND        ((std_time_t)1000000u)
#define STD_TIMER_ONE_MILISECOND    ((std_time_t)1000u)

/* ============================ [ 类型 ] ============================ */

#if defined(USE_STD_TIME_64)
typedef uint64_t std_time_t;
#else
typedef uint32_t std_time_t;
#endif

typedef struct
{
	std_time_t time;    /**< 超时目标时刻，单位 us */
	uint8_t    status;  /**< 1=运行中，0=停止 */
} Std_TimerType;

/* ============================ [ 接口 ] ============================ */

/** @brief 当前时间（us） */
std_time_t Std_GetTime(void);

/** @brief 忙等指定微秒 */
void Std_Sleep(std_time_t time);

void Std_TimerStart(Std_TimerType *timer);
void Std_TimerStop(Std_TimerType *timer);
bool Std_IsTimerStarted(Std_TimerType *timer);
std_time_t Std_GetTimerElapsedTime(Std_TimerType *timer);

/** @brief 装载超时值（从当前时刻起算） */
void Std_TimerInit(Std_TimerType *timer, std_time_t timeout);

/** @brief 周期定时：下次超时 = 上次超时 + timeout */
void Std_TimerSet(Std_TimerType *timer, std_time_t timeout);

/** @brief 是否已到超时 */
bool Std_IsTimerTimeout(Std_TimerType *timer);

/** @brief 格式化时间字符串（Host/台架日志用） */
void Std_GetDateTime(char *ts, size_t sz);

#ifdef __cplusplus
}
#endif

#endif /* STD_TIMER_H */
