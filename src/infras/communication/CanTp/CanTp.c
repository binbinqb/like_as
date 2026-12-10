/**
 * @file    CanTp.c
 * @brief   CAN Transport Layer（ISO 15765-2 子集：单物理通道、经典 CAN）
 *
 * @details 一条通道一台状态机，收发共用：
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
 *          2. **发送完成驱动**：`CANTP_USE_TX_CONFIRMATION` 打开时，状态推进靠
 *             CanIf 的 TX 完成确认；流控帧（FC）也走同一条确认路径，用
 *             `fcPending` 计数区分。
 *          3. **超时**：N_As/N_Bs/N_Cr 以 10 ms 主函数拍为单位倒计时；
 *             STmin 用 1 ms 的 Fast 函数等待。
 *
 * @note  未实现：功能寻址、扩展寻址、CAN FD 大帧、取消/改参数（项目未使用）。
 *
 * @author  binbina
 * @version V2.0.0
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

/* ============================ [ 数据 ] ============================ */

static const CanTp_ConfigType *s_config = NULL;

extern const CanTp_ConfigType CanTp_Config;

/* ============================ [ 内部：通用 ] ============================ */

static CanTp_ChannelContextType *CanTp_Context(uint8_t channel)
{
	return &s_config->channelContexts[channel];
}

static const CanTp_ChannelConfigType *CanTp_ChannelCfg(uint8_t channel)
{
	return &s_config->channelConfigs[channel];
}

static void CanTp_ResetChannel(CanTp_ChannelContextType *context)
{
	(void)memset(context, 0, sizeof(*context));
	context->state = CANTP_ST_IDLE;
}

static void CanTp_AbortTx(uint8_t channel, CanTp_ChannelContextType *context,
                          Std_ReturnType result)
{
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CanTp_ResetChannel(context);
	PduR_CanTpTxConfirmation(config->PduR_TxPduId, result);
}

static void CanTp_AbortRx(uint8_t channel, CanTp_ChannelContextType *context,
                          Std_ReturnType result)
{
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);

	CanTp_ResetChannel(context);
	PduR_CanTpRxIndication(config->PduR_RxPduId, result);
}

/**
 * @brief 组一帧 N-PDU 并交给 CanIf
 * @param[in] channel 通道
 * @param[in] length  有效字节数（其余用 padding 填到 LL_DL）
 * @return CanIf_Transmit 的返回值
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

/** @brief 发流控帧（接收方向） */
static void CanTp_SendFlowControl(uint8_t channel, uint8_t flowStatus)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	uint8_t padding;

	config->data[0] = (uint8_t)(CANTP_PCI_FC | flowStatus);
	config->data[1] = (uint8_t)config->BS;
	config->data[2] = (uint8_t)config->STmin;
	for (padding = 3u; padding < config->LL_DL; padding++)
	{
		config->data[padding] = config->padding;
	}

	/* 流控帧也走 CanIf，其发送完成确认会回到本通道；用计数区分 */
	if (E_OK == CanTp_SendFrame(channel, 3u))
	{
		context->fcPending++;
		context->fcRetry = 0u;
	}
	else
	{
		context->fcRetry = 1u;
	}
}

/** @brief STmin 编码 → 毫秒（0xF1..0xF9 的亚毫秒值按 0 处理） */
static uint8_t CanTp_DecodeStMin(uint8_t encoded)
{
	if (encoded <= 0x7Fu)
	{
		return encoded;
	}
	return 0u;
}

/* ============================ [ 内部：RX ] ============================ */

/** @brief 把一包数据交给 PduR → Dcm（含 StartOfReception/CopyRxData） */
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
	uint8_t sfLength = (uint8_t)(pci & 0x0Fu);

	if (CANTP_ST_IDLE != context->state)
	{
		return;
	}
	if ((0u == sfLength) || ((PduLengthType)sfLength + 1u > length))
	{
		return;
	}

	(void)CanTp_DeliverSdu(channel, &data[1], sfLength);
}

/** @brief 首帧接收：申请缓冲、发流控、进入等 CF */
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

	if (CANTP_ST_IDLE != context->state)
	{
		return;
	}
	if (length < 3u)
	{
		return;
	}

	total = (((PduLengthType)(pci & 0x0Fu)) << 8) | data[1];
	firstLength = (PduLengthType)(length - 2u);
	if (firstLength > (PduLengthType)(config->LL_DL - 2u))
	{
		firstLength = (PduLengthType)(config->LL_DL - 2u);
	}
	if (total <= firstLength)
	{
		return;   /* 首帧长度非法 */
	}

	pdu.SduDataPtr = (uint8_t *)&data[2];
	pdu.SduLength = firstLength;
	pdu.MetaDataPtr = NULL;

	req = PduR_CanTpStartOfReception(config->PduR_RxPduId, &pdu, total, &bufferSize);
	if (BUFREQ_OK != req)
	{
		CanTp_SendFlowControl(channel, CANTP_FS_OVFLW);
		CanTp_ResetChannel(context);
		return;
	}
	req = PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize);
	if (BUFREQ_OK != req)
	{
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_NOT_OK);
		CanTp_ResetChannel(context);
		return;
	}

	context->state = CANTP_ST_RX_WAIT_CF;
	context->rxLength = firstLength;
	context->sduLength = total;
	context->sn = 1u;
	context->wftCount = 0u;
	context->bsCount = config->BS;
	context->timer = config->N_Cr;

	CanTp_SendFlowControl(channel, CANTP_FS_CTS);
}

/** @brief 连续帧接收 */
static void CanTp_HandleCf(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduInfoType pdu;
	PduLengthType bufferSize;
	PduLengthType remaining;
	PduLengthType copyLength;

	if (CANTP_ST_RX_WAIT_CF != context->state)
	{
		return;
	}
	if (CANTP_GET_SN(pci) != context->sn)
	{
		CanTp_AbortRx(channel, context, E_NOT_OK);
		return;
	}

	remaining = context->sduLength - context->rxLength;
	copyLength = (PduLengthType)(length - 1u);
	if (copyLength > remaining)
	{
		copyLength = remaining;
	}
	if (copyLength > (PduLengthType)(config->LL_DL - 1u))
	{
		copyLength = (PduLengthType)(config->LL_DL - 1u);
	}

	pdu.SduDataPtr = (uint8_t *)&data[1];
	pdu.SduLength = copyLength;
	pdu.MetaDataPtr = NULL;
	if (BUFREQ_OK != PduR_CanTpCopyRxData(config->PduR_RxPduId, &pdu, &bufferSize))
	{
		CanTp_AbortRx(channel, context, E_NOT_OK);
		return;
	}

	context->rxLength += copyLength;
	context->sn = CANTP_INC_SN(context->sn);
	context->timer = config->N_Cr;

	if (context->rxLength >= context->sduLength)
	{
		context->state = CANTP_ST_IDLE;
		PduR_CanTpRxIndication(config->PduR_RxPduId, E_OK);
		return;
	}

	/* 按本端 BS 收满一块后，再发一次流控让对端继续 */
	if (0u != config->BS)
	{
		if (0u == context->bsCount)
		{
			context->bsCount = config->BS;
		}
		context->bsCount--;
		if (0u == context->bsCount)
		{
			context->bsCount = config->BS;
			CanTp_SendFlowControl(channel, CANTP_FS_CTS);
		}
	}
}

/* ============================ [ 内部：TX ] ============================ */

/** @brief 从上层取数据（失败返回 E_NOT_OK） */
static Std_ReturnType CanTp_FetchTxData(uint8_t channel, uint8_t *dest,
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
	if (BUFREQ_OK != req)
	{
		return E_NOT_OK;
	}
	*copied = want;
	return E_OK;
}

/** @brief 发送下一帧连续帧 */
static void CanTp_SendCf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType remaining = context->sduLength - context->txOffset;
	PduLengthType want;
	PduLengthType copied = 0u;

	want = remaining;
	if (want > (PduLengthType)(config->LL_DL - 1u))
	{
		want = (PduLengthType)(config->LL_DL - 1u);
	}

	/* 忙重试：帧已在上一次取好（txCached），直接重发同一帧，
	 * 不能再次向上取数（上层 Dcm 的 TxIndex 不可回退），也不推进 SN。 */
	if (0u == context->txCached)
	{
		if (E_NOT_OK == CanTp_FetchTxData(channel, &config->data[1], want, &copied))
		{
			CanTp_AbortTx(channel, context, E_NOT_OK);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_CF | context->sn);
		context->txCached = 1u;
	}

	if (E_OK == CanTp_SendFrame(channel, (uint8_t)(1u + context->txCopied)))
	{
		context->txOffset += context->txCopied;
		context->sn = CANTP_INC_SN(context->sn);
		context->txCached = 0u;
		context->state = CANTP_ST_TX_CF_CONFIRM;
		context->timer = config->N_As;
	}
	else
	{
		/* 驱动忙：进入 RETRY，由 1 ms 主函数重发缓存帧，N_As 继续计时 */
		context->state = CANTP_ST_TX_RETRY;
		context->retryKind = 3u;
		context->timer = config->N_As;
	}
}

/** @brief 发送首帧（多帧发送入口） */
static void CanTp_SendFf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType want = (PduLengthType)(config->LL_DL - 2u);
	PduLengthType copied = 0u;

	/* 忙重试：复用上一次已取好的 FF 数据，不重复向上取数。 */
	if (0u == context->txCached)
	{
		if (E_NOT_OK == CanTp_FetchTxData(channel, &config->data[2], want, &copied))
		{
			CanTp_AbortTx(channel, context, E_NOT_OK);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_FF | (uint8_t)((context->sduLength >> 8) & 0x0Fu));
		config->data[1] = (uint8_t)(context->sduLength & 0xFFu);
		context->txCached = 1u;
	}

	if (E_OK == CanTp_SendFrame(channel, (uint8_t)(2u + context->txCopied)))
	{
		context->txOffset = context->txCopied;
		context->sn = 1u;
		context->txCached = 0u;
		context->state = CANTP_ST_TX_FF_CONFIRM;
		context->timer = config->N_As;
	}
	else
	{
		context->state = CANTP_ST_TX_RETRY;
		context->retryKind = 2u;
		context->timer = config->N_As;
	}
}

/** @brief 发送单帧 */
static void CanTp_SendSf(uint8_t channel)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	PduLengthType length = context->sduLength;
	PduLengthType copied = 0u;

	/* 忙重试：复用上一次已取好的 SF 数据，不重复向上取数。 */
	if (0u == context->txCached)
	{
		if (E_NOT_OK == CanTp_FetchTxData(channel, &config->data[1], length, &copied))
		{
			CanTp_AbortTx(channel, context, E_NOT_OK);
			return;
		}
		context->txCopied = copied;
		config->data[0] = (uint8_t)(CANTP_PCI_SF | (uint8_t)(length & 0x07u));
		context->txCached = 1u;
	}

	if (E_OK == CanTp_SendFrame(channel, (uint8_t)(1u + context->txCopied)))
	{
		context->txOffset = context->txCopied;
		context->txCached = 0u;
		context->state = CANTP_ST_TX_SF_CONFIRM;
		context->timer = config->N_As;
	}
	else
	{
		context->state = CANTP_ST_TX_RETRY;
		context->retryKind = 1u;
		context->timer = config->N_As;
	}
}

/** @brief 流控帧处理（本端发送 FC → 对端回 FC） */
static void CanTp_HandleFc(uint8_t channel, uint8_t pci, const uint8_t *data,
                           PduLengthType length)
{
	CanTp_ChannelContextType *context = CanTp_Context(channel);
	const CanTp_ChannelConfigType *config = CanTp_ChannelCfg(channel);
	uint8_t flowStatus = (uint8_t)(pci & CANTP_PCI_FS_MASK);

	if (CANTP_ST_TX_WAIT_FC != context->state)
	{
		return;
	}
	if (length < 3u)
	{
		return;
	}

	switch (flowStatus)
	{
		case CANTP_FS_CTS:
			context->bsCount = data[1];
			context->stMinMs = CanTp_DecodeStMin(data[2]);
			context->wftCount = 0u;
			if (context->stMinMs > 0u)
			{
				context->state = CANTP_ST_TX_CF_GAP;
				context->stMinTimer = context->stMinMs;
			}
			else
			{
				CanTp_SendCf(channel);
			}
			break;
		case CANTP_FS_WAIT:
			context->wftCount++;
			if (context->wftCount > config->CanTpRxWftMax)
			{
				CanTp_AbortTx(channel, context, E_NOT_OK);
			}
			else
			{
				context->timer = config->N_Bs;
			}
			break;
		case CANTP_FS_OVFLW:
			CanTp_AbortTx(channel, context, E_NOT_OK);
			break;
		default:
			break;
	}
}

/* ============================ [ 公共：初始化与版本 ] ============================ */

void CanTp_InitChannel(uint8_t channel)
{
	DET_VALIDATE(NULL != s_config, 0x01, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x01, CANTP_E_PARAM_ID, return);

	CanTp_ResetChannel(CanTp_Context(channel));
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
	versionInfo->sw_major_version = 2u;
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

	DET_VALIDATE(NULL != s_config, 0x05, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x05, CANTP_E_INVALID_TX_ID, return);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);

	if (context->fcPending > 0u)
	{
		context->fcPending--;
		return;
	}
	if (E_NOT_OK == result)
	{
		CanTp_AbortTx(channel, context, E_NOT_OK);
		return;
	}

	switch (context->state)
	{
		case CANTP_ST_TX_SF_CONFIRM:
			CanTp_ResetChannel(context);
			PduR_CanTpTxConfirmation(config->PduR_TxPduId, E_OK);
			break;
		case CANTP_ST_TX_FF_CONFIRM:
			context->state = CANTP_ST_TX_WAIT_FC;
			context->timer = config->N_Bs;
			context->wftCount = 0u;
			break;
		case CANTP_ST_TX_CF_CONFIRM:
			if (context->txOffset >= context->sduLength)
			{
				CanTp_ResetChannel(context);
				PduR_CanTpTxConfirmation(config->PduR_TxPduId, E_OK);
			}
			else if ((context->bsCount > 0u) && (0u == --context->bsCount))
			{
				context->state = CANTP_ST_TX_WAIT_FC;
				context->timer = config->N_Bs;
			}
			else if (context->stMinMs > 0u)
			{
				context->state = CANTP_ST_TX_CF_GAP;
				context->stMinTimer = context->stMinMs;
			}
			else
			{
				CanTp_SendCf(channel);
			}
			break;
		default:
			break;
	}
}

Std_ReturnType CanTp_Transmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	uint8_t channel = (uint8_t)txPduId;
	CanTp_ChannelContextType *context;
	const CanTp_ChannelConfigType *config;

	DET_VALIDATE(NULL != s_config, 0x02, CANTP_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x02, CANTP_E_INVALID_TX_ID,
	             return E_NOT_OK);
	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x02,
	             CANTP_E_PARAM_POINTER, return E_NOT_OK);
	DET_VALIDATE(pduInfoPtr->SduLength > 0u, 0x02, CANTP_E_PARAM_POINTER,
	             return E_NOT_OK);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);
	if (CANTP_ST_IDLE != context->state)
	{
		return E_NOT_OK;   /* 上一包还没发完 */
	}

	context->sduLength = pduInfoPtr->SduLength;
	context->txOffset = 0u;
	context->sn = 1u;
	context->timer = 0u;
	context->stMinMs = config->STmin;

	if (pduInfoPtr->SduLength <= (PduLengthType)(config->LL_DL - 1u))
	{
		CanTp_SendSf(channel);
	}
	else if (CANTP_PHYSICAL == config->comType)
	{
		CanTp_SendFf(channel);
	}
	else
	{
		context->state = CANTP_ST_IDLE;
		return E_NOT_OK;   /* 功能寻址只能发单帧 */
	}

	return (CANTP_ST_IDLE != context->state) ? E_OK : E_NOT_OK;
}

/* ============================ [ 公共：周期 ] ============================ */

void CanTp_MainFunction_Channel(uint8_t channel)
{
	CanTp_ChannelContextType *context;
	const CanTp_ChannelConfigType *config;
	uint8_t expiredState;

	DET_VALIDATE(NULL != s_config, 0x06, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x06, CANTP_E_PARAM_ID, return);

	context = CanTp_Context(channel);
	config = CanTp_ChannelCfg(channel);

	/* 流控帧发送失败：主循环重试（不阻塞其它通道） */
	if ((0u != context->fcRetry) && (E_OK == CanTp_SendFrame(channel, 3u)))
	{
		context->fcRetry = 0u;
		context->fcPending++;
	}

	if (0u == context->timer)
	{
		return;
	}
	if (--context->timer > 0u)
	{
		return;
	}

	expiredState = context->state;
	switch (expiredState)
	{
		case CANTP_ST_RX_WAIT_CF:
			CanTp_AbortRx(channel, context, E_NOT_OK);
			break;
		case CANTP_ST_TX_WAIT_FC:
		case CANTP_ST_TX_SF_CONFIRM:
		case CANTP_ST_TX_FF_CONFIRM:
		case CANTP_ST_TX_CF_CONFIRM:
			CanTp_AbortTx(channel, context, E_NOT_OK);
			break;
		case CANTP_ST_TX_CF_GAP:
		case CANTP_ST_TX_RETRY:
			/* STmin/重试由 Fast 处理；这里只兜底超时 */
			CanTp_AbortTx(channel, context, E_NOT_OK);
			break;
		default:
			break;
	}
}

void CanTp_MainFunction_ChannelFast(uint8_t channel)
{
	CanTp_ChannelContextType *context;

	DET_VALIDATE(NULL != s_config, 0x07, CANTP_E_UNINIT, return);
	DET_VALIDATE(channel < s_config->numOfChannels, 0x07, CANTP_E_PARAM_ID, return);

	context = CanTp_Context(channel);

	if (CANTP_ST_TX_RETRY == context->state)
	{
		switch (context->retryKind)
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
		return;
	}

	if (CANTP_ST_TX_CF_GAP != context->state)
	{
		return;
	}
	if (context->stMinTimer > 0u)
	{
		context->stMinTimer--;
	}
	if (0u == context->stMinTimer)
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
