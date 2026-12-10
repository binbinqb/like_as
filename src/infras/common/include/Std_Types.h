/**
 * @file    Std_Types.h
 * @brief   AUTOSAR 标准类型与返回值（SWS_StandardTypes 子集）
 *
 * @details 所有模块共用的基础类型：Std_ReturnType、boolean、定宽整数别名、
 *          版本信息结构。项目内约定：
 *          - `E_OK/E_NOT_OK/E_BUSY` 用本文件定义，不重复定义；
 *          - `boolean` 是 uint8_t，不是 C99 bool（跨模块 ABI 固定）；
 *          - `ARRAY_SIZE` 只用于编译期数组。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef STD_TYPES_H
#define STD_TYPES_H

#include <stdio.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <inttypes.h>
#ifndef STD_NO_ERRNO_H
#include <errno.h>
#endif

#include "Std_Compiler.h"
#include "Modules.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

/** @brief 过渡期兼容：旧 AS 模块 GetVersionInfo 仍引用该宏，P5 清账时移除 */
#define STD_VENDOR_ID_AS    (0x4153u)

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifndef FALSE
#define FALSE   (0u)
#endif
#ifndef TRUE
#define TRUE    (1u)
#endif

/* @SWS_Std_00006 */
#ifndef STATUSTYPEDEFINED
#define STATUSTYPEDEFINED
#define E_OK    0x00u
typedef unsigned char StatusType;
#endif
#define E_NOT_OK    0x01u
#define E_BUSY      0x02u

/* @SWS_Std_00007：物理电平 */
#define STD_HIGH    0x01u
#define STD_LOW     0x00u

/* @SWS_Std_00013：逻辑状态 */
#define STD_ACTIVE  0x01u
#define STD_IDLE    0x00u

/* @SWS_Std_00010 */
#ifndef STD_ON
#define STD_ON      0x01u
#endif
#ifndef STD_OFF
#define STD_OFF     0x00u
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

/* ============================ [ 类型 ] ============================ */

/* @SWS_Std_00005 */
typedef uint8_t Std_ReturnType;
typedef uint8_t boolean;

typedef int8_t   sint8_t;
typedef int16_t  sint16_t;
typedef int32_t  sint32_t;

typedef int8_t   sint8;
typedef uint8_t  uint8;
typedef int16_t  sint16;
typedef uint16_t uint16;
typedef int32_t  sint32;
typedef uint32_t uint32;

typedef uint_fast8_t  uint8f;
typedef uint_fast16_t uint16f;
typedef uint_fast32_t uint32f;
typedef int_fast8_t   sint8f;
typedef int_fast16_t  sint16f;
typedef int_fast32_t  sint32f;

typedef float  float32;
typedef double float64;

/* @SWS_Std_00015 */
typedef struct
{
	uint16_t vendorID;
	uint16_t moduleID;
	uint8_t  sw_major_version;
	uint8_t  sw_minor_version;
	uint8_t  sw_patch_version;
} Std_VersionInfoType;

#ifdef __cplusplus
}
#endif

#endif /* STD_TYPES_H */
