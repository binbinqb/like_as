/**
 * @file    Com_Priv.h
 * @brief   Com 私有契约：信号/I-PDU/组配置与运行上下文
 *
 * @warning 字段顺序即配置表 ABI：`Com_Cfg.c` 是按位置初始化的生成物
 *          （382 条信号、42 条 I-PDU）。改字段名/顺序/条件编译分支会让
 *          整张表静默错位且编译不报错。P4 生成器接管前本布局冻结。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef COM_PRIV_H
#define COM_PRIV_H

#include "ComStack_Types.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_COM
#endif

/* ============================ [ 动作类型 ] ============================ */

#define COM_ACTION_NONE         ((Com_DataActionType)0x00u)
#define COM_ACTION_NOTIFY       ((Com_DataActionType)0x01u)
#define COM_ACTION_REPLACE      ((Com_DataActionType)0x02u)
#define COM_ACTION_SUBSTITUTE   ((Com_DataActionType)0x03u)

/* ============================ [ 字节序 ] ============================ */

#define COM_BIG_ENDIAN      ((Com_SignalEndiannessType)0x00u)
#define COM_LITTLE_ENDIAN   ((Com_SignalEndiannessType)0x01u)
#define COM_OPAQUE          ((Com_SignalEndiannessType)0x02u)

/* ============================ [ 信号类型 ] ============================ */

#define COM_SINT8N  COM_UINT8N

#define COM_SINT8       ((Com_SignalTypeType)0u)
#define COM_UINT8       ((Com_SignalTypeType)1u)
#define COM_SINT16      ((Com_SignalTypeType)2u)
#define COM_UINT16      ((Com_SignalTypeType)3u)
#define COM_SINT32      ((Com_SignalTypeType)4u)
#define COM_UINT32      ((Com_SignalTypeType)5u)
#define COM_UINT8N      ((Com_SignalTypeType)6u)
#define COM_UINT8_DYN   ((Com_SignalTypeType)7u)

#define COM_UPDATE_BIT_NOT_USED ((uint16_t)0xFFFFu)

/* ============================ [ 回调类型 ] ============================ */

typedef void (*Com_CbkTxAckFncType)(void);
typedef void (*Com_CbkTxErrFncType)(void);
typedef void (*Com_CbkTxTOutFncType)(void);
typedef void (*Com_CbkRxAckFncType)(void);
typedef void (*Com_CbkRxTOutFncType)(void);
typedef void (*Com_CbkInvFncType)(void);
typedef void (*Com_CbkCounterErrFncType)(void);
typedef boolean (*Com_RxIpduCalloutFncType)(PduIdType pduId, const PduInfoType *pduInfoPtr);
typedef boolean (*Com_TxIpduCalloutFncType)(PduIdType pduId, const PduInfoType *pduInfoPtr);

typedef uint8_t  Com_DataActionType;
typedef uint8_t  Com_SignalEndiannessType;
typedef uint16_t Com_DataLengthType;
typedef uint8_t  Com_SignalTypeType;

/** @brief I-PDU 组位图（最多 16 组） */
typedef uint16_t Com_GroupMaskType;

/* ============================ [ 信号配置 ] ============================ */

typedef struct
{
	uint16_t timer;
} Com_SignalRxContextType;

typedef struct
{
	Com_SignalRxContextType *context;
#ifdef COM_USE_SIGNAL_RX_INVALID_NOTIFICATION
	Com_CbkInvFncType InvalidNotification;
#endif
#ifdef COM_USE_SIGNAL_RX_NOTIFICATION
	Com_CbkRxAckFncType RxNotification;
#endif
#ifdef COM_USE_SIGNAL_RX_TIMEOUT
	Com_CbkRxTOutFncType RxTOut;
#endif
	const uint8_t        *TimeoutSubstitutionValue;
	uint16_t              FirstTimeout;
	uint16_t              Timeout;
	Com_DataActionType    DataInvalidAction;
	Com_DataActionType    RxDataTimeoutAction;
} Com_SignalRxConfigType;

typedef struct
{
#ifdef COM_USE_SIGNAL_TX_ERROR_NOTIFICATION
	Com_CbkTxErrFncType ErrorNotification;
#endif
#ifdef COM_USE_SIGNAL_TX_NOTIFICATION
	Com_CbkTxAckFncType TxNotification;
#endif
#if !defined(COM_USE_SIGNAL_TX_ERROR_NOTIFICATION) && !defined(COM_USE_SIGNAL_TX_NOTIFICATION)
	uint8_t dummy;   /* 保持 ABI：无通知时结构体不为空 */
#endif
} Com_SignalTxConfigType;

typedef struct
{
#ifdef USE_SHELL
	char *name;
#endif
	void          *ptr;       /**< 报文缓冲 + 起始字节偏移 */
	const void    *initPtr;   /**< 初值地址（组信号时为 shadow） */
#ifdef COM_USE_SIGNAL_CONFIG
	const Com_SignalRxConfigType *rxConfig;
	const Com_SignalTxConfigType *txConfig;
#endif
	Com_SignalIdType        HandleId;
	PduIdType               PduId;        /**< 所属 Com IPdu 下标 */
	uint16_t                BitPosition;  /**< 相对起始字节的位偏移 */
	uint16_t                BitSize;
#ifdef COM_USE_SIGNAL_UPDATE_BIT
	uint16_t                UpdateBit;
#endif
	Com_SignalTypeType      type;
	Com_SignalEndiannessType Endianness;
	boolean                 isGroupSignal;
} Com_SignalConfigType;

/* ============================ [ I-PDU 配置 ] ============================ */

typedef struct
{
	uint16_t timer;
} Com_IPduRxContextType;

typedef struct
{
	Com_IPduRxContextType *context;
#ifdef COM_USE_RX_NOTIFICATION
	Com_CbkRxAckFncType RxNotification;
#endif
#ifdef COM_USE_RX_TIMEOUT
	Com_CbkRxTOutFncType RxTOut;
#endif
#ifdef COM_USE_RX_IPDU_CALLOUT
	Com_RxIpduCalloutFncType RxIpduCallout;
#endif
	uint16_t FirstTimeout;
	uint16_t Timeout;
} Com_IPduRxConfigType;

typedef struct
{
	uint16_t timer;
#ifdef COM_USE_MAIN_FAST
	boolean bTxRetry;   /**< 发送失败后由 Fast 主函数重试 */
#endif
} Com_IPduTxContextType;

typedef struct
{
	Com_IPduTxContextType *context;
#ifdef COM_USE_TX_ERROR_NOTIFICATION
	Com_CbkTxErrFncType ErrorNotification;
#endif
#ifdef COM_USE_TX_NOTIFICATION
	Com_CbkTxAckFncType TxNotification;
#endif
#ifdef COM_USE_TX_IPDU_CALLOUT
	Com_TxIpduCalloutFncType TxIpduCallout;
#endif
	uint16_t  FirstTime;
	uint16_t  CycleTime;
	PduIdType TxPduId;   /**< PduR 路径号（不是 CanIf PDU） */
} Com_IPduTxConfigType;

typedef struct
{
#ifdef USE_SHELL
	char *name;
#endif
	void                          *ptr;      /**< 帧缓冲 */
	Com_DataLengthType            *dynLen;
	const Com_SignalConfigType   **signals;
	const Com_IPduRxConfigType    *rxConfig;
	const Com_IPduTxConfigType    *txConfig;
	Com_GroupMaskType              GroupRefMask;
	Com_DataLengthType             length;
	uint8_t                        numOfSignals;
} Com_IPduConfigType;

/* ============================ [ 全局上下文与总表 ] ============================ */

typedef struct
{
	Com_GroupMaskType GroupStatus;
#ifdef USE_DCM
	Com_DcmComModeType dcmComMode;
#endif
} Com_GlobalContextType;

struct Com_Config_s
{
	const Com_IPduConfigType    *IPduConfigs;
	const Com_SignalConfigType  *SignalConfigs;
	Com_GlobalContextType       *context;
	uint16_t                     numOfIPdus;
	uint16_t                     numOfSignals;
	uint8_t                      numOfGroups;
};

#endif /* COM_PRIV_H */
