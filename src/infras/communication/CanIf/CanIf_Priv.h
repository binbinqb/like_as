/**
 * @file    CanIf_Priv.h
 * @brief   CAN 接口层私有契约：配置类型与内部回调签名
 *
 * @details 配置表由 `CanIf_Cfg.c` 定义、由本模块读取；应用不直接使用。
 *
 *          配置侧约定：
 *          - `rxPdus[]` 必须按 `canid` 升序（`CanIf.c` 的二分查找依赖它）；
 *          - `txPdus[].hoh` 引用 Can 驱动的 HTH 编号，`CanIf_Cfg.c` 里用宏而不是裸数字；
 *          - 池尺寸默认 0（同步分发）；打开后由 `CanIf_MainFunction_Fast` 重投。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANIF_PRIV_H
#define CANIF_PRIV_H

#include "ComStack_Types.h"
#include "Can_GeneralTypes.h"

/* ============================ [ 宏 ] ============================ */

/** @brief 本模块 DET 上报使用的模块号 */
#define DET_THIS_MODULE_ID  MODULE_ID_CANIF

/** @brief RX 缓冲池条数；0 = 同步分发（要求下层 sdu 在回调返回前有效） */
#ifndef CANIF_RX_PACKET_POOL_SIZE
#define CANIF_RX_PACKET_POOL_SIZE   0u
#endif

/** @brief TX 缓冲池条数；0 = 驱动忙时直接返回 CAN_BUSY 给上层 */
#ifndef CANIF_TX_PACKET_POOL_SIZE
#define CANIF_TX_PACKET_POOL_SIZE   0u
#endif

/* ============================ [ 类型 ] ============================ */

/** @brief 接收指示回调（PduR 或测试替身） */
typedef void (*CanIf_RxIndicationFncType)(PduIdType rxPduId,
                                          const PduInfoType *pdu);

/** @brief 发送确认回调（PduR 或测试替身） */
typedef void (*CanIf_TxConfirmationFncType)(PduIdType txPduId,
                                            Std_ReturnType result);

/** @brief 一条 RX PDU 的配置 */
typedef struct
{
	CanIf_RxIndicationFncType rxInd;    /**< 上层回调 */
	PduIdType                 rxPduId;  /**< 上层 PDU 编号 */
	Can_IdType                canid;    /**< 过滤后的 ID（已与 mask 对齐） */
	Can_IdType                mask;     /**< 软件掩码：canid & mask == entry.canid */
	Can_HwHandleType          hoh;      /**< 来源硬件对象（诊断/镜像用） */
} CanIf_RxPduType;

/** @brief 一条 TX PDU 的配置 */
typedef struct
{
	CanIf_TxConfirmationFncType txConfirm;    /**< 发送完成回调 */
	PduIdType                   txPduId;      /**< 上层 PDU 编号 */
	Can_IdType                  canid;        /**< 静态 ID */
	Can_IdType                 *p_canid;      /**< 动态 ID 存放位置；NULL = 静态 */
	Can_HwHandleType            hoh;          /**< Can 驱动的 HTH */
	uint8_t                     ControllerId; /**< 所属控制器 */
#if CANIF_TX_PACKET_POOL_SIZE > 0
	boolean                     bUseTxPool;   /**< 是否允许进 TX 池（保留字段） */
#endif
} CanIf_TxPduType;

/** @brief 控制器运行上下文（运行期可变） */
typedef struct
{
	CanIf_PduModeType PduMode;  /**< OFFLINE / TX_OFFLINE / ONLINE */
#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
	uint16_t          txTimeoutTimer; /**< 发送超时倒计时（拍） */
#endif
#ifdef USE_MIRROR
	boolean           bMirroringActive; /**< 总线镜像开关 */
#endif
} CanIf_CtrlContextType;

/** @brief 控制器配置（只读） */
typedef struct
{
	const CanIf_RxPduType *rxPdus;      /**< RX 表（按 canid 升序） */
	uint16_t               numOfRxPdus; /**< RX 表长度 */
#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
	uint16_t               txTimerout;  /**< 发送超时门限（拍） */
#endif
} CanIf_CtrlConfigType;

/** @brief CanIf 配置 */
struct CanIf_Config_s
{
	const CanIf_TxPduType       *txPdus;       /**< TX PDU 表 */
	CanIf_CtrlContextType       *CtrlContexts; /**< 控制器上下文（可写） */
	const CanIf_CtrlConfigType  *CtrlConfigs;  /**< 控制器配置 */
	uint16_t                     numOfTxPdus;  /**< TX PDU 条数 */
	uint8_t                      numOfCtrls;   /**< 控制器数 */
};

#endif /* CANIF_PRIV_H */
