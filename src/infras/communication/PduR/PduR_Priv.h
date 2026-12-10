/**
 * @file    PduR_Priv.h
 * @brief   PDU Router 私有契约：配置类型与内部路由入口
 *
 * @details 配置表由 `PduR_Cfg.c` 定义；本头只给实现与配置使用。
 *
 *          配置模型（一张表跑完全部路由）：
 *          - `RoutingPaths[pathId]`：一条路由路径，`SrcPduRef` 是发起方端点，
 *            `DestPduRef[]` 是目的方端点数组（当前每条路径 1 个目的）；
 *          - `PduR_PduType`：模块 + 模块侧 PDU 号 + 该模块的 API 表；
 *          - 确认方向永远"往上游走"：`TxConfirmation` 用 `SrcPduRef`。
 *
 * @warning 端点表的下标就是 pathId，CanIf/CanTp 等调用方直接传路由号；
 *          编号必须与 `PduR_Cfg.h` 的 `PDUR_*` 宏一致。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_PRIV_H
#define PDUR_PRIV_H

#include "ComStack_Types.h"
#include "PduR_Cfg.h"

#define DET_THIS_MODULE_ID  MODULE_ID_PDUR

/** @brief 全局配置（定义在 PduR_Cfg.c） */
#define PDUR_CONFIG  (&PduR_Config)

/* ============================ [ 模块枚举 ] ============================ */

/** @brief 参与路由的模块（只列 CAN 链在用的） */
typedef enum
{
	PDUR_MODULE_CANIF,
	PDUR_MODULE_CANTP,
	PDUR_MODULE_CANNM,
	PDUR_MODULE_COM,
	PDUR_MODULE_DCM
} PduR_ModuleType;

/** @brief 一个模块暴露给 PduR 的回调集合（与 AUTOSAR 各层接口一一对应） */
typedef struct
{
	BufReq_ReturnType (*StartOfReception)(PduIdType id, const PduInfoType *info,
	                                      PduLengthType tpSduLength,
	                                      PduLengthType *bufferSizePtr);
	BufReq_ReturnType (*CopyRxData)(PduIdType id, const PduInfoType *info,
	                                PduLengthType *bufferSizePtr);
	void (*TpRxIndication)(PduIdType id, Std_ReturnType result);
	void (*RxIndication)(PduIdType id, const PduInfoType *pduInfoPtr);
	Std_ReturnType (*Transmit)(PduIdType id, const PduInfoType *pduInfoPtr);
	BufReq_ReturnType (*CopyTxData)(PduIdType id, const PduInfoType *info,
	                                const RetryInfoType *retry,
	                                PduLengthType *availableDataPtr);
	void (*TxConfirmation)(PduIdType id, Std_ReturnType result);
} PduR_ApiType;

/** @brief 路由端点：哪个模块的哪个 PDU，走哪套回调 */
typedef struct
{
	PduR_ModuleType     module;
	PduIdType           pduHandleId;
	const PduR_ApiType *api;
} PduR_PduType;

/** @brief 内部发送缓冲（留给网关用；本工程全部为 NULL） */
typedef struct
{
	uint8_t      *data;
	PduLengthType size;
	PduLengthType index;
} PduR_BufferType;

/**
 * @brief 一条路由路径（下标即 pathId）
 * @note  缓冲相关字段保留是为了让配置表可以整体初始化；
 *        本工程不用 PduR 内部缓冲（全部 NULL），实现里也不访问它们。
 */
typedef struct
{
	const PduR_PduType *srcPduRef;
	const PduR_PduType *destPduRef;
	PduR_BufferType    *destTxBufferRef;
	uint8_t            *gwBuffer;
	PduLengthType       gwBufferSize;
	uint16_t            numOfDestPdus;
} PduR_RoutingPathType;

/** @brief 配置表 */
struct PduR_Config_s
{
	const PduR_RoutingPathType *routingPaths;
	uint16_t                    numOfRoutingPaths;
};

/* ============================ [ 内部路由入口 ] ============================ */

extern const PduR_ConfigType PduR_Config;

void PduR_RxIndication(PduIdType pathId, const PduInfoType *pduInfoPtr);
void PduR_TxConfirmation(PduIdType pathId, Std_ReturnType result);
Std_ReturnType PduR_Transmit(PduIdType pathId, const PduInfoType *pduInfoPtr);
Std_ReturnType PduR_TpTransmit(PduIdType pathId, const PduInfoType *pduInfoPtr);
BufReq_ReturnType PduR_StartOfReception(PduIdType pathId, const PduInfoType *info,
                                        PduLengthType tpSduLength,
                                        PduLengthType *bufferSizePtr);
BufReq_ReturnType PduR_CopyRxData(PduIdType pathId, const PduInfoType *info,
                                  PduLengthType *bufferSizePtr);
void PduR_TpRxIndication(PduIdType pathId, Std_ReturnType result);
BufReq_ReturnType PduR_CopyTxData(PduIdType pathId, const PduInfoType *info,
                                  const RetryInfoType *retry,
                                  PduLengthType *availableDataPtr);

#endif /* PDUR_PRIV_H */
