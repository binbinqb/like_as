/**
 * @file    Std_Critical.h
 * @brief   临界区宏（关中断/恢复）
 *
 * @details 用法固定为成对出现：
 *          @code
 *          EnterCritical();
 *          ... 临界区 ...
 *          ExitCritical();
 *          @endcode
 *          宏展开采用"EnterCritical 打开 do 块、ExitCritical 关闭"的写法，
 *          所以两个宏必须配对，不能在中间 return。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef STD_CRITICAL_H
#define STD_CRITICAL_H

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#ifndef DISABLE_STD_CRITICAL_DEF
#define EnterCritical() \
	do { \
	imask_t imask = Std_EnterCritical()

#define InterLeaveCritical() Std_ExitCritical(imask)
#define InterEnterCritical() imask = Std_EnterCritical()

#define ExitCritical() \
	Std_ExitCritical(imask); \
	} \
	while (0)
#endif

/* ============================ [ 类型 ] ============================ */

typedef unsigned int imask_t;

/* ============================ [ 接口 ] ============================ */

/** @brief 关中断并返回之前的屏蔽字（平台实现） */
imask_t Std_EnterCritical(void);

/** @brief 恢复屏蔽字（平台实现） */
void Std_ExitCritical(imask_t mask);

#ifdef __cplusplus
}
#endif

#endif /* STD_CRITICAL_H */
