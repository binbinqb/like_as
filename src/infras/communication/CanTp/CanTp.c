/**
 * @file    CanTp.c
 * @brief   CAN Transport Layer（ISO 15765-2 子集：单物理通道、经典 CAN）
 *
 * @details 一条通道一台状态机，收发共用一份运行上下文：
 *
 *          | 方向 | 流程 |
 *          |------|------|
 *          | 发送 | `CanTp_Transmit` → SF 或 FF → 等 FC → CF… → 发送完成确认回 PduR |
 *          | 接收 | `CanTp_RxIndication` → SF 直接上交；FF→发 FC CTS→收 CF…→收齐上交 |
 *
 *          @section CANTP_IMPL 实现要点
 *          1. **数据由上层提供**：发送每帧前调 `PduR_CanTpCopyTxData()` 从 Dcm
 *             的响应缓冲取数据，本模块不缓存整包；接收每帧调
 *             `PduR_CanTpCopyRxData()` 交给 Dcm。
 *          2. **发送完成驱动**：状态推进靠 CanIf 的 TX 完成确认；流控帧（FC）
 *             也走同一条确认路径，用 `fcPending` 计数区分方向。FC 的失败确认
 *             必须中止接收会话（不能继续等 CF）。
 *          3. **持续忙预算**：`CanTp_Transmit` 受理时把 N_As 装入预算；CAN_BUSY
 *             重试期间**不重装**，预算耗尽只回一次
 *             `PduR_CanTpTxConfirmation(E_NOT_OK)`，清缓存回 IDLE，下一笔可受理。
 *             帧数据在首次取数后缓存，重发不再向上取数（P6 语义）。
 *          4. **超时边界**：状态切换时先取消旧截止再装新截止。CF_GAP 只由 STmin
 *             计时推进，不会拿 N_Bs/N_As 的残留值抢跑中止。
 *          5. **STmin 时基**：按 ISO 15765-2 解码 0x00–0x7F=ms、0xF1–0xF9=100–900us、
 *             保留值按 0x7F=127ms；换算成 `CanTp_MainFunction_Fast()` 的实际拍数并
 *             向上取整，低分辨率时基下也保证不小于协议下限。
 *          6. **并发**：RX/TX 回调在 CAN 中断上下文里跑，与主函数共享上下文；
 *             `USE_CANTP_CRITICAL` 打开时用短临界区保护状态/定时器的读改写，
 *             CanIf 发送与 PduR 回调一律放在临界区外。
 *
 * @note  未实现：扩展寻址、CAN FD 大帧、取消/改参数（项目未使用）。
 *
 * @author  binbina
 * @version V3.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V2.0.0 | 2026-12-10 | binbina | P6c：SF/FF/CF、FC、N_As/N_Bs/N_Cr、BUSY 缓存重试 |
 * | V3.0.0 | 2026-12-11 | binbina | P7 R1：持续忙预算、STmin 时基、超时边界、长度/容量校验、BUSY→WAIT、FC 失败确认、临界区 |
 */

#include "CanTp.h"
#include "CanTp_Priv.h"
#include "CanTp_Cfg.h"
#include "CanIf.h"
#include "PduR_CanTp.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 常量 ] ============================ */

#define CANTP_PCI_MASK          (0xF0u)
#define CANTP_PCI_SF            (0x00u)
#define CANTP_PCI_FF            (0x10u)
#define CANTP_PCI_CF            (0x20u)
#define CANTP_PCI_FC            (0x30u)
#define CANTP_PCI_FS_MASK       (0x0Fu)

#define CANTP_FS_CTS            (0x00u)
#define CANTP_FS_WAIT           (0x01u)
#define CANTP_FS_OVFLW          (0x02u)

#define CANTP_GET_SN(pci)       ((uint8_t)((pci) & 0x0Fu))
#define CANTP_INC_SN(sn)        ((uint8_t)(((sn) + 1u) & 0x0Fu))

/** @brief 经典 CAN 的 FF_DL 是 12 位：单条 SDU 上限 4095 */
#define CANTP_MAX_SDU_LENGTH    (4095u)

/** @brief 暂存首帧载荷的上限（LL_DL-2，经典 CAN 为 6） */
#define CANTP_FF_DATA_MAX       (6u)

/* ============================ [ 临界区 ] ============================ */

/**
 * @brief 短临界区：只保护上下文状态/定时器的读改写
 *
 * @details `USE_CANTP_CRITICAL` 打开时用平台 `EnterCritical()/ExitCritical()`
 *          （CanIf 也这么做）；关闭时退化为空操作。临界区内**不调用** CanIf
 *          发送或 PduR 回调，避免在关中断期间跑长路径。
 */
#ifdef USE_CANTP_CRITICAL
#include "Std_Critical.h"
#define CANTP_CRITICAL_ENTER()  EnterCritical()
#define CANTP_CRITICAL_EXIT()   ExitCritical()
#else
#define CANTP_CRITICAL_ENTER()  do { } while (0)
#define CANTP_CRITICAL_EXIT()   do { } while (0)
#endif

/* ============================ [ 数据 ] ============================ */

static const CanTp_ConfigType *s_config = NULL;

extern const CanTp_ConfigType CanTp_Config;

/** @brief 取数结果：区分"暂时忙（应重试）"与"硬失败" */
typedef enum
{
	CANTP_FETCH_OK = 0,
	CANTP_FETCH_BUSY,
	CANTP_FETCH_ERROR
} CanTp_FetchResultType;

/* ============================ [ 内部：通用 ] ============================ */

static CanTp_ChannelContextType *CanTp_Context(uint8_t channel)
{
	return &s_config->channelContexts[channel];
}

static const CanTp_ChannelConfigType *CanTp_ChannelCfg(uint8_t channel)
{
	return &s_config->channelConfigs[channel];
}

/** @brief 复位上下文（调用者必须已在临界区内） */
static void CanTp_ResetContext(CanTp_ChannelContextType *context)
{
	(void)memset(context, 0, sizeof(*context));
	context->state = CANTP_ST_IDLE;
	context->lastResult = CANTP_RESULT_NONE;
}

/** @brief 结束发送会话并把结果通知 PduR（回调在临界区外，只通知一次） */
static void CanTp_FinishTx(uint8_t channel, uint8_t resultCode, Std_ReturnType result)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CANTP_CRITICAL_ENTER();
	CanTp_ResetContext(context);
	context->lastResult = resultCode;
	CANTP_CRITICAL_EXIT();

	PduR_CanTpTxConfirmation(config->PduR_TxPduId, result);
}

/** @brief 发送失败：复位并只回一次 E_NOT_OK */
static void CanTp_AbortTx(uint8_t channel, uint8_t resultCode)
{
	CanTp_FinishTx(channel, resultCode, E_NOT_OK);
}

/** @brief 接收失败：复位并只回一次 E_NOT_OK */
static void CanTp_AbortRx(uint8_t channel, uint8_t resultCode)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CANTP_CRITICAL_ENTER();
	CanTp_ResetContext(context);
	context->lastResult = resultCode;
	CANTP_CRITICAL_EXIT();

	PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
}

/** @brief 接收成功：复位并回一次 E_OK */
static void CanTp_FinishRx(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CANTP_CRITICAL_ENTER();
	CanTp_ResetContext(context);
	context->lastResult = CANTP_RESULT_OK;
	CANTP_CRITICAL_EXIT();

	PduR_CanTpRxIndication(config->PduR_RxPduId, E_OK);
}

/** @brief 有界放弃一个接收会话：只复位、不通知上层（上层从未受理） */
static void CanTp_DropRx(uint8_t channel, uint8_t resultCode)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);

	CANTP_CRITICAL_ENTER();
	CanTp_ResetContext(context);
	context->lastResult = resultCode;
	CANTP_CRITICAL_EXIT();
}

/** @brief 状态是否属于发送方向（用于判断迟到的发送确认该不该处理） */
static uint8_t CanTp_IsTxState(uint8_t state)
{
	switch (state)
	{
		case CANTP_ST_TX_SF_CONFIRM:
		case CANTP_ST_TX_FF_CONFIRM:
		case CANTP_ST_TX_CF_CONFIRM:
		case CANTP_ST_TX_WAIT_FC:
		case CANTP_ST_TX_CF_GAP:
		case CANTP_ST_TX_RETRY:
			return 1u;
		default:
			return 0u;
	}
}

/**
 * @brief 组一帧 N-PDU 并交给 CanIf
 * @param[in] channel 通道
 * @param[in] length  有效字节数（其余用 padding 填到 LL_DL）
 * @return CanIf_Transmit 的返回值
 * @note  调用者保证不在临界区内调用本函数。
 */
static Std_ReturnType CanTp_SendFrame(uint8_t channel, uint8_t length)
{
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	uint8_t pos;

	for (pos = length; pos < config->LL_DL; pos++)
	{
		config->data[pos] = config->padding;
	}

	pdu.SduDataPtr = config->data;
	pdu.SduLength = config->LL_DL;
	pdu.MetaDataPtr = NULL;

	return CanIf_Transmit(config->CanIfTxPduId, &pdu);
}

/**
 * @brief 发流控帧（接收方向）并记账
 * @param[in] channel    通道
 * @param[in] flowStatus FC 状态：CTS / WAIT / OVFLW
 * @note  CanIf 发送在临界区外；只有 `fcPending/fcRetry` 的更新在短临界区内。
 */
static void CanTp_SendFlowControl(uint8_t channel, uint8_t flowStatus)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	uint8_t padding;

	config->data[0] = (uint8_t)(CANTP_PCI_FC | flowStatus);
	config->data[1] = config->BS;
	config->data[2] = config->STmin;
	for (padding = 3u; padding < config->LL_DL; padding++)
	{
		config->data[padding] = config->padding;
	}

	/* 流控帧也走 CanIf，其发送完成确认会回到本通道；用计数区分 */
	if (E_OK == CanTp_SendFrame(channel, 3u))
	{
		CANTP_CRITICAL_ENTER();
		context->fcPending++;
		context->fcRetry = 0u;
		CANTP_CRITICAL_EXIT();
	}
	else
	{
		CANTP_CRITICAL_ENTER();
		context->fcRetry = 1u;
		CANTP_CRITICAL_EXIT();
	}
}

/**
 * @brief STmin 编码 → 名义毫秒数（观测用）
 * @param[in] encoded FC 里的 STmin 字节
 * @return 0x00–0x7F 原值；0xF1–0xF9 记 0（亚毫秒）；保留值记 127
 */
static uint8_t CanTp_DecodeStMinMs(uint8_t encoded)
{
	if (encoded <= 0x7Fu)
	{
		return encoded;
	}
	if ((encoded >= 0xF1u) && (encoded <= 0xF9u))
	{
		return 0u;
	}
	return 0x7Fu;
}

/**
 * @brief STmin 编码 → Fast 主函数实际拍数（向上取整，保证协议下限）
 *
 * @details ISO 15765-2 编码：
 *          - 0x00–0x7F：0–127 ms；
 *          - 0xF1–0xF9：100–900 us；
 *          - 0x80–0xF0、0xFA–0xFF：保留值，按 0x7F = 127 ms 处理。
 *
 *          本工程 `CanTp_MainFunction_Fast()` 与 Main 同在 10 ms 周期表里，
 *          所以亚毫秒和非整拍值都向上取整到 1 拍（例如 5 ms → 10 ms、0xF1 →
 *          10 ms、127 ms → 130 ms）。取整只会放大间隔，不会违反最小间隔；
 *          代价是吞吐略降（见 R1 交付说明）。
 *
 * @param[in] encoded FC 里的 STmin 字节
 * @return 需要的 Fast 拍数；0 表示立即发送
 */
static uint8_t CanTp_DecodeStMinTicks(uint8_t encoded)
{
	uint32_t stMinUs;
	uint32_t tickUs;
	uint32_t ticks;

	if (encoded <= 0x7Fu)
	{
		stMinUs = (uint32_t)encoded * 1000u;
	}
	else if ((encoded >= 0xF1u) && (encoded <= 0xF9u))
	{
		stMinUs = (uint32_t)(encoded - 0xF0u) * 100u;
	}
	else
	{
		stMinUs = 127000u;   /* 保留值按 ISO 要求当 0x7F=127 ms */
	}

	if (0u == stMinUs)
	{
		return 0u;
	}

	tickUs = (uint32_t)CANTP_CFG_FAST_FUNCTION_PERIOD * 1000u;
	ticks = (stMinUs + tickUs - 1u) / tickUs;
	if (ticks > 0xFFu)
	{
		ticks = 0xFFu;
	}
	return (uint8_t)ticks;
}

/* ============================ [ 内部：RX ] ============================ */

/**
 * @brief 把一包数据交给 PduR → Dcm（含 StartOfReception/CopyRxData）
 * @note  调用者保证不在临界区内调用本函数。
 */
static Std_ReturnType CanTp_DeliverSdu(uint8_t channel, const uint8_t *data,
                                       PduLengthType length)
{
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	BufReq_ReturnType req;

	pdu.SduDataPtr = (uint8_t *)data;
	pdu.SduLength = length;
	pdu.MetaDataPtr = NULL;

	req = PduR_CanTpStartOfReception(config->PduR_RxPduId, &pdu, length, &bufferSize);
	if (BUFREQ_OK != req)
	{
		/* SF 的"暂时忙"沿用既有策略：静默丢弃，不通知上层、不改变通道状态 */
		return E_NOT_OK;
	}
	if (bufferSize < length)
	{
		return E_NOT_OK;
	}
	req = PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize);
	if (BUFREQ_OK != req)
	{
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
		return E_NOT_OK;
	}

	PduR_CanTpRxIndication(config->PduR_RxPduId, E_OK);
	return E_OK;
}

/** @brief 单帧接收 */
static void CanTp_HandleSf(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	uint8_t sfLength = (uint8_t)(pci & 0x0Fu);
	uint8_t idle;

	/* 通道忙时不打断在途会话；空闲判断用短临界区取一致快照 */
	CANTP_CRITICAL_ENTER();
	idle = (CANTP_ST_IDLE == context->state) ? 1u : 0u;
	CANTP_CRITICAL_EXIT();
	if (0u == idle)
	{
		return;
	}

	/* 容量校验：长度域非 0、不超过 LL_DL-1，且声称长度必须落在本帧内 */
	if ((0u == sfLength) || (sfLength > (uint8_t)(config->LL_DL - 1u)) ||
	    ((PduLengthType)sfLength + 1u > length) ||
	    (length > (PduLengthType)config->LL_DL))
	{
		return;
	}

	(void)CanTp_DeliverSdu(channel, &data[1], sfLength);
}

/**
 * @brief 首帧接收：申请缓冲、发流控、进入等 CF
 *
 * @details 上层 `StartOfReception` 返回 `BUFREQ_E_BUSY` 时保留首帧数据并回
 *          FC.WAIT，由主函数逐拍重试申请缓冲（`CANTP_ST_RX_WAIT_FC`）；
 *          只有 `BUFREQ_E_OVFL` 才回 FC.OVFLW。
 */
static void CanTp_HandleFf(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	PduLengthType total;
	PduLengthType firstLength;
	BufReq_ReturnType req;
	uint8_t idle;

	CANTP_CRITICAL_ENTER();
	idle = (CANTP_ST_IDLE == context->state) ? 1u : 0u;
	CANTP_CRITICAL_EXIT();
	if (0u == idle)
	{
		return;
	}
	if ((length < 3u) || (length > (PduLengthType)config->LL_DL))
	{
		return;
	}

	total = (((PduLengthType)(pci & 0x0Fu)) << 8) | data[1];
	firstLength = (PduLengthType)(length - 2u);
	if (firstLength > (PduLengthType)(config->LL_DL - 2u))
	{
		firstLength = (PduLengthType)(config->LL_DL - 2u);
	}
	if (firstLength > (PduLengthType)CANTP_FF_DATA_MAX)
	{
		firstLength = (PduLengthType)CANTP_FF_DATA_MAX;
	}
	if (total <= firstLength)
	{
		return;   /* 首帧长度非法（应走 SF） */
	}

	pdu.SduDataPtr = (uint8_t *)&data[2];
	pdu.SduLength = firstLength;
	pdu.MetaDataPtr = NULL;

	req = PduR_CanTpStartOfReception(config->PduR_RxPduId, &pdu, total, &bufferSize);
	if (BUFREQ_E_BUSY == req)
	{
		/* 保留首帧数据、回 WAIT，由主函数重试申请缓冲（不丢会话） */
		CANTP_CRITICAL_ENTER();
		context->state = CANTP_ST_RX_WAIT_FC;
		context->rxPendingTotal = total;
		context->rxPendingFirstLen = (uint8_t)firstLength;
		(void)memcpy(context->rxPendingData, &data[2], (size_t)firstLength);
		context->rxWaitCount = 1u;
		context->timer = 0u;
		context->timerActive = 0u;
		context->stMinTimer = 0u;
		CANTP_CRITICAL_EXIT();
		CanTp_SendFlowControl(channel, CANTP_FS_WAIT);
		return;
	}
	if (BUFREQ_OK != req)
	{
		/* 拒绝/溢出：回 OVFLW 并复位（会话从未被上层受理，不通知 RxIndication） */
		CanTp_SendFlowControl(channel, CANTP_FS_OVFLW);
		CanTp_DropRx(channel, (BUFREQ_E_OVFL == req) ? CANTP_RESULT_ERR_FRAME
		                                             : CANTP_RESULT_ERR_UPPER);
		return;
	}
	if (bufferSize < total)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_OVFLW);
		CanTp_DropRx(channel, CANTP_RESULT_ERR_FRAME);
		return;
	}

	req = PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize);
	if (BUFREQ_OK != req)
	{
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
		CanTp_DropRx(channel, CANTP_RESULT_ERR_UPPER);
		return;
	}

	CANTP_CRITICAL_ENTER();
	context->state = CANTP_ST_RX_WAIT_CF;
	context->rxLength = firstLength;
	context->sduLength = total;
	context->sn = 1u;
	context->wftCount = 0u;
	context->bsCount = config->BS;
	context->timer = config->N_Cr;
	context->timerActive = 1u;
	context->stMinTimer = 0u;
	CANTP_CRITICAL_EXIT();

	CanTp_SendFlowControl(channel, CANTP_FS_CTS);
}

/**
 * @brief 接收侧缓冲等待重试：上层 BUSY 时每个主函数拍重试一次申请
 * @note  本状态没有 N_x 截止；发送端每次收到 FC.WAIT 后按自己的 N_Bs 等待，
 *        接收端最多发 `CanTpRxWftMax` 个 WAIT，超过后放弃会话（不通知上层）。
 */
static void CanTp_RetryRxBuffer(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	PduLengthType total;
	uint8_t firstLength;
	uint8_t pending[CANTP_FF_DATA_MAX];
	uint8_t state;
	uint8_t giveUp = 0u;
	uint8_t started = 0u;
	BufReq_ReturnType req;

	/* 与中断上下文共享：先取一致快照 */
	CANTP_CRITICAL_ENTER();
	state = context->state;
	total = context->rxPendingTotal;
	firstLength = context->rxPendingFirstLen;
	(void)memcpy(pending, context->rxPendingData, sizeof(pending));
	CANTP_CRITICAL_EXIT();
	if (CANTP_ST_RX_WAIT_FC != state)
	{
		return;
	}
	if (firstLength > (uint8_t)sizeof(pending))
	{
		firstLength = (uint8_t)sizeof(pending);
	}

	pdu.SduDataPtr = pending;
	pdu.SduLength = firstLength;
	pdu.MetaDataPtr = NULL;

	req = PduR_CanTpStartOfReception(config->PduR_RxPduId, &pdu, total, &bufferSize);
	if (BUFREQ_E_BUSY == req)
	{
		CANTP_CRITICAL_ENTER();
		context->rxWaitCount++;
		if (context->rxWaitCount > config->CanTpRxWftMax)
		{
			giveUp = 1u;
			CanTp_ResetContext(context);
			context->lastResult = CANTP_RESULT_ERR_WFT;
		}
		CANTP_CRITICAL_EXIT();
		if (0u == giveUp)
		{
			CanTp_SendFlowControl(channel, CANTP_FS_WAIT);
		}
		return;
	}
	if (BUFREQ_OK != req)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_OVFLW);
		CanTp_DropRx(channel, CANTP_RESULT_ERR_UPPER);
		return;
	}
	if (bufferSize < total)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_OVFLW);
		CanTp_DropRx(channel, CANTP_RESULT_ERR_FRAME);
		return;
	}

	req = PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize);
	if (BUFREQ_OK != req)
	{
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
		CanTp_DropRx(channel, CANTP_RESULT_ERR_UPPER);
		return;
	}

	CANTP_CRITICAL_ENTER();
	if (CANTP_ST_RX_WAIT_FC == context->state)
	{
		context->state = CANTP_ST_RX_WAIT_CF;
		context->rxLength = firstLength;
		context->sduLength = total;
		context->sn = 1u;
		context->wftCount = 0u;
		context->bsCount = config->BS;
		context->timer = config->N_Cr;
		context->timerActive = 1u;
		context->lastResult = CANTP_RESULT_NONE;
		started = 1u;
	}
	CANTP_CRITICAL_EXIT();

	if (0u != started)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_CTS);
	}
}

/**
 * @brief 连续帧接收
 *
 * @details 序号错和长度错都**立即**中止并回 PduR，不挂 N_Cr 等超时。
 */
static void CanTp_HandleCf(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	PduLengthType remaining;
	PduLengthType copyLength;
	PduLengthType sduLength;
	PduLengthType rxLength;
	uint8_t sn;
	uint8_t active;
	uint8_t stillActive = 0u;
	uint8_t complete = 0u;
	uint8_t needFc = 0u;

	CANTP_CRITICAL_ENTER();
	active = (CANTP_ST_RX_WAIT_CF == context->state) ? 1u : 0u;
	sn = context->sn;
	sduLength = context->sduLength;
	rxLength = context->rxLength;
	CANTP_CRITICAL_EXIT();
	if (0u == active)
	{
		return;
	}
	if ((length < 2u) || (length > (PduLengthType)config->LL_DL))
	{
		CanTp_AbortRx(channel, CANTP_RESULT_ERR_FRAME);
		return;
	}
	if (CANTP_GET_SN(pci) != sn)
	{
		CanTp_AbortRx(channel, CANTP_RESULT_ERR_SN);
		return;
	}

	remaining = sduLength - rxLength;
	copyLength = (PduLengthType)(length - 1u);
	if (copyLength > remaining)
	{
		copyLength = remaining;
	}
	if (copyLength > (PduLengthType)(config->LL_DL - 1u))
	{
		copyLength = (PduLengthType)(config->LL_DL - 1u);
	}
	if (0u == copyLength)
	{
		CanTp_AbortRx(channel, CANTP_RESULT_ERR_FRAME);
		return;
	}

	pdu.SduDataPtr = (uint8_t *)&data[1];
	pdu.SduLength = copyLength;
	pdu.MetaDataPtr = NULL;
	if (BUFREQ_OK != PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize))
	{
		CanTp_AbortRx(channel, CANTP_RESULT_ERR_UPPER);
		return;
	}

	CANTP_CRITICAL_ENTER();
	stillActive = (CANTP_ST_RX_WAIT_CF == context->state) ? 1u : 0u;
	if (0u != stillActive)
	{
		context->rxLength += copyLength;
		context->sn = CANTP_INC_SN(context->sn);
		context->timer = config->N_Cr;
		context->timerActive = 1u;

		if (context->rxLength >= context->sduLength)
		{
			context->state = CANTP_ST_IDLE;
			context->timerActive = 0u;
			context->timer = 0u;
			complete = 1u;
		}
		else if (0u != config->BS)
		{
			/* 按本端 BS 收满一块后，再发一次流控让对端继续 */
			if (0u == context->bsCount)
			{
				context->bsCount = config->BS;
			}
			context->bsCount--;
			if (0u == context->bsCount)
			{
				context->bsCount = config->BS;
				needFc = 1u;
			}
		}
	}
	CANTP_CRITICAL_EXIT();

	if (0u == stillActive)
	{
		/* 外部拷贝期间会话已被主函数中止：丢弃本次提交，不再重复通知 */
		return;
	}
	if (0u != complete)
	{
		CanTp_FinishRx(channel);
		return;
	}
	if (0u != needFc)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_CTS);
	}
}

/* ============================ [ 内部：TX ] ============================ */

/**
 * @brief 从上层取数据
 * @param[out] copied 成功时写入实际取到的字节数
 * @return OK / BUSY（应重试）/ ERROR（硬失败）
 * @note  调用者保证不在临界区内调用本函数。
 */
static CanTp_FetchResultType CanTp_FetchTxData(uint8_t channel, uint8_t *dest,
                                               PduLengthType want, PduLengthType *copied)
{
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	BufReq_ReturnType req;

	pdu.SduDataPtr = dest;
	pdu.SduLength = want;
	pdu.MetaDataPtr = NULL;

	req = PduR_CanTpCopyTxData(config->PduR_TxPduId, &pdu, NULL, &bufferSize);
	if (BUFREQ_E_BUSY == req)
	{
		return CANTP_FETCH_BUSY;
	}
	if (BUFREQ_OK != req)
	{
		return CANTP_FETCH_ERROR;
	}
	*copied = want;
	return CANTP_FETCH_OK;
}

/**
 * @brief 一次帧提交失败（CanIf 暂时忙或上层暂未取好）→ 进入重试
 *
 * @details **不重装 N_As**：受理时装入的预算继续倒计时；只有当前状态没有
 *          有效截止（例如 CF_GAP 刚结束、该帧首次尝试）时才为它装一份新预算。
 * @param[in] channel   通道
 * @param[in] retryKind 1=SF 2=FF 3=CF
 */
static void CanTp_ScheduleRetry(uint8_t channel, uint8_t retryKind)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CANTP_CRITICAL_ENTER();
	context->state = CANTP_ST_TX_RETRY;
	context->retryKind = retryKind;
	if (0u == context->timerActive)
	{
		context->timer = config->N_As;
		context->timerActive = 1u;
	}
	CANTP_CRITICAL_EXIT();
}

/** @brief 发送下一帧连续帧 */
static void CanTp_SendCf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType remaining = context->sduLength - context->txOffset;
	PduLengthType want;
	PduLengthType copied = 0u;
	Std_ReturnType canRet;
	CanTp_FetchResultType fetch;

	if (0u == remaining)
	{
		/* 防御：偏移已到末尾却还要求发 CF，按完成处理 */
		CanTp_FinishTx(channel, CANTP_RESULT_OK, E_OK);
		return;
	}

	want = remaining;
	if (want > (PduLengthType)(config->LL_DL - 1u))
	{
		want = (PduLengthType)(config->LL_DL - 1u);
	}

	/* 忙重试：帧已在上一次取好（txCached），直接重发同一帧，
	 * 不能再次向上取数（上层 Dcm 的 TxIndex 不可回退），也不推进 SN。 */
	if (0u == context->txCached)
	{
		fetch = CanTp_FetchTxData(channel, &config->data[1], want, &copied);
		if (CANTP_FETCH_BUSY == fetch)
		{
			CanTp_ScheduleRetry(channel, 3u);
			return;
		}
		if (CANTP_FETCH_ERROR == fetch)
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_UPPER);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_CF | context->sn);
		context->txCached = 1u;
	}

	canRet = CanTp_SendFrame(channel, (uint8_t)(1u + context->txCopied));
	CANTP_CRITICAL_ENTER();
	if (E_OK == canRet)
	{
		/* 成功提交后才推进偏移/SN */
		context->txOffset += context->txCopied;
		context->sn = CANTP_INC_SN(context->sn);
		context->txCached = 0u;
		context->state = CANTP_ST_TX_CF_CONFIRM;
		context->timer = config->N_As;
		context->timerActive = 1u;
		context->stMinTimer = 0u;
	}
	CANTP_CRITICAL_EXIT();

	if (E_OK != canRet)
	{
		if (CAN_BUSY == canRet)
		{
			CanTp_ScheduleRetry(channel, 3u);
		}
		else
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_CANIF);
		}
	}
}

/** @brief 发送首帧（多帧发送入口） */
static void CanTp_SendFf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType want = (PduLengthType)(config->LL_DL - 2u);
	PduLengthType copied = 0u;
	Std_ReturnType canRet;
	CanTp_FetchResultType fetch;

	/* 忙重试：复用上一次已取好的 FF 数据，不重复向上取数。 */
	if (0u == context->txCached)
	{
		fetch = CanTp_FetchTxData(channel, &config->data[2], want, &copied);
		if (CANTP_FETCH_BUSY == fetch)
		{
			CanTp_ScheduleRetry(channel, 2u);
			return;
		}
		if (CANTP_FETCH_ERROR == fetch)
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_UPPER);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_FF |
		                            (uint8_t)((context->sduLength >> 8) & 0x0Fu));
		config->data[1] = (uint8_t)(context->sduLength & 0xFFu);
		context->txCached = 1u;
	}

	canRet = CanTp_SendFrame(channel, (uint8_t)(2u + context->txCopied));
	CANTP_CRITICAL_ENTER();
	if (E_OK == canRet)
	{
		context->txOffset = context->txCopied;
		context->sn = 1u;
		context->txCached = 0u;
		context->state = CANTP_ST_TX_FF_CONFIRM;
		context->timer = config->N_As;
		context->timerActive = 1u;
		context->stMinTimer = 0u;
	}
	CANTP_CRITICAL_EXIT();

	if (E_OK != canRet)
	{
		if (CAN_BUSY == canRet)
		{
			CanTp_ScheduleRetry(channel, 2u);
		}
		else
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_CANIF);
		}
	}
}

/** @brief 发送单帧 */
static void CanTp_SendSf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType length = context->sduLength;
	PduLengthType copied = 0u;
	Std_ReturnType canRet;
	CanTp_FetchResultType fetch;

	/* 忙重试：复用上一次已取好的 SF 数据，不重复向上取数。 */
	if (0u == context->txCached)
	{
		fetch = CanTp_FetchTxData(channel, &config->data[1], length, &copied);
		if (CANTP_FETCH_BUSY == fetch)
		{
			CanTp_ScheduleRetry(channel, 1u);
			return;
		}
		if (CANTP_FETCH_ERROR == fetch)
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_UPPER);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_SF | (uint8_t)(length & 0x07u));
		context->txCached = 1u;
	}

	canRet = CanTp_SendFrame(channel, (uint8_t)(1u + context->txCopied));
	CANTP_CRITICAL_ENTER();
	if (E_OK == canRet)
	{
		context->txOffset = context->txCopied;
		context->txCached = 0u;
		context->state = CANTP_ST_TX_SF_CONFIRM;
		context->timer = config->N_As;
		context->timerActive = 1u;
		context->stMinTimer = 0u;
	}
	CANTP_CRITICAL_EXIT();

	if (E_OK != canRet)
	{
		if (CAN_BUSY == canRet)
		{
			CanTp_ScheduleRetry(channel, 1u);
		}
		else
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_CANIF);
		}
	}
}

/**
 * @brief 处理对端回的流控帧（本端在等 FC）
 *
 * @details 收到 CTS 时**先取消 N_Bs 截止**再装 STmin 截止：CTS 在 N_Bs 最后
 *          一拍到达时，下一次主函数不能拿旧截止把发送中止。
 */
static void CanTp_HandleFc(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	uint8_t flowStatus = (uint8_t)(pci & CANTP_PCI_FS_MASK);
	uint8_t active;
	uint8_t stMinTicks;
	uint8_t stMinMs;
	uint8_t immediateSend = 0u;
	uint8_t abortCode = CANTP_RESULT_NONE;

	CANTP_CRITICAL_ENTER();
	active = (CANTP_ST_TX_WAIT_FC == context->state) ? 1u : 0u;
	CANTP_CRITICAL_EXIT();
	if (0u == active)
	{
		return;
	}
	if ((length < 3u) || (length > (PduLengthType)config->LL_DL))
	{
		return;
	}

	switch (flowStatus)
	{
		case CANTP_FS_CTS:
			stMinTicks = CanTp_DecodeStMinTicks(data[2]);
			stMinMs = CanTp_DecodeStMinMs(data[2]);
			CANTP_CRITICAL_ENTER();
			context->bsCount = data[1];
			context->stMinMs = stMinMs;
			context->stMinTicks = stMinTicks;
			context->wftCount = 0u;
			/* 状态切换：取消旧 N_Bs 截止，按 STmin 装新截止（或立即发） */
			context->timer = 0u;
			context->timerActive = 0u;
			if (stMinTicks > 0u)
			{
				context->state = CANTP_ST_TX_CF_GAP;
				context->stMinTimer = stMinTicks;
			}
			else
			{
				context->stMinTimer = 0u;
				immediateSend = 1u;
			}
			CANTP_CRITICAL_EXIT();
			if (0u != immediateSend)
			{
				CanTp_SendCf(channel);
			}
			break;
		case CANTP_FS_WAIT:
			CANTP_CRITICAL_ENTER();
			context->wftCount++;
			if (context->wftCount > config->CanTpRxWftMax)
			{
				abortCode = CANTP_RESULT_ERR_WFT;
			}
			else
			{
				/* 新的等待周期：取消旧截止，重装 N_Bs */
				context->timer = config->N_Bs;
				context->timerActive = 1u;
			}
			CANTP_CRITICAL_EXIT();
			if (CANTP_RESULT_NONE != abortCode)
			{
				CanTp_AbortTx(channel, abortCode);
			}
			break;
		case CANTP_FS_OVFLW:
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_FC_OVFLW);
			break;
		default:
			/* 非法 FS：忽略，不改状态也不清 N_Bs 截止 */
			break;
	}
}

/* ============================ [ 公共：初始化与版本 ] ============================ */

void CanTp_InitChannel(uint8_t channel)
{
	DET_VALIDATE(NULL != s_config, 0x01, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x01, CANTP_E_PARAM_ID, return);

	CANTP_CRITICAL_ENTER();
	CanTp_ResetContext(CanTp_Context(channel));
	CANTP_CRITICAL_EXIT();
}

void CanTp_Init(const CanTp_ConfigType *config)
{
	uint8_t channel;

	/* 本工程用编译期静态配置：忽略入参，统一用生成表。 */
	(void)config;
	s_config = &CanTp_Config;
	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		CanTp_InitChannel(channel);
	}
}

void CanTp_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x03, CANTP_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CANTP;
	versionInfo->sw_major_version = 3u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}

/* ============================ [ 公共：接收与确认 ] ============================ */

void CanTp_RxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr)
{
	uint8_t channel = (uint8_t)rxPduId;
	uint8_t pci;

	DET_VALIDATE(NULL != s_config, 0x04, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x04, CANTP_E_INVALID_RX_ID, return);
	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x04,
	             CANTP_E_PARAM_POINTER, return);
	DET_VALIDATE(pduInfoPtr->SduLength >= 1u, 0x04, CANTP_E_PARAM_POINTER, return);

	pci = pduInfoPtr->SduDataPtr[0];
	switch (pci & CANTP_PCI_MASK)
	{
		case CANTP_PCI_SF:
			CanTp_HandleSf(channel, pci, pduInfoPtr->SduDataPtr, pduInfoPtr->SduLength);
			break;
		case CANTP_PCI_FF:
			CanTp_HandleFf(channel, pci, pduInfoPtr->SduDataPtr, pduInfoPtr->SduLength);
			break;
		case CANTP_PCI_CF:
			CanTp_HandleCf(channel, pci, pduInfoPtr->SduDataPtr, pduInfoPtr->SduLength);
			break;
		case CANTP_PCI_FC:
			CanTp_HandleFc(channel, pci, pduInfoPtr->SduDataPtr, pduInfoPtr->SduLength);
			break;
		default:
			break;
	}
}

void CanTp_TxConfirmation(PduIdType txPduId, Std_ReturnType result)
{
	uint8_t channel = (uint8_t)txPduId;
	CanTp_ChannelContextType *context;
	const CanTp_ChannelConfigType *config;
	uint8_t state;
	uint8_t isFc = 0u;
	uint8_t complete = 0u;
	uint8_t immediate = 0u;

	DET_VALIDATE(NULL != s_config, 0x05, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x05, CANTP_E_INVALID_TX_ID, return);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);

	CANTP_CRITICAL_ENTER();
	if (context->fcPending > 0u)
	{
		context->fcPending--;
		isFc = 1u;
	}
	state = context->state;
	CANTP_CRITICAL_EXIT();

	if (0u != isFc)
	{
		if (E_NOT_OK == result)
		{
			/* FC 未送达：接收会话无法继续。已受理的会话只通知一次；
			 * 还在等上层缓冲（从未受理）的会话静默放弃。 */
			if (CANTP_ST_RX_WAIT_CF == state)
			{
				CanTp_AbortRx(channel, CANTP_RESULT_ERR_FC);
			}
			else if (CANTP_ST_RX_WAIT_FC == state)
			{
				CanTp_DropRx(channel, CANTP_RESULT_ERR_FC);
			}
			else
			{
				/* 其它状态：迟到的流控确认，忽略 */
			}
		}
		return;
	}

	if (E_NOT_OK == result)
	{
		/* 只有确实在途的发送才通知；空闲/接收方向的迟到失败确认忽略 */
		if (0u != CanTp_IsTxState(state))
		{
			CanTp_AbortTx(channel, CANTP_RESULT_ERR_N_AS);
		}
		return;
	}

	switch (state)
	{
		case CANTP_ST_TX_SF_CONFIRM:
			CanTp_FinishTx(channel, CANTP_RESULT_OK, E_OK);
			break;
		case CANTP_ST_TX_FF_CONFIRM:
			CANTP_CRITICAL_ENTER();
			context->state = CANTP_ST_TX_WAIT_FC;
			context->timer = config->N_Bs;
			context->timerActive = 1u;
			context->stMinTimer = 0u;
			context->wftCount = 0u;
			CANTP_CRITICAL_EXIT();
			break;
		case CANTP_ST_TX_CF_CONFIRM:
			CANTP_CRITICAL_ENTER();
			if (context->txOffset >= context->sduLength)
			{
				context->state = CANTP_ST_IDLE;
				context->timer = 0u;
				context->timerActive = 0u;
				complete = 1u;
			}
			else if ((context->bsCount > 0u) && (0u == --context->bsCount))
			{
				/* 发满一块：取消 N_As 截止，重装 N_Bs 等下一帧 FC */
				context->state = CANTP_ST_TX_WAIT_FC;
				context->timer = config->N_Bs;
				context->timerActive = 1u;
				context->stMinTimer = 0u;
			}
			else if (context->stMinTicks > 0u)
			{
				/* 只装 STmin 截止；下一次主函数不会拿旧截止抢跑 */
				context->state = CANTP_ST_TX_CF_GAP;
				context->timer = 0u;
				context->timerActive = 0u;
				context->stMinTimer = context->stMinTicks;
			}
			else
			{
				/* 立即发下一帧：先清旧截止，发送函数在临界区外 */
				context->timer = 0u;
				context->timerActive = 0u;
				context->stMinTimer = 0u;
				immediate = 1u;
			}
			CANTP_CRITICAL_EXIT();
			if (0u != complete)
			{
				CanTp_FinishTx(channel, CANTP_RESULT_OK, E_OK);
			}
			else if (0u != immediate)
			{
				CanTp_SendCf(channel);
			}
			break;
		default:
			/* 空闲或接收方向的成功确认：忽略 */
			break;
	}
}

Std_ReturnType CanTp_Transmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	uint8_t channel = (uint8_t)txPduId;
	CanTp_ChannelContextType *context;
	const CanTp_ChannelConfigType *config;
	PduLengthType sduLength;
	uint8_t reject = 0u;

	DET_VALIDATE(NULL != s_config, 0x02, CANTP_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x02, CANTP_E_INVALID_TX_ID,
	             return E_NOT_OK);
	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x02,
	             CANTP_E_PARAM_POINTER, return E_NOT_OK);
	/* 0 与 >4095 都拒绝（经典 CAN FF_DL 只有 12 位，不截断） */
	DET_VALIDATE((pduInfoPtr->SduLength > 0u) &&
	             (pduInfoPtr->SduLength <= (PduLengthType)CANTP_MAX_SDU_LENGTH),
	             0x02, CANTP_E_PARAM_POINTER, return E_NOT_OK);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);
	sduLength = pduInfoPtr->SduLength;

	CANTP_CRITICAL_ENTER();
	reject = (CANTP_ST_IDLE != context->state) ? 1u : 0u;
	if ((0u == reject) &&
	    (sduLength > (PduLengthType)(config->LL_DL - 1u)) &&
	    (CANTP_PHYSICAL != config->comType))
	{
		/* 功能寻址只能发单帧：不改上下文，直接拒绝 */
		reject = 1u;
	}
	if (0u == reject)
	{
		CanTp_ResetContext(context);
		context->sduLength = sduLength;
		context->txOffset = 0u;
		context->sn = 1u;
		/* 受理即记录 N_As 截止预算：持续 CAN_BUSY 时由它兜底，重试不重装 */
		context->timer = config->N_As;
		context->timerActive = 1u;
		context->stMinMs = config->STmin;
		context->stMinTicks = 0u;
		/* 先占住状态再调外部发送：首帧取数/CanIf 调用期间若有 RX 中断到达，
		 * 它看到的不是 IDLE，就不会把接收会话插进这笔发送里。 */
		context->state = CANTP_ST_TX_RETRY;
		context->retryKind = (sduLength <= (PduLengthType)(config->LL_DL - 1u)) ? 1u : 2u;
	}
	CANTP_CRITICAL_EXIT();

	if (0u != reject)
	{
		return E_NOT_OK;
	}

	if (sduLength <= (PduLengthType)(config->LL_DL - 1u))
	{
		CanTp_SendSf(channel);
	}
	else
	{
		CanTp_SendFf(channel);
	}

	return (CANTP_ST_IDLE != CanTp_Context(channel)->state) ? E_OK : E_NOT_OK;
}

/* ============================ [ 公共：周期 ] ============================ */

void CanTp_MainFunction_Channel(uint8_t channel)
{
	CanTp_ChannelContextType *context;
	const CanTp_ChannelConfigType *config;
	uint8_t state;
	uint8_t expiredState;
	uint8_t resultCode;
	uint8_t notifyRx;
	uint8_t notifyTx;
	uint8_t fcRetry;

	DET_VALIDATE(NULL != s_config, 0x06, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x06, CANTP_E_PARAM_ID, return);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);

	/* 流控帧发送失败重试：CAN 发送在临界区外 */
	CANTP_CRITICAL_ENTER();
	fcRetry = context->fcRetry;
	CANTP_CRITICAL_EXIT();
	if (0u != fcRetry)
	{
		if (E_OK == CanTp_SendFrame(channel, 3u))
		{
			CANTP_CRITICAL_ENTER();
			context->fcPending++;
			context->fcRetry = 0u;
			CANTP_CRITICAL_EXIT();
		}
	}

	/* 接收侧等上层缓冲：逐拍重试（靠 WFTmax 收敛，不占 N_x） */
	CANTP_CRITICAL_ENTER();
	state = context->state;
	CANTP_CRITICAL_EXIT();
	if (CANTP_ST_RX_WAIT_FC == state)
	{
		CanTp_RetryRxBuffer(channel);
		return;
	}

	/* N_As/N_Bs/N_Cr 倒计时。timerActive 与值分开，0 拍配置同样会立即到期。
	 * 到期判定与上下文复位放在同一个临界区里：否则主函数判定超时后、
	 * 中断里又推进状态，会出现"成功 + 失败"两次通知。 */
	expiredState = CANTP_ST_IDLE;
	resultCode = CANTP_RESULT_NONE;
	notifyRx = 0u;
	notifyTx = 0u;
	CANTP_CRITICAL_ENTER();
	if (0u != context->timerActive)
	{
		if (context->timer > 0u)
		{
			context->timer--;
		}
		if (0u == context->timer)
		{
			context->timerActive = 0u;
			expiredState = context->state;
			if (CANTP_ST_RX_WAIT_CF == expiredState)
			{
				resultCode = CANTP_RESULT_ERR_N_CR;
				notifyRx = 1u;
			}
			else if (CANTP_ST_TX_WAIT_FC == expiredState)
			{
				resultCode = CANTP_RESULT_ERR_N_BS;
				notifyTx = 1u;
			}
			else if ((CANTP_ST_TX_SF_CONFIRM == expiredState) ||
			         (CANTP_ST_TX_FF_CONFIRM == expiredState) ||
			         (CANTP_ST_TX_CF_CONFIRM == expiredState))
			{
				resultCode = CANTP_RESULT_ERR_N_AS;
				notifyTx = 1u;
			}
			else if (CANTP_ST_TX_RETRY == expiredState)
			{
				/* 持续忙预算耗尽：只回一次失败，复位后下一笔可受理 */
				resultCode = CANTP_RESULT_ERR_BUS_BUDGET;
				notifyTx = 1u;
			}
			else
			{
				/* 其它状态没有在途上层会话 */
			}

			if ((0u != notifyRx) || (0u != notifyTx))
			{
				CanTp_ResetContext(context);
				context->lastResult = resultCode;
			}
		}
	}
	CANTP_CRITICAL_EXIT();

	/* 通知在临界区外，且只发一次 */
	if (0u != notifyRx)
	{
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
	}
	else if (0u != notifyTx)
	{
		PduR_CanTpTxConfirmation(config->PduR_TxPduId, E_NOT_OK);
	}
}

void CanTp_MainFunction_ChannelFast(uint8_t channel)
{
	CanTp_ChannelContextType *context;
	uint8_t state;
	uint8_t retryKind;
	uint8_t sendNow = 0u;

	DET_VALIDATE(NULL != s_config, 0x07, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x07, CANTP_E_PARAM_ID, return);

	context = CanTp_Context(channel);

	CANTP_CRITICAL_ENTER();
	state = context->state;
	retryKind = context->retryKind;
	if (CANTP_ST_TX_CF_GAP == state)
	{
		/* CF_GAP 只由 STmin 计时推进 */
		if (context->stMinTimer > 0u)
		{
			context->stMinTimer--;
		}
		sendNow = (0u == context->stMinTimer) ? 1u : 0u;
	}
	else if (CANTP_ST_TX_RETRY == state)
	{
		/* 重发在 Fast 里推进；N_As 预算由主函数倒计时 */
		sendNow = 1u;
	}
	CANTP_CRITICAL_EXIT();

	if (0u == sendNow)
	{
		return;
	}

	if (CANTP_ST_TX_RETRY == state)
	{
		switch (retryKind)
		{
			case 1u:
				CanTp_SendSf(channel);
				break;
			case 2u:
				CanTp_SendFf(channel);
				break;
			default:
				CanTp_SendCf(channel);
				break;
		}
	}
	else
	{
		CanTp_SendCf(channel);
	}
}

void CanTp_MainFunction(void)
{
	uint8_t channel;

	DET_VALIDATE(NULL != s_config, 0x06, CANTP_E_UNINIT, return);
	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		CanTp_MainFunction_Channel(channel);
	}
}

void CanTp_MainFunction_Fast(void)
{
	uint8_t channel;

	DET_VALIDATE(NULL != s_config, 0x07, CANTP_E_UNINIT, return);
	for (channel = 0u; channel < s_config->numOfChannels; channel++)
	{
		CanTp_MainFunction_ChannelFast(channel);
	}
}
