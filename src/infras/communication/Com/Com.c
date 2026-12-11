/**
 * @file    Com.c
 * @brief   Communication 实现：信号打包/解包、I-PDU 组、周期发送与重试
 *
 * @details 发送由 10 ms 主函数按 I-PDU 定时器驱动：到期 → `PduR_ComTransmit`；
 *          发送失败且启用 Fast 主函数时置 `bTxRetry`，由 1 ms 主函数立即重发。
 *          接收由 PduR 回调 `Com_RxIndication` 完成帧拷贝，信号按位偏移/字节序
 *          在 `Com_ReceiveSignal` 时解包。
 *
 *          @note 位打包/解包在本文件内实现（原 Std_Bit 库仅本模块使用），
 *          大端按"bit0=字节0的 MSB"、小端按"bit0=字节0的 LSB"编号；
 *          这是 m10/m23 整帧字节对账的基线，改动必须重跑台架。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Com.h"
#include "Com_Cfg.h"
#include "Com_Priv.h"
#include "PduR_Com.h"
#include "Det.h"
#include "Std_Critical.h"

#include <string.h>

/* ============================ [ 数据 ] ============================ */

extern const Com_ConfigType Com_Config;

#define COM_CONFIG  (&Com_Config)

/* ============================ [ 位操作（原 Std_Bit 语义） ] ============================ */

/** @brief 单 bit 读（LSB-first 字节内编号） */
static boolean comBitGet(const uint8_t *buf, uint16_t bit)
{
	return (((buf[bit >> 3] >> (bit & 0x07u)) & 0x01u) != 0u) ? TRUE : FALSE;
}

static void comBitSet(uint8_t *buf, uint16_t bit)
{
	buf[bit >> 3] |= (uint8_t)(1u << (bit & 0x07u));
}

static void comBitClear(uint8_t *buf, uint16_t bit)
{
	buf[bit >> 3] &= (uint8_t)~(1u << (bit & 0x07u));
}

/**
 * @brief 大端取位
 * @details 起始位 = `bitPos`（相对缓冲起点，MSB-first 计数），信号跨字节
 *          按"高字节在前"拼成整数；实现与 AUTOSAR COM 位布局一致。
 */
static uint32_t comGetBigEndian(const uint8_t *buf, uint16_t bitPos, uint16_t bitSize)
{
	uint16_t lsbIndex = (uint16_t)(((bitPos ^ 0x07u) + bitSize - 1u) ^ 0x07u);
	uint8_t byteCount = (uint8_t)((bitSize + 7u) >> 3);
	const uint8_t *data = buf + (bitPos >> 3);
	uint32_t value = 0u;
	uint32_t mask = 0xFFFFFFFFuL >> (32u - bitSize);
	uint8_t bitShift = (uint8_t)(lsbIndex & 0x07u);
	uint8_t bitsRead;
	uint16_t index;

	for (index = 0u; index < byteCount; index++)
	{
		value = (value << 8u) | data[index];
	}
	bitsRead = (uint8_t)((8u * byteCount) - (7u - (bitPos & 0x07u)));
	if (bitsRead < bitSize)
	{
		value <<= (8u - bitShift);
		value |= (uint32_t)(data[byteCount] >> bitShift);
	}
	else
	{
		value >>= bitShift;
	}
	return value & mask;
}

/** @brief 大端写位（读-改-写，保留信号之外的位） */
static void comSetBigEndian(uint8_t *buf, uint32_t value, uint16_t bitPos, uint16_t bitSize)
{
	uint16_t lsbIndex = (uint16_t)(((bitPos ^ 0x07u) + bitSize - 1u) ^ 0x07u);
	uint8_t byteCount = (uint8_t)((bitSize + 7u) >> 3);
	uint8_t *data = buf + (bitPos >> 3);
	uint8_t bitShift = (uint8_t)(lsbIndex & 0x07u);
	uint32_t mask = 0xFFFFFFFFuL >> (32u - bitSize);
	uint32_t valueMasked = value & mask;
	uint32_t original = 0u;
	uint32_t shiftedValue;
	uint32_t shiftedMask;
	uint32_t merged;
	uint8_t writeBytes;
	uint8_t bitsWritten;
	int16_t index;

	if (bitShift > 0u)
	{
		writeBytes = (uint8_t)((bitSize - (8u - bitShift) + 7u) >> 3);
	}
	else
	{
		writeBytes = byteCount;
	}
	for (index = 0; index < (int16_t)writeBytes; index++)
	{
		original = (original << 8u) | data[index];
	}
	if (bitShift > 0u)
	{
		shiftedValue = valueMasked >> (8u - bitShift);
		shiftedMask = mask >> (8u - bitShift);
	}
	else
	{
		shiftedValue = valueMasked;
		shiftedMask = mask;
	}
	merged = (original & (~shiftedMask)) | shiftedValue;
	for (index = (int16_t)writeBytes - 1; index >= 0; index--)
	{
		data[index] = (uint8_t)(merged & 0xFFu);
		merged >>= 8u;
	}
	if (bitShift > 0u)
	{
		shiftedValue = valueMasked << bitShift;
		shiftedMask = mask << bitShift;
		merged = (data[writeBytes] & (~shiftedMask)) | shiftedValue;
		data[writeBytes] = (uint8_t)(merged & 0xFFu);
	}
	bitsWritten = (uint8_t)((8u * byteCount) - (7u - (bitPos & 0x07u)));
	if (bitsWritten < bitSize)
	{
		original = data[byteCount];
		shiftedValue = valueMasked << bitShift;
		shiftedMask = mask << bitShift;
		merged = (original & (~shiftedMask)) | shiftedValue;
		data[byteCount] = (uint8_t)merged;
	}
}

/** @brief 小端取位：bitPos 是 LSB 位置 */
static uint32_t comGetLittleEndian(const uint8_t *buf, uint16_t bitPos, uint16_t bitSize)
{
	uint8_t bitShift = (uint8_t)(bitPos & 0x07u);
	uint8_t byteCount = (uint8_t)((bitSize + 7u) >> 3);
	const uint8_t *data = buf + (bitPos >> 3);
	uint32_t value = 0u;
	uint32_t mask = 0xFFFFFFFFuL >> (32u - bitSize);
	uint8_t bitsRead;
	int16_t index;

	for (index = (int16_t)byteCount - 1; index >= 0; index--)
	{
		value = (value << 8u) | data[index];
	}
	value >>= bitShift;
	bitsRead = (uint8_t)((8u * byteCount) - bitShift);
	if (bitsRead < bitSize)
	{
		value |= (uint32_t)data[byteCount] << bitsRead;
	}
	return value & mask;
}

/** @brief 小端写位 */
static void comSetLittleEndian(uint8_t *buf, uint32_t value, uint16_t bitPos, uint16_t bitSize)
{
	uint8_t bitShift = (uint8_t)(bitPos & 0x07u);
	uint8_t byteCount = (uint8_t)((bitSize + 7u) >> 3);
	uint8_t *data = buf + (bitPos >> 3);
	uint32_t mask = 0xFFFFFFFFuL >> (32u - bitSize);
	uint32_t valueMasked = value & mask;
	uint32_t original = 0u;
	uint32_t shiftedValue;
	uint32_t shiftedMask;
	uint32_t merged;
	uint8_t bitsWritten;
	int16_t index;

	for (index = (int16_t)byteCount - 1; index >= 0; index--)
	{
		original = (original << 8u) | data[index];
	}
	shiftedValue = valueMasked << bitShift;
	shiftedMask = ~(mask << bitShift);
	merged = (original & shiftedMask) | shiftedValue;
	for (index = 0; index < (int16_t)byteCount; index++)
	{
		data[index] = (uint8_t)(merged & 0xFFu);
		merged >>= 8u;
	}
	bitsWritten = (uint8_t)((byteCount * 8u) - bitShift);
	if (bitsWritten < bitSize)
	{
		original = data[byteCount];
		shiftedMask = ~(mask >> bitsWritten);
		shiftedValue = valueMasked >> bitsWritten;
		merged = (original & shiftedMask) | shiftedValue;
		data[byteCount] = (uint8_t)(merged & 0xFFu);
	}
}

/* ============================ [ 信号值转换 ] ============================ */

/** @brief 把原始位值按信号类型/位宽写回调用方（含符号扩展） */
static Std_ReturnType comStoreSignalValue(const Com_SignalConfigType *signal, uint32_t rawValue,
                                          void *signalDataPtr)
{
	uint32_t mask = 0xFFFFFFFFuL >> (32u - signal->BitSize);
	uint32_t value = rawValue & mask;
	uint32_t signMask = ~(mask >> 1u);

	switch (signal->type)
	{
		case COM_SINT8:
			if (0u != (value & signMask))
			{
				value |= signMask;
			}
			*(int8_t *)signalDataPtr = (int8_t)value;
			break;
		case COM_UINT8:
			*(uint8_t *)signalDataPtr = (uint8_t)value;
			break;
		case COM_SINT16:
			if (0u != (value & signMask))
			{
				value |= signMask;
			}
			*(int16_t *)signalDataPtr = (int16_t)value;
			break;
		case COM_UINT16:
			*(uint16_t *)signalDataPtr = (uint16_t)value;
			break;
		case COM_SINT32:
			if (0u != (value & signMask))
			{
				value |= signMask;
			}
			*(int32_t *)signalDataPtr = (int32_t)value;
			break;
		case COM_UINT32:
			*(uint32_t *)signalDataPtr = value;
			break;
		default:
			return E_NOT_OK;
	}
	return E_OK;
}

/** @brief 从调用方读值（定宽，不做符号扩展） */
static Std_ReturnType comGetSignalValue(const Com_SignalConfigType *signal, uint32_t *rawValue,
                                        const void *signalDataPtr)
{
	switch (signal->type)
	{
		case COM_SINT8:
		case COM_UINT8:
			*rawValue = *(const uint8_t *)signalDataPtr;
			break;
		case COM_SINT16:
		case COM_UINT16:
			*rawValue = *(const uint16_t *)signalDataPtr;
			break;
		case COM_SINT32:
		case COM_UINT32:
			*rawValue = *(const uint32_t *)signalDataPtr;
			break;
		default:
			return E_NOT_OK;
	}
	return E_OK;
}

/* ============================ [ 信号收发 ] ============================ */

/**
 * @brief 在短临界区内取信号的一致快照，解锁后再换算/解包
 *
 * @details `Com_RxIndication` 在中断上下文整帧覆盖 IPdu 缓冲；若读侧直接按位跨字节
 *          取数，读到一半被中断覆盖就会拼出两帧的值（Codex F-03）。这里把"读更新位 +
 *          拷信号字节"放进同一个临界区，保证两者来自同一帧。
 *
 *          - 数值信号：拷到栈快照（≤9 B），解锁后按位换算，关中断上限是一次小 memcpy；
 *          - UINT8N/OPAQUE：直接拷到调用方缓冲，长度由信号自身决定（不设 9 B 上限），
 *            保持旧行为；进入临界区前校验 `BitSize>>3` 不超过所属 IPdu 的 `length`。
 *
 *          一致性的边界是**单次调用**：同一帧的多个信号分多次读，不保证跨调用同帧。
 *
 * @param[in]  signal        信号配置。`ptr` 已含起始字节时 `BitPosition<8`；
 *                            若 `ptr` 指向 PDU 起点，`BitPosition` 可为绝对位号
 *                            （与旧实现 `ptr+(BitPosition>>3)` 语义一致）。
 *                            UINT8N/OPAQUE 忽略 `BitPosition`，按字节对齐。
 * @param[out] signalDataPtr 调用方结果缓冲（不得与 IPdu 缓冲重叠）
 * @return E_OK / E_NOT_OK（更新位未置、参数越界、raw 长度超过所属 IPdu
 *         或字节序不支持）
 */
static Std_ReturnType comReceiveSignal(const Com_SignalConfigType *signal, void *signalDataPtr)
{
	uint8_t snapshot[9];   /* 数值信号快照：32 位实际最多 5 B，余量留给 64 位/未来 */
	uint16_t firstBit;
	uint16_t baseByte;
	uint16_t byteCount;
	boolean hasData = TRUE;
	boolean rawCopy;
	Std_ReturnType ret = E_OK;

	firstBit = (uint16_t)(signal->BitPosition & 0x07u);
	baseByte = (uint16_t)(signal->BitPosition >> 3);
	rawCopy = ((COM_UINT8N == signal->type) || (COM_OPAQUE == signal->Endianness)) ? TRUE : FALSE;

	/* raw 拷贝长度只由配置约束；一旦 BitSize 与所属 IPdu 长度错位，会写穿调用方缓冲。
	 * 校验必须在进入临界区之前，失败路径也不在锁内 return。短路求值保证 PduId
	 * 越界时不会解引用 IPduConfigs。 */
	if (TRUE == rawCopy)
	{
		if ((signal->PduId >= COM_CONFIG->numOfIPdus) ||
		    ((uint16_t)(signal->BitSize >> 3u) >
		     COM_CONFIG->IPduConfigs[signal->PduId].length))
		{
#ifdef USE_DET
			(void)Det_ReportError((uint16_t)DET_THIS_MODULE_ID, 0u, 0x0Bu, COM_E_PARAM);
#endif
			return E_NOT_OK;
		}
	}

	/* 防呆：即使后续 byteCount 算错，解包读到的也是确定值而不是栈残留 */
	(void)memset(snapshot, 0, sizeof(snapshot));

	if (FALSE == rawCopy)
	{
		if (COM_BIG_ENDIAN == signal->Endianness)
		{
			byteCount = (uint16_t)((signal->BitSize + 7u) >> 3);
			if ((uint16_t)(8u * byteCount - (7u - firstBit)) < signal->BitSize)
			{
				byteCount++;
			}
		}
		else
		{
			byteCount = (uint16_t)((firstBit + signal->BitSize + 7u) >> 3);
		}
		if ((0u == byteCount) || (byteCount > (uint16_t)sizeof(snapshot)))
		{
			return E_NOT_OK;
		}
	}

	/* 更新位与信号字节必须取同一帧；解锁后不再读 IPdu 缓冲 */
	EnterCritical();
#ifdef COM_USE_SIGNAL_UPDATE_BIT
	if (COM_UPDATE_BIT_NOT_USED != signal->UpdateBit)
	{
		if (FALSE == comBitGet((const uint8_t *)signal->ptr, signal->UpdateBit))
		{
			hasData = FALSE;
		}
		else
		{
			comBitClear((uint8_t *)signal->ptr, signal->UpdateBit);   /* 一次性语义 */
		}
	}
#endif
	if (FALSE != hasData)
	{
		if (TRUE == rawCopy)
		{
			(void)memcpy(signalDataPtr, signal->ptr, (size_t)(signal->BitSize >> 3));
		}
		else
		{
			(void)memcpy(snapshot, (const uint8_t *)signal->ptr + baseByte, (size_t)byteCount);
		}
	}
	ExitCritical();

	if (FALSE == hasData)
	{
		return E_NOT_OK;
	}
	if (TRUE == rawCopy)
	{
		return E_OK;
	}

	switch (signal->Endianness)
	{
		case COM_BIG_ENDIAN:
			ret = comStoreSignalValue(signal,
			                          comGetBigEndian(snapshot, firstBit, signal->BitSize),
			                          signalDataPtr);
			break;
		case COM_LITTLE_ENDIAN:
			ret = comStoreSignalValue(signal,
			                          comGetLittleEndian(snapshot, firstBit, signal->BitSize),
			                          signalDataPtr);
			break;
		default:
			ret = E_NOT_OK;
			break;
	}
	return ret;
}

static Std_ReturnType comSendSignal(const Com_SignalConfigType *signal,
                                    const void *signalDataPtr)
{
	Std_ReturnType ret = E_NOT_OK;

	if ((COM_UINT8N == signal->type) || (COM_OPAQUE == signal->Endianness))
	{
		(void)memcpy(signal->ptr, signalDataPtr, (size_t)(signal->BitSize >> 3));
		ret = E_OK;
	}
	else
	{
		uint32_t rawValue;

		if (E_OK == comGetSignalValue(signal, &rawValue, signalDataPtr))
		{
			if (COM_BIG_ENDIAN == signal->Endianness)
			{
				comSetBigEndian((uint8_t *)signal->ptr, rawValue, signal->BitPosition,
				                signal->BitSize);
				ret = E_OK;
			}
			else if (COM_LITTLE_ENDIAN == signal->Endianness)
			{
				comSetLittleEndian((uint8_t *)signal->ptr, rawValue, signal->BitPosition,
				                   signal->BitSize);
				ret = E_OK;
			}
			else
			{
				/* 其它字节序由 UINT8N/OPAQUE 路径处理 */
			}
		}
	}

#ifdef COM_USE_SIGNAL_UPDATE_BIT
	if (COM_UPDATE_BIT_NOT_USED != signal->UpdateBit)
	{
		comBitSet((uint8_t *)signal->ptr, signal->UpdateBit);
	}
#endif
	return ret;
}

/* ============================ [ I-PDU 辅助 ] ============================ */

static void comIPduDataInit(const Com_IPduConfigType *ipduConfig)
{
	uint16_t index;

	for (index = 0u; index < ipduConfig->numOfSignals; index++)
	{
		const Com_SignalConfigType *signal = ipduConfig->signals[index];
		(void)comSendSignal(signal, signal->initPtr);
	}
}

#ifdef COM_USE_SIGNAL_UPDATE_BIT
static void comTxClearUpdateBit(const Com_IPduConfigType *ipduConfig)
{
	uint16_t index;

	for (index = 0u; index < ipduConfig->numOfSignals; index++)
	{
		const Com_SignalConfigType *signal = ipduConfig->signals[index];
		if (COM_UPDATE_BIT_NOT_USED != signal->UpdateBit)
		{
			comBitClear((uint8_t *)signal->ptr, signal->UpdateBit);
		}
	}
}
#endif

static Com_DataLengthType comGetMinimumLength(const Com_IPduConfigType *ipduConfig)
{
	Com_DataLengthType minLength = ipduConfig->length;

	if (NULL != ipduConfig->dynLen)
	{
		const Com_SignalConfigType *signal =
			ipduConfig->signals[ipduConfig->numOfSignals - 1u];
		minLength = (Com_DataLengthType)(minLength - (signal->BitSize >> 3));
	}
	return minLength;
}

/* ============================ [ 初始化 / 组控制 ] ============================ */

void Com_Init(const Com_ConfigType *config)
{
	(void)config;   /* 编译期静态配置 */
	COM_CONFIG->context->GroupStatus = 0u;
#ifdef USE_DCM
	COM_CONFIG->context->dcmComMode = 0x00u;
#endif
}

void Com_DeInit(void)
{
	COM_CONFIG->context->GroupStatus = 0u;
#ifdef USE_DCM
	COM_CONFIG->context->dcmComMode = 0x00u;
#endif
}

Com_StatusType Com_GetStatus(void)
{
	return COM_INIT;
}

void Com_IpduGroupStart(Com_IpduGroupIdType ipduGroupId, boolean initialize)
{
	uint16_t index;

	DET_VALIDATE(NULL != COM_CONFIG, 0x03u, COM_E_UNINIT, return);
	DET_VALIDATE(ipduGroupId < COM_CONFIG->numOfGroups, 0x03u, COM_E_PARAM, return);

	COM_CONFIG->context->GroupStatus |= (Com_GroupMaskType)(1u << ipduGroupId);
	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		if (0u == (ipdu->GroupRefMask & (Com_GroupMaskType)(1u << ipduGroupId)))
		{
			continue;
		}
		if (TRUE == initialize)
		{
			comIPduDataInit(ipdu);
		}

		if (NULL != ipdu->rxConfig)
		{
			ipdu->rxConfig->context->timer = (ipdu->rxConfig->FirstTimeout > 0u)
			                                 ? ipdu->rxConfig->FirstTimeout
			                                 : ipdu->rxConfig->Timeout;
#ifdef COM_USE_SIGNAL_CONFIG
			{
				uint16_t signalIndex;
				for (signalIndex = 0u; signalIndex < ipdu->numOfSignals; signalIndex++)
				{
					const Com_SignalConfigType *signal = ipdu->signals[signalIndex];
					if (NULL != signal->rxConfig)
					{
						signal->rxConfig->context->timer =
							(signal->rxConfig->FirstTimeout > 0u)
							? signal->rxConfig->FirstTimeout : signal->rxConfig->Timeout;
					}
				}
			}
#endif
		}
		else if ((NULL != ipdu->txConfig) && (NULL != ipdu->txConfig->context))
		{
			ipdu->txConfig->context->timer = (ipdu->txConfig->FirstTime > 0u)
			                                 ? ipdu->txConfig->FirstTime
			                                 : ipdu->txConfig->CycleTime;
#ifdef COM_USE_MAIN_FAST
			ipdu->txConfig->context->bTxRetry = FALSE;
#endif
		}
		else
		{
			/* 无收发配置：跳过 */
		}
	}
}

void Com_IpduGroupStop(Com_IpduGroupIdType ipduGroupId)
{
	DET_VALIDATE(NULL != COM_CONFIG, 0x04u, COM_E_UNINIT, return);
	DET_VALIDATE(ipduGroupId < COM_CONFIG->numOfGroups, 0x04u, COM_E_PARAM, return);

	COM_CONFIG->context->GroupStatus &=
		(Com_GroupMaskType)~(Com_GroupMaskType)(1u << ipduGroupId);
}

void Com_EnableReceptionDM(Com_IpduGroupIdType ipduGroupId)
{
	uint16_t index;

	DET_VALIDATE(NULL != COM_CONFIG, 0x06u, COM_E_UNINIT, return);
	DET_VALIDATE(ipduGroupId < COM_CONFIG->numOfGroups, 0x06u, COM_E_PARAM, return);

	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		if ((NULL != ipdu->rxConfig) &&
		    (0u != ((Com_GroupMaskType)(1u << ipduGroupId) & ipdu->GroupRefMask)) &&
		    (0u == ipdu->rxConfig->context->timer))
		{
			ipdu->rxConfig->context->timer = (ipdu->rxConfig->FirstTimeout > 0u)
			                                 ? ipdu->rxConfig->FirstTimeout
			                                 : ipdu->rxConfig->Timeout;
		}
	}
}

void Com_DisableReceptionDM(Com_IpduGroupIdType ipduGroupId)
{
	uint16_t index;

	DET_VALIDATE(NULL != COM_CONFIG, 0x05u, COM_E_UNINIT, return);
	DET_VALIDATE(ipduGroupId < COM_CONFIG->numOfGroups, 0x05u, COM_E_PARAM, return);

	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		if ((NULL != ipdu->rxConfig) &&
		    (0u != ((Com_GroupMaskType)(1u << ipduGroupId) & ipdu->GroupRefMask)))
		{
			ipdu->rxConfig->context->timer = 0u;
		}
	}
}

/* ============================ [ 信号 API ] ============================ */

Std_ReturnType Com_ReceiveSignal(Com_SignalIdType signalId, void *signalDataPtr)
{
	DET_VALIDATE(NULL != COM_CONFIG, 0x0Bu, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalId < COM_CONFIG->numOfSignals, 0x0Bu, COM_E_PARAM, return E_NOT_OK);
	DET_VALIDATE(NULL != signalDataPtr, 0x0Bu, COM_E_PARAM_POINTER, return E_NOT_OK);

	return comReceiveSignal(&COM_CONFIG->SignalConfigs[signalId], signalDataPtr);
}

Std_ReturnType Com_SendSignal(Com_SignalIdType signalId, const void *signalDataPtr)
{
	DET_VALIDATE(NULL != COM_CONFIG, 0x0Au, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalId < COM_CONFIG->numOfSignals, 0x0Au, COM_E_PARAM, return E_NOT_OK);
	DET_VALIDATE(NULL != signalDataPtr, 0x0Au, COM_E_PARAM_POINTER, return E_NOT_OK);

	return comSendSignal(&COM_CONFIG->SignalConfigs[signalId], signalDataPtr);
}

Std_ReturnType Com_SendDynSignal(Com_SignalIdType signalId, const void *signalDataPtr,
                                 uint16_t length)
{
	const Com_SignalConfigType *signal;

	DET_VALIDATE(NULL != COM_CONFIG, 0x0Fu, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalId < COM_CONFIG->numOfSignals, 0x0Fu, COM_E_PARAM, return E_NOT_OK);
	DET_VALIDATE(NULL != signalDataPtr, 0x0Fu, COM_E_PARAM_POINTER, return E_NOT_OK);

	signal = &COM_CONFIG->SignalConfigs[signalId];
	if (COM_UINT8_DYN != signal->type)
	{
		return E_NOT_OK;
	}
	if (length > (uint16_t)(signal->BitSize >> 3))
	{
		return E_NOT_OK;
	}
	return comSendSignal(signal, signalDataPtr);
}

Std_ReturnType Com_ReceiveDynSignal(Com_SignalIdType signalId, void *signalDataPtr,
                                    uint16_t *length)
{
	const Com_SignalConfigType *signal;
	Std_ReturnType ret;

	DET_VALIDATE(NULL != COM_CONFIG, 0x10u, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalId < COM_CONFIG->numOfSignals, 0x10u, COM_E_PARAM, return E_NOT_OK);
	DET_VALIDATE((NULL != signalDataPtr) && (NULL != length), 0x10u, COM_E_PARAM_POINTER,
	             return E_NOT_OK);

	signal = &COM_CONFIG->SignalConfigs[signalId];
	if (COM_UINT8_DYN != signal->type)
	{
		return E_NOT_OK;
	}
	ret = comReceiveSignal(signal, signalDataPtr);
	*length = (uint16_t)(signal->BitSize >> 3);
	return ret;
}

/* 信号组：项目未使用；保持历史"shadow ↔ IPDU"方向语义 */
Std_ReturnType Com_SendSignalGroup(Com_SignalGroupIdType signalGroupId)
{
	const Com_SignalConfigType *signal;

	DET_VALIDATE(NULL != COM_CONFIG, 0x0Eu, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalGroupId < COM_CONFIG->numOfSignals, 0x0Eu, COM_E_PARAM, return E_NOT_OK);

	signal = &COM_CONFIG->SignalConfigs[signalGroupId];
	DET_VALIDATE(COM_UINT8N == signal->type, 0x0Eu, COM_E_PARAM, return E_NOT_OK);

	(void)memcpy(signal->ptr, signal->initPtr, (size_t)(signal->BitSize >> 3));
	return E_OK;
}

Std_ReturnType Com_ReceiveSignalGroup(Com_SignalGroupIdType signalGroupId)
{
	const Com_SignalConfigType *signal;

	DET_VALIDATE(NULL != COM_CONFIG, 0x0Eu, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(signalGroupId < COM_CONFIG->numOfSignals, 0x0Eu, COM_E_PARAM, return E_NOT_OK);

	signal = &COM_CONFIG->SignalConfigs[signalGroupId];
	DET_VALIDATE(COM_UINT8N == signal->type, 0x0Eu, COM_E_PARAM, return E_NOT_OK);

	/* 项目未配置信号组；API 要可复用：shadow ← IPdu 的拷贝与 comReceiveSignal 一样
	 * 放进短临界区，避免 ISR 整帧覆盖中途取到撕裂数据（锁内只做 memcpy）。 */
	{
		void *const shadow = (void *)signal->initPtr;
		const void *const source = signal->ptr;
		const size_t length = (size_t)(signal->BitSize >> 3);

		EnterCritical();
		(void)memcpy(shadow, source, length);
		ExitCritical();
	}
	return E_OK;
}

Std_ReturnType Com_SendSignalGroupArray(Com_SignalGroupIdType signalGroupId,
                                        const uint8_t *signalGroupArrayPtr)
{
	(void)signalGroupId;
	(void)signalGroupArrayPtr;
	return E_NOT_OK;   /* 本项目未配置信号组 */
}

Std_ReturnType Com_ReceiveSignalGroupArray(Com_SignalGroupIdType signalGroupId,
                                           uint8_t *signalGroupArrayPtr)
{
	(void)signalGroupId;
	(void)signalGroupArrayPtr;
	return E_NOT_OK;
}

Std_ReturnType Com_InvalidateSignal(Com_SignalIdType signalId)
{
	(void)signalId;
	return E_NOT_OK;   /* 更新位失效动作未配置 */
}

Std_ReturnType Com_InvalidateSignalGroup(Com_SignalGroupIdType signalGroupId)
{
	(void)signalGroupId;
	return E_NOT_OK;
}

/* ============================ [ 触发发送 ] ============================ */

Std_ReturnType Com_TriggerIPDUSend(PduIdType pduId)
{
	const Com_IPduConfigType *ipdu;
	PduInfoType pduInfo;
	Std_ReturnType ret;

	DET_VALIDATE(NULL != COM_CONFIG, 0x17u, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(pduId < COM_CONFIG->numOfIPdus, 0x17u, COM_E_INVALID_TXPDUID,
	             return E_NOT_OK);
	ipdu = &COM_CONFIG->IPduConfigs[pduId];
	DET_VALIDATE(NULL != ipdu->txConfig, 0x17u, COM_E_PARAM, return E_NOT_OK);

	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return E_NOT_OK;
	}
#ifdef USE_DCM
	if (0u != (COM_CONFIG->context->dcmComMode & COM_DCM_COM_MODE_TX_DISABLED))
	{
		return E_NOT_OK;
	}
#endif

	pduInfo.SduDataPtr = ipdu->ptr;
	pduInfo.SduLength = (NULL != ipdu->dynLen) ? *ipdu->dynLen : ipdu->length;
	pduInfo.MetaDataPtr = NULL;

	ret = PduR_ComTransmit(ipdu->txConfig->TxPduId, &pduInfo);
	if (E_OK == ret)
	{
		ipdu->txConfig->context->timer = ipdu->txConfig->CycleTime;
	}
	else
	{
		ipdu->txConfig->context->timer = 1u;
		ret = E_OK;   /* 历史行为：触发失败也返回成功，下一拍重试 */
	}
	return ret;
}

Std_ReturnType Com_TriggerIPDUSendWithMetaData(PduIdType pduId, const uint8_t *metaData)
{
	(void)metaData;   /* 本工程不使用元数据 */
	return Com_TriggerIPDUSend(pduId);
}

void Com_SwitchIpduTxMode(PduIdType pduId, boolean mode)
{
	(void)pduId;
	(void)mode;   /* 本工程未配置发送模式切换 */
}

/* ============================ [ PduR 回调：接收 ] ============================ */

void Com_RxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr)
{
	const Com_IPduConfigType *ipdu;
	Com_DataLengthType minLength;

	DET_VALIDATE(NULL != COM_CONFIG, 0x42u, COM_E_UNINIT, return);
	DET_VALIDATE(rxPduId < COM_CONFIG->numOfIPdus, 0x42u, COM_E_INVALID_RXPDUID, return);
	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x42u,
	             COM_E_PARAM_POINTER, return);

	ipdu = &COM_CONFIG->IPduConfigs[rxPduId];
	DET_VALIDATE(NULL != ipdu->rxConfig, 0x42u, COM_E_PARAM, return);
	minLength = comGetMinimumLength(ipdu);
	/* 长度校验不能依赖 DET：目标镜像默认关闭 DET，短帧必须在所有构建下拒绝，
	 * 否则有效载荷以外的旧字节会进入信号缓冲并刷新接收超时（Codex F-02）。 */
	if (minLength > pduInfoPtr->SduLength)
	{
#ifdef USE_DET
		(void)Det_ReportError((uint16_t)DET_THIS_MODULE_ID, 0u, 0x42u, COM_E_PARAM);
#endif
		return;
	}

	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return;
	}
#ifdef USE_DCM
	if (0u != (COM_CONFIG->context->dcmComMode & COM_DCM_COM_MODE_RX_DISABLED))
	{
		return;
	}
#endif

	if (NULL != ipdu->dynLen)
	{
		Com_DataLengthType dynLength = pduInfoPtr->SduLength;
		if (dynLength > ipdu->length)
		{
			dynLength = ipdu->length;
		}
		*ipdu->dynLen = dynLength;
		minLength = dynLength;
	}

	(void)memcpy(ipdu->ptr, pduInfoPtr->SduDataPtr, (size_t)minLength);
	ipdu->rxConfig->context->timer = ipdu->rxConfig->Timeout;

#ifdef COM_USE_SIGNAL_CONFIG
	{
		uint16_t index;
		for (index = 0u; index < ipdu->numOfSignals; index++)
		{
			const Com_SignalConfigType *signal = ipdu->signals[index];
			if (NULL != signal->rxConfig)
			{
				signal->rxConfig->context->timer = signal->rxConfig->Timeout;
			}
		}
	}
#endif
}

void Com_TpRxIndication(PduIdType id, Std_ReturnType result)
{
	const Com_IPduConfigType *ipdu;

	DET_VALIDATE(NULL != COM_CONFIG, 0x45u, COM_E_UNINIT, return);
	DET_VALIDATE(id < COM_CONFIG->numOfIPdus, 0x45u, COM_E_INVALID_RXPDUID, return);

	ipdu = &COM_CONFIG->IPduConfigs[id];
	DET_VALIDATE(NULL != ipdu->rxConfig, 0x45u, COM_E_PARAM, return);

	if ((E_OK == result) &&
	    (0u != (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask)))
	{
		ipdu->rxConfig->context->timer = ipdu->rxConfig->Timeout;
#ifdef COM_USE_SIGNAL_CONFIG
		{
			uint16_t index;
			for (index = 0u; index < ipdu->numOfSignals; index++)
			{
				const Com_SignalConfigType *signal = ipdu->signals[index];
				if (NULL != signal->rxConfig)
				{
					signal->rxConfig->context->timer = signal->rxConfig->Timeout;
				}
			}
		}
#endif
	}
}

/* ============================ [ PduR 回调：发送 ] ============================ */

Std_ReturnType Com_TriggerTransmit(PduIdType txPduId, PduInfoType *pduInfoPtr)
{
	const Com_IPduConfigType *ipdu;

	DET_VALIDATE(NULL != COM_CONFIG, 0x41u, COM_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(txPduId < COM_CONFIG->numOfIPdus, 0x41u, COM_E_INVALID_TXPDUID,
	             return E_NOT_OK);
	DET_VALIDATE((NULL != pduInfoPtr) && (NULL != pduInfoPtr->SduDataPtr), 0x41u,
	             COM_E_PARAM_POINTER, return E_NOT_OK);

	ipdu = &COM_CONFIG->IPduConfigs[txPduId];
	DET_VALIDATE(ipdu->length <= pduInfoPtr->SduLength, 0x41u, COM_E_PARAM, return E_NOT_OK);

	(void)memcpy(pduInfoPtr->SduDataPtr, ipdu->ptr, (size_t)ipdu->length);
	pduInfoPtr->SduLength = ipdu->length;
	return E_OK;
}

BufReq_ReturnType Com_CopyTxData(PduIdType id, const PduInfoType *info,
                                 const RetryInfoType *retry, PduLengthType *availableDataPtr)
{
	const Com_IPduConfigType *ipdu;
	PduLengthType offset;

	DET_VALIDATE(NULL != COM_CONFIG, 0x43u, COM_E_UNINIT, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(id < COM_CONFIG->numOfIPdus, 0x43u, COM_E_INVALID_TXPDUID,
	             return BUFREQ_E_NOT_OK);
	DET_VALIDATE((NULL != info) && (NULL != info->SduDataPtr) &&
	             (NULL != info->MetaDataPtr) && (NULL != availableDataPtr), 0x43u,
	             COM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);
	(void)retry;

	ipdu = &COM_CONFIG->IPduConfigs[id];
	DET_VALIDATE(NULL != ipdu->txConfig, 0x43u, COM_E_PARAM, return BUFREQ_E_NOT_OK);
	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return BUFREQ_E_NOT_OK;
	}

	offset = *(PduLengthType *)info->MetaDataPtr;
	if ((offset + info->SduLength) > ipdu->length)
	{
		return BUFREQ_E_NOT_OK;
	}
	(void)memcpy(info->SduDataPtr, ((uint8_t *)ipdu->ptr) + offset, (size_t)info->SduLength);
	*availableDataPtr = ipdu->length - (offset + info->SduLength);
	return BUFREQ_OK;
}

void Com_TxConfirmation(PduIdType txPduId, Std_ReturnType result)
{
	const Com_IPduConfigType *ipdu;

	DET_VALIDATE(NULL != COM_CONFIG, 0x40u, COM_E_UNINIT, return);
	DET_VALIDATE(txPduId < COM_CONFIG->numOfIPdus, 0x40u, COM_E_INVALID_TXPDUID, return);

	ipdu = &COM_CONFIG->IPduConfigs[txPduId];
	DET_VALIDATE(NULL != ipdu->txConfig, 0x40u, COM_E_PARAM, return);
	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return;
	}
	if (E_OK == result)
	{
		/* 通知回调在本工程未启用 */
	}
	else
	{
		/* 发送错误通知在本工程未启用 */
	}
}

void Com_TpTxConfirmation(PduIdType id, Std_ReturnType result)
{
	(void)id;
	(void)result;   /* 本项目无 Com TP 发送 */
}

/* ============================ [ PduR 回调：TP 接收 ] ============================ */

BufReq_ReturnType Com_StartOfReception(PduIdType id, const PduInfoType *info,
                                       PduLengthType tpSduLength, PduLengthType *bufferSizePtr)
{
	const Com_IPduConfigType *ipdu;
	Com_DataLengthType minLength;

	DET_VALIDATE(NULL != COM_CONFIG, 0x43u, COM_E_UNINIT, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(id < COM_CONFIG->numOfIPdus, 0x43u, COM_E_INVALID_RXPDUID,
	             return BUFREQ_E_NOT_OK);
	DET_VALIDATE(NULL != bufferSizePtr, 0x43u, COM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);
	(void)info;

	ipdu = &COM_CONFIG->IPduConfigs[id];
	DET_VALIDATE(NULL != ipdu->rxConfig, 0x43u, COM_E_PARAM, return BUFREQ_E_NOT_OK);
	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return BUFREQ_E_NOT_OK;
	}

	minLength = comGetMinimumLength(ipdu);
	if (NULL != ipdu->dynLen)
	{
		minLength = (Com_DataLengthType)tpSduLength;
		if (minLength > ipdu->length)
		{
			minLength = ipdu->length;
		}
		*ipdu->dynLen = minLength;
	}

	if (minLength == tpSduLength)
	{
		*bufferSizePtr = ipdu->length;
		return BUFREQ_OK;
	}
	return BUFREQ_E_NOT_OK;
}

BufReq_ReturnType Com_CopyRxData(PduIdType id, const PduInfoType *info,
                                 PduLengthType *bufferSizePtr)
{
	const Com_IPduConfigType *ipdu;
	PduLengthType offset;

	DET_VALIDATE(NULL != COM_CONFIG, 0x44u, COM_E_UNINIT, return BUFREQ_E_NOT_OK);
	DET_VALIDATE(id < COM_CONFIG->numOfIPdus, 0x44u, COM_E_INVALID_RXPDUID,
	             return BUFREQ_E_NOT_OK);
	DET_VALIDATE((NULL != info) && (NULL != info->SduDataPtr) &&
	             (NULL != info->MetaDataPtr) && (NULL != bufferSizePtr), 0x44u,
	             COM_E_PARAM_POINTER, return BUFREQ_E_NOT_OK);

	ipdu = &COM_CONFIG->IPduConfigs[id];
	DET_VALIDATE(NULL != ipdu->rxConfig, 0x44u, COM_E_PARAM, return BUFREQ_E_NOT_OK);
	if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
	{
		return BUFREQ_E_NOT_OK;
	}

	offset = *(PduLengthType *)info->MetaDataPtr;
	if ((offset + info->SduLength) > ipdu->length)
	{
		return BUFREQ_E_NOT_OK;
	}
	(void)memcpy(((uint8_t *)ipdu->ptr) + offset, info->SduDataPtr, (size_t)info->SduLength);
	*bufferSizePtr = (NULL != ipdu->dynLen)
	                 ? (*ipdu->dynLen - (offset + info->SduLength))
	                 : (ipdu->length - (offset + info->SduLength));
	return BUFREQ_OK;
}

/* ============================ [ 周期主函数 ] ============================ */

void Com_MainFunctionRx(void)
{
	uint16_t index;

	DET_VALIDATE(NULL != COM_CONFIG, 0x18u, COM_E_UNINIT, return);

	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		if (NULL == ipdu->rxConfig)
		{
			continue;
		}
#ifdef USE_DCM
		if (0u != (COM_CONFIG->context->dcmComMode & COM_DCM_COM_MODE_RX_DISABLED))
		{
			continue;
		}
#endif
		if (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask))
		{
			continue;
		}

		if (ipdu->rxConfig->context->timer > 0u)
		{
			ipdu->rxConfig->context->timer--;
			if (0u == ipdu->rxConfig->context->timer)
			{
				ipdu->rxConfig->context->timer = ipdu->rxConfig->Timeout;
			}
		}

#ifdef COM_USE_SIGNAL_CONFIG
		{
			uint16_t signalIndex;
			for (signalIndex = 0u; signalIndex < ipdu->numOfSignals; signalIndex++)
			{
				const Com_SignalConfigType *signal = ipdu->signals[signalIndex];
				if (NULL == signal->rxConfig)
				{
					continue;
				}
				if (signal->rxConfig->context->timer > 0u)
				{
					signal->rxConfig->context->timer--;
					if (0u == signal->rxConfig->context->timer)
					{
						signal->rxConfig->context->timer = signal->rxConfig->Timeout;
						switch (signal->rxConfig->RxDataTimeoutAction)
						{
							case COM_ACTION_REPLACE:
								(void)comSendSignal(signal, signal->initPtr);
								break;
							case COM_ACTION_SUBSTITUTE:
								(void)comSendSignal(signal,
								                    signal->rxConfig->TimeoutSubstitutionValue);
								break;
							default:
								break;
						}
					}
				}
			}
		}
#endif
	}
}

void Com_MainFunctionTx(void)
{
	uint16_t index;

	DET_VALIDATE(NULL != COM_CONFIG, 0x19u, COM_E_UNINIT, return);

	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		PduInfoType pduInfo;
		Std_ReturnType ret;

		if ((NULL == ipdu->txConfig) || (NULL == ipdu->txConfig->context) ||
		    (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask)))
		{
			continue;
		}
#ifdef USE_DCM
		if (0u != (COM_CONFIG->context->dcmComMode & COM_DCM_COM_MODE_TX_DISABLED))
		{
			continue;
		}
#endif

		if (ipdu->txConfig->context->timer > 0u)
		{
			ipdu->txConfig->context->timer--;
			if (0u == ipdu->txConfig->context->timer)
			{
				pduInfo.SduDataPtr = ipdu->ptr;
				pduInfo.SduLength = (NULL != ipdu->dynLen) ? *ipdu->dynLen : ipdu->length;
				pduInfo.MetaDataPtr = NULL;

				ret = PduR_ComTransmit(ipdu->txConfig->TxPduId, &pduInfo);
				if (E_OK == ret)
				{
					ipdu->txConfig->context->timer = ipdu->txConfig->CycleTime;
#ifdef COM_USE_MAIN_FAST
					/* 周期路径已把这一帧发出去，别再让 Fast 用同一缓冲重发一次 */
					ipdu->txConfig->context->bTxRetry = FALSE;
#endif
#ifdef COM_USE_SIGNAL_UPDATE_BIT
					comTxClearUpdateBit(ipdu);
#endif
				}
				else
				{
#ifdef COM_USE_MAIN_FAST
					ipdu->txConfig->context->timer = ipdu->txConfig->CycleTime;
					ipdu->txConfig->context->bTxRetry = TRUE;
#else
					ipdu->txConfig->context->timer = 1u;
#endif
				}
			}
		}
	}
}

#ifdef COM_USE_MAIN_FAST
static void Com_MainFunctionTxFast(void)
{
	uint16_t index;

	for (index = 0u; index < COM_CONFIG->numOfIPdus; index++)
	{
		const Com_IPduConfigType *ipdu = &COM_CONFIG->IPduConfigs[index];
		PduInfoType pduInfo;
		Std_ReturnType ret;

		if ((NULL == ipdu->txConfig) || (NULL == ipdu->txConfig->context) ||
		    (TRUE != ipdu->txConfig->context->bTxRetry) ||
		    (0u == (COM_CONFIG->context->GroupStatus & ipdu->GroupRefMask)))
		{
			continue;
		}

		pduInfo.SduDataPtr = ipdu->ptr;
		pduInfo.SduLength = (NULL != ipdu->dynLen) ? *ipdu->dynLen : ipdu->length;
		pduInfo.MetaDataPtr = NULL;

		ret = PduR_ComTransmit(ipdu->txConfig->TxPduId, &pduInfo);
		if (E_OK == ret)
		{
#ifdef COM_USE_SIGNAL_UPDATE_BIT
			comTxClearUpdateBit(ipdu);
#endif
			/* 重试成功即视作本周期已发送：重装周期定时器，避免周期路径
			 * 在同一拍/下一拍用同一 Com 缓冲再发一帧（计数器未变 → 重复帧）。 */
			ipdu->txConfig->context->timer = ipdu->txConfig->CycleTime;
			ipdu->txConfig->context->bTxRetry = FALSE;
		}
	}
}
#endif

void Com_MainFunction(void)
{
	Com_MainFunctionRx();
	Com_MainFunctionTx();
}

void Com_MainFunction_Fast(void)
{
#ifdef COM_USE_MAIN_FAST
	Com_MainFunctionTxFast();
#endif
}

/* ============================ [ Dcm 通信控制 ] ============================ */

#ifdef USE_DCM
void Com_DcmCommunicationControl(Com_DcmComCtrlType comCtrlMode)
{
	uint8_t group;

	DET_VALIDATE(NULL != COM_CONFIG, 0xF0u, COM_E_UNINIT, return);

	switch (comCtrlMode)
	{
		case COM_DCM_COM_CTRL_ENABLE_BOTH:
			COM_CONFIG->context->dcmComMode = 0x00u;
			for (group = 0u; group < COM_CONFIG->numOfGroups; group++)
			{
				Com_EnableReceptionDM((Com_IpduGroupIdType)group);
			}
			break;
		case COM_DCM_COM_CTRL_ENABLE_RX_DISABLE_TX:
			COM_CONFIG->context->dcmComMode = COM_DCM_COM_MODE_TX_DISABLED;
			for (group = 0u; group < COM_CONFIG->numOfGroups; group++)
			{
				Com_EnableReceptionDM((Com_IpduGroupIdType)group);
			}
			break;
		case COM_DCM_COM_CTRL_DISABLE_RX_ENABLE_TX:
			COM_CONFIG->context->dcmComMode = COM_DCM_COM_MODE_RX_DISABLED;
			for (group = 0u; group < COM_CONFIG->numOfGroups; group++)
			{
				Com_DisableReceptionDM((Com_IpduGroupIdType)group);
			}
			break;
		case COM_DCM_COM_CTRL_DISABLE_BOTH:
			COM_CONFIG->context->dcmComMode =
				(Com_DcmComModeType)(COM_DCM_COM_MODE_RX_DISABLED |
				                     COM_DCM_COM_MODE_TX_DISABLED);
			for (group = 0u; group < COM_CONFIG->numOfGroups; group++)
			{
				Com_DisableReceptionDM((Com_IpduGroupIdType)group);
			}
			break;
		default:
			break;
	}
}
#endif

/* ============================ [ 版本 ] ============================ */

void Com_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x09u, COM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_COM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
