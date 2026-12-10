/**
 * @file    CanTp_Priv.h
 * @brief   CanTp 私有契约：通道配置、运行上下文与状态机
 *
 * @details 配置由 `CanTp_Cfg.c` 生成；运行上下文由本模块维护。
 *
 *          @section CANTP_PRIV_STATE 状态机（每通道）
 *          @code
 *          IDLE
 *           ├─ Transmit(SF) → TX_SF_CONFIRM ─┐
 *           ├─ Transmit(多帧) → TX_FF_CONFIRM → TX_WAIT_FC
 *           │                                   ├─ FC(CTS) → TX_CF_CONFIRM ⇄ TX_CF_GAP
 *           │                                   └─ FC(WAIT/OVFLW) → 重等 / 中止
 *           └─ RxIndication(FF) → RX_WAIT_CF（发 FC CTS，等 CF）→ 收齐
 *          @endcode
 *
 *          @note 帧发送完成确认只有一条来源：CanIf → PduR → `CanTp_TxConfirmation`。
 *                发送流控帧（FC）也会回调到这里，用 `fcPending` 计数区分。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANTP_PRIV_H
#define CANTP_PRIV_H

#include "ComStack_Types.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_CANTP
#endif

/* ============================ [ 类型 ] ============================ */

/** @brief 寻址格式（本实现只用 STANDARD） */
typedef enum
{
	CANTP_EXTENDED,
	CANTP_MIXED,
	CANTP_MIXED29BIT,
	CANTP_NORMALFIXED,
	CANTP_STANDARD
} CanTp_AddressingFormatType;

/** @brief 通信类型 */
typedef uint8_t CanTp_CommunicationType;
#define CANTP_PHYSICAL      ((CanTp_CommunicationType)0u)
#define CANTP_FUNCTIONAL    ((CanTp_CommunicationType)1u)

/** @brief 通道配置（字段名与 `CanTp_Cfg.c` 的生成结果一致） */
typedef struct
{
	uint8_t                     *data;              /**< 帧缓冲（>= LL_DL） */
	CanTp_AddressingFormatType   AddressingFormat;  /**< 寻址格式 */
	PduIdType                    CanIfTxPduId;      /**< 发送 N-PDU 的 CanIf TX PDU */
	PduIdType                    PduR_RxPduId;      /**< 收齐一包后交给 PduR 的路径 */
	PduIdType                    PduR_TxPduId;      /**< 发送完成回给 PduR 的路径 */
	uint16_t                     N_As;              /**< 发送单帧超时（拍） */
	uint16_t                     N_Bs;              /**< 等流控超时（拍） */
	uint16_t                     N_Cr;              /**< 等连续帧超时（拍） */
	uint8_t                      STmin;             /**< 连续帧最小间隔（ms） */
	uint8_t                      BS;                /**< 流控块大小 */
	uint8_t                      N_TA;              /**< 扩展寻址目标地址（不用） */
	uint8_t                      CanTpRxWftMax;     /**< 最多流控等待次数 */
	uint8_t                      LL_DL;             /**< 链路层数据长度（8） */
	uint8_t                      padding;           /**< 帧内填充字节 */
	CanTp_CommunicationType      comType;           /**< 物理/功能 */
} CanTp_ChannelConfigType;

/** @brief 通道状态 */
enum
{
	CANTP_ST_IDLE = 0,
	CANTP_ST_TX_SF_CONFIRM,
	CANTP_ST_TX_FF_CONFIRM,
	CANTP_ST_TX_CF_CONFIRM,
	CANTP_ST_TX_WAIT_FC,
	CANTP_ST_TX_CF_GAP,
	CANTP_ST_TX_RETRY,
	CANTP_ST_RX_WAIT_CF
};

/** @brief 通道运行上下文 */
typedef struct
{
	PduInfoType    sdu;          /**< 上层数据（发送期间有效） */
	PduLengthType  sduLength;    /**< SDU 长度 */
	PduLengthType  txOffset;     /**< 已发送字节数 */
	PduLengthType  rxLength;     /**< 已接收字节数 */
	uint16_t       timer;        /**< N_As/N_Bs/N_Cr 倒计时（10 ms 拍） */
	uint16_t       stMinTimer;   /**< STmin 倒计时（1 ms 拍） */
	uint8_t        state;        /**< 状态机 */
	uint8_t        sn;           /**< 下一个连续帧序号 */
	uint8_t        bsCount;      /**< 当前块剩余帧数（0 = 无限制） */
	uint8_t        wftCount;     /**< 已收 WAIT 流控次数 */
	uint8_t        stMinMs;      /**< 收到 FC 后得到的 STmin（ms） */
	uint8_t        fcPending;    /**< 已发、待确认的流控帧数 */
	uint8_t        fcRetry;      /**< 流控帧发送失败，待重试 */
	uint8_t        retryKind;    /**< 驱动忙重试哪类帧：1=SF 2=FF 3=CF */
	uint8_t        txCached;     /**< 忙重试时帧已取好：重发不再向上取数 */
	PduLengthType  txCopied;     /**< 当前缓存帧的载荷字节数（成功后才推进偏移） */
	uint8_t        lastResult;   /**< 最近一次 PduR 确认结果（调试用） */
} CanTp_ChannelContextType;

/** @brief 配置表 */
struct CanTp_Config_s
{
	const CanTp_ChannelConfigType *channelConfigs;
	CanTp_ChannelContextType      *channelContexts;
	uint8_t                        numOfChannels;
};

#endif /* CANTP_PRIV_H */
