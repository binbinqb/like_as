/**
 * @file    ComStack_Types.h
 * @brief   通信栈公共类型（SWS_CommunicationStackTypes 子集）
 *
 * @details PDU 标识/长度、PduInfoType、传输层缓冲区请求返回值。
 *          枚举值固定（BufReq/TP 参数），不可调整顺序。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef COMSTACK_TYPES_H
#define COMSTACK_TYPES_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 宏 ] ============================ */

#define PDU_LENGTH_MAX  (0xFFFFUL)

/* ============================ [ 类型 ] ============================ */

/* @SWS_COMTYPE_00005 */
typedef uint16_t PduIdType;

/* @SWS_COMTYPE_00008 */
typedef uint32_t PduLengthType;

/* @SWS_COMTYPE_00011 */
typedef struct
{
	uint8_t      *SduDataPtr;
	uint8_t      *MetaDataPtr;
	PduLengthType SduLength;
} PduInfoType;

/* @SWS_COMTYPE_00036 */
typedef uint8_t PNCHandleType;

/* @SWS_COMTYPE_00031 */
typedef enum
{
	TP_STMIN,
	TP_BS,
	TP_BC
} TPParameterType;

/* @SWS_COMTYPE_00012 */
typedef enum
{
	BUFREQ_OK,
	BUFREQ_E_NOT_OK,
	BUFREQ_E_BUSY,
	BUFREQ_E_OVFL
} BufReq_ReturnType;

/* @SWS_COMTYPE_00027 */
typedef enum
{
	TP_DATACONF,
	TP_DATARETRY,
	TP_CONFPENDING
} TpDataStateType;

/* @SWS_COMTYPE_00037 */
typedef struct
{
	TpDataStateType TpDataState;
	PduLengthType   TxTpDataCnt;
} RetryInfoType;

/* @SWS_COMTYPE_00038 */
typedef uint8_t NetworkHandleType;

#ifdef __cplusplus
}
#endif

#endif /* COMSTACK_TYPES_H */
