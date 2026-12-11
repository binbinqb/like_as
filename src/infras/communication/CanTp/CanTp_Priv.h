/**
 * @file    CanTp_Priv.h
 * @brief   CanTp 私有契约：通道配置、运行上下文与状态机
 *
 * @details 配置由 `CanTp_Cfg.c` 生成；运行上下文由本模块维护。
 *
 *          @section CANTP_PRIV_STATE 状态机（每通道，收发共用一份上下文）
 *          @code
 *          IDLE
 *           ├─ Transmit(SF) → TX_SF_CONFIRM ─┐
 *           ├─ Transmit(多帧) → TX_FF_CONFIRM → TX_WAIT_FC
 *           │                                   ├─ FC(CTS) → TX_CF_CONFIRM ⇄ TX_CF_GAP
 *           │                                   └─ FC(WAIT/OVFLW) → 重等 N_Bs / 中止
 *           ├─ RxIndication(FF) → RX_WAIT_CF（发 FC CTS，等 CF）→ 收齐
 *           │                    └─ 上层 BUSY → RX_WAIT_FC（发 FC WAIT，逐拍重试申请缓冲）
 *           └─ 任一帧 CanIf 暂时忙 → TX_RETRY（保留缓存帧，等待预算内重发）
 *          @endcode
 *
 *          @section CANTP_PRIV_TIMER 定时器语义
 *          - `timer` / `timerActive`：N_As / N_Bs / N_Cr，单位为主函数拍（10 ms）。
 *            `timerActive` 与 `timer` 分开，这样配置成 0 的 N_x 仍会"下一拍立即到期"，
 *            不会被误当成"未启动"（R0 登记的静默关闭缺陷）。
 *          - `stMinTimer`：STmin，单位为 `CANTP_CFG_FAST_FUNCTION_PERIOD` 的拍数。
 *            状态切换时旧截止必须取消：CF_GAP 只有 STmin 截止，不会拿 N_Bs/N_As
 *            的剩余值把等待中的间隔提前中止。
 *          - `timer` 在 TX_RETRY 里承载"持续忙预算"：受理时装入 N_As，重试不得重装，
 *            耗尽后只上报一次失败。
 *
 *          @section CANTP_PRIV_RESULT 结果码
 *          `lastResult` 记录最近一次会话的结束原因。它不是公共 API，只供 Host 用例
 *          断言内部行为（不新增外部符号）。
 *
 *          @note 帧发送完成确认只有一条来源：CanIf → PduR → `CanTp_TxConfirmation`。
 *                发送流控帧（FC）也会回调到这里，用 `fcPending` 计数区分方向。
 *
 * @author  binbina
 * @version V3.0.0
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

/** @brief 通道配置（字段名与 `CanTp_Cfg.c` 的生成结果一致；顺序即配置 ABI） */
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
	uint8_t                      STmin;             /**< 连续帧最小间隔（ms，回给对端的编码） */
	uint8_t                      BS;                /**< 流控块大小 */
	uint8_t                      N_TA;              /**< 扩展寻址目标地址（不用） */
	uint8_t                      CanTpRxWftMax;     /**< 最多流控等待次数 */
	uint8_t                      LL_DL;             /**< 链路层数据长度（8） */
	uint8_t                      padding;           /**< 帧内填充字节 */
	CanTp_CommunicationType      comType;           /**< 物理/功能 */
} CanTp_ChannelConfigType;

/** @brief 通道状态（枚举值追加在末尾，保持既有取值稳定） */
enum
{
	CANTP_ST_IDLE = 0,
	CANTP_ST_TX_SF_CONFIRM,
	CANTP_ST_TX_FF_CONFIRM,
	CANTP_ST_TX_CF_CONFIRM,
	CANTP_ST_TX_WAIT_FC,
	CANTP_ST_TX_CF_GAP,
	CANTP_ST_TX_RETRY,
	CANTP_ST_RX_WAIT_CF,
	CANTP_ST_RX_WAIT_FC   /**< 接收首帧已到、上层缓冲 BUSY：已回 FC.WAIT，逐拍重试 */
};

/** @brief 最近一次会话结束原因（`lastResult`，供 Host 断言；不新增公共 API） */
#define CANTP_RESULT_NONE           (0u)
#define CANTP_RESULT_OK             (1u)
#define CANTP_RESULT_ERR_N_AS       (2u)   /**< 等发送确认超时 */
#define CANTP_RESULT_ERR_N_BS       (3u)   /**< 等流控超时 */
#define CANTP_RESULT_ERR_N_CR       (4u)   /**< 等连续帧超时 */
#define CANTP_RESULT_ERR_BUS_BUDGET (5u)   /**< 持续 CAN_BUSY，N_As 预算耗尽 */
#define CANTP_RESULT_ERR_SN         (6u)   /**< 连续帧序号错误 */
#define CANTP_RESULT_ERR_FRAME      (7u)   /**< 帧长度/容量非法 */
#define CANTP_RESULT_ERR_UPPER      (8u)   /**< 上层拒绝或拷贝失败 */
#define CANTP_RESULT_ERR_FC         (9u)   /**< 流控帧发送确认失败 */
#define CANTP_RESULT_ERR_CANIF      (10u)  /**< CanIf 硬失败（非 CAN_BUSY） */
#define CANTP_RESULT_ERR_WFT        (11u)  /**< 流控 WAIT 次数超限 */
#define CANTP_RESULT_ERR_FC_OVFLW   (12u)  /**< 对端回 FC.OVFLW */

/** @brief 通道运行上下文 */
typedef struct
{
	PduInfoType    sdu;          /**< 保留：上层数据（发送期间有效） */
	PduLengthType  sduLength;    /**< SDU 长度 */
	PduLengthType  txOffset;     /**< 已发送字节数（只在成功提交后推进） */
	PduLengthType  rxLength;     /**< 已接收字节数 */
	PduLengthType  rxPendingTotal;    /**< FF 因上层 BUSY 暂缓时的完整 SDU 长度 */
	PduLengthType  txCopied;     /**< 当前缓存帧的载荷字节数（成功后才推进偏移） */
	uint16_t       timer;        /**< N_As/N_Bs/N_Cr 倒计时（10 ms 拍） */
	uint16_t       stMinTimer;   /**< STmin 倒计时（Fast 拍） */
	uint8_t        state;        /**< 状态机（CANTP_ST_*） */
	uint8_t        sn;           /**< 下一个连续帧序号 */
	uint8_t        bsCount;      /**< 当前块剩余帧数（0 = 无限制） */
	uint8_t        wftCount;     /**< 已收 WAIT 流控次数 */
	uint8_t        stMinMs;      /**< 收到 FC 后得到的 STmin 名义毫秒数（观测用） */
	uint8_t        stMinTicks;   /**< 收到 FC 后得到的 STmin 折算 Fast 拍数（实际控制） */
	uint8_t        fcPending;    /**< 已发、待确认的流控帧数 */
	uint8_t        fcRetry;      /**< 流控帧发送失败，待重试 */
	uint8_t        retryKind;    /**< 驱动忙重试哪类帧：1=SF 2=FF 3=CF */
	uint8_t        txCached;     /**< 忙重试时帧已取好：重发不再向上取数 */
	uint8_t        timerActive;  /**< 1 = timer 有效；与值分开以支持配置 0（立即到期） */
	uint8_t        rxWaitCount;  /**< 接收侧已发 FC.WAIT 次数（受 CanTpRxWftMax 约束） */
	uint8_t        rxPendingFirstLen; /**< 暂存的首帧载荷长度 */
	uint8_t        lastResult;   /**< 最近一次会话结束原因（CANTP_RESULT_*） */
	uint8_t        rxPendingData[6];  /**< 暂存的首帧载荷（LL_DL-2，经典 CAN） */
} CanTp_ChannelContextType;

/** @brief 配置表 */
struct CanTp_Config_s
{
	const CanTp_ChannelConfigType *channelConfigs;
	CanTp_ChannelContextType      *channelContexts;
	uint8_t                        numOfChannels;
};

#endif /* CANTP_PRIV_H */
