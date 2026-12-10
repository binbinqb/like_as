/**
 * @file    Std_Compiler.h
 * @brief   编译器抽象与内存类别宏（SWS_CompilerAbstraction 子集）
 *
 * @details 项目实际只用 GCC（arm-none-eabi），但保留 AUTOSAR 宏名与展开，
 *          避免已写好的模块宏（P2CONST/VAR/FUNC 等）失效。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef STD_COMPILER_H
#define STD_COMPILER_H

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 编译器扩展 ] ============================ */

#ifndef __weak
#define __weak          __attribute__((weak))
#endif
#ifndef __naked
#define __naked         __attribute__((naked))
#endif
#ifndef __packed
#define __packed        __attribute__((__packed__))
#endif
#ifndef __constructor
#define __constructor   __attribute__((constructor))
#endif

#ifndef __offsetof
#ifdef __compiler_offsetof
#define __offsetof(TYPE, MEMBER) __compiler_offsetof(TYPE, MEMBER)
#else
#define __offsetof(TYPE, MEMBER) ((size_t) & ((TYPE *)0)->MEMBER)
#endif
#endif

#ifndef __containerof
#define __containerof(x, s, m) ((s *)((const volatile char *)(x)-__offsetof(s, m)))
#endif

/* 构造器：Host 单测/初始化钩子使用；MCU 上未用 */
#ifndef INITIALIZER
#define INITIALIZER(f) \
	static void f(void) __attribute__((constructor)); \
	static void f(void)
#endif

/* ============================ [ 内存类别（AUTOSAR 兼容） ] ============================ */

/* @SWS_COMPILER_00046 */
#ifndef AUTOMATIC
#define AUTOMATIC
#endif

/* @SWS_COMPILER_00059 */
#ifndef TYPEDEF
#define TYPEDEF
#endif

/* @SWS_COMPILER_00001 */
#ifndef FUNC
#define FUNC(rettype, memclass) memclass rettype
#endif

/* @SWS_COMPILER_00023 */
#ifndef CONSTANT
#define CONSTANT(consttype, memclass) const consttype memclass
#endif

/* @SWS_COMPILER_00013 */
#ifndef P2CONST
#define P2CONST(ptrtype, memclass, ptrclass) const ptrtype memclass *ptrclass
#endif

/* @SWS_COMPILER_00031 */
#ifndef CONSTP2VAR
#define CONSTP2VAR(ptrtype, memclass, ptrclass) ptrtype memclass *const ptrclass
#endif

/* @SWS_COMPILER_00032 */
#ifndef CONSTP2CONST
#define CONSTP2CONST(ptrtype, memclass, ptrclass) const ptrtype memclass *const ptrclass
#endif

/* @SWS_COMPILER_00026 */
#ifndef VAR
#define VAR(vartype, memclass) memclass vartype
#endif

/* @SWS_COMPILER_00006 */
#ifndef P2VAR
#define P2VAR(ptrtype, memclass, ptrclass) ptrtype memclass *ptrclass
#endif

/* @SWS_COMPILER_00039 */
#ifndef P2FUNC
#define P2FUNC(rettype, ptrclass, fctname) rettype (*ptrclass fctname)
#endif

/* ============================ [ 类型 ] ============================ */

typedef void *void_ptr_t;

#ifdef __cplusplus
}
#endif

#endif /* STD_COMPILER_H */
