/**
 * @file    CanIf.c
 * @brief   CAN 接口层（SWS_CANIF 子集）：PDU 路由、软件过滤、发送与确认
 *
 * @details 本文件只做四件事：
 *
 *          | 路径 | 行为 |
 *          |------|------|
 *          | 发送 | `CanIf_Transmit` → 查 TX PDU 表 → `Can_Write`；`CAN_BUSY` 时可入 TX 池 |
 *          | 接收 | `CanIf_RxIndication` → 按 ID/掩码查 RX 表（有序表二分）→ 回调上层 |
 *          | 确认 | `CanIf_TxConfirmation` → TX PDU 的 `txConfirm`；顺带清发送超时 |
 *          | 模式 | 控制器模式转 `Can`；PDU 模式（OFFLINE/ONLINE）决定发送是否受理 |
 *
 *          @section CANIF_RULES 三条容易踩的规则
 *          1. **RX 表按 `canid` 升序**，二分查找依赖它；主机侧（非嵌入）表可能无序，
 *             有线性兜底，但目标板上必须先排序（`CanIf_Cfg.c` 生成时保证）。
 *          2. **软件过滤是 `canid & mask == entry.canid`**，与硬件邮箱掩码是两层：
 *             硬件先按邮箱段收，这里再按 PDU 精确/掩码匹配。
 *          3. **TX 池只在 `CAN_BUSY` 时使用**，且长度必须装得下；入池后由
 *             `CanIf_MainFunction_Fast` 重投。池满就返回原错误，不丢数据也不假成功。
 *
 *          @section CANIF_PDUMODE PDU 通道模式对回调的约束
 *          SWS_CANIF_00137 的模式矩阵（①发送请求 ②向上层的发送确认 ③向上层的接收指示）：
 *
 *          | 模式 | ① CanIf_Transmit | ② TxConfirmation 上报 | ③ RxIndication 上报 |
 *          |------|------------------|------------------------|----------------------|
 *          | OFFLINE           | 拒绝 E_NOT_OK | 禁止（SWS_CANIF_00073） | 禁止（SWS_CANIF_00073） |
 *          | TX_OFFLINE        | 拒绝 E_NOT_OK | 禁止（SWS_CANIF_00489） | **允许**（SWS_CANIF_00489） |
 *          | TX_OFFLINE_ACTIVE | 本工程未启用模拟确认，按 TX_OFFLINE 拒绝 | 禁止（真实总线不应存在该模式的确认） | **允许**（SWS_CANIF_00137） |
 *          | ONLINE            | 允许 | 允许（SWS_CANIF_00075） | 允许（SWS_CANIF_00075） |
 *
 *          @note 模式切换时已在 TX 池里的帧会被清空（SWS_CANIF_00073 / 00489
 *                要求 clear transmit buffers）；在途总线帧的晚到确认按新模式的
 *                矩阵丢弃，上层靠自身超时（CanTp N_As/N_Cr、PduR 确认管理）恢复。
 *
 * @note  发送/接收回调（`txConfirm` / `rxInd`）来自配置表，CanIf 不关心上层是谁；
 *        PDU 编号与回调的对应关系全部在 `CanIf_Cfg.c`。
 *
 * @author  binbina
 * @version V2.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V2.0.0 | 2026-12-09 | binbina | 重写：行为保持、修复 TX 池条件编译、补齐 4 个回调与 2 个查询 API |
 * | V2.1.0 | 2026-12-11 | binbina | P7-H7：RX indication / TX confirmation 按 PDU 模式门控（SWS_CANIF_00073/00489） |
 */

#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "CanIf_Priv.h"
#include "CanIf_Can.h"
#include "Can.h"

#ifdef USE_CANSM
#include "CanSM_CanIf.h"
#endif
#ifdef USE_MIRROR
#include "Mirror.h"
#endif

#include "mempool.h"
#include "Std_Critical.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 宏 ] ============================ */

#ifdef CANIF_USE_PB_CONFIG
/** @brief Post-Build 配置：Init 时由指针注入（CANIF_USE_PB_CONFIG 打开时） */
static const CanIf_ConfigType *s_config = NULL;
#define CANIF_CONFIG        (s_config)
#else
/** @brief 工程配置（单工程一份静态表，见 CanIf_Cfg.c） */
#define CANIF_CONFIG        (&CanIf_Config)
#endif

/* ============================ [ 类型 ] ============================ */

/** @brief RX 缓冲包（CANIF_RX_PACKET_POOL_SIZE > 0 时使用） */
typedef struct CanIf_RxPacket_s
{
	STAILQ_ENTRY(CanIf_RxPacket_s) entry;
	Can_HwType                     mailbox;
	PduLengthType                  length;
	uint8_t                        data[CANIF_RX_PACKET_DATA_SIZE];
} CanIf_RxPacketType;
typedef STAILQ_HEAD(CanIf_RxPacketList_s, CanIf_RxPacket_s) CanIf_RxPacketListType;

/** @brief TX 缓冲包（CANIF_TX_PACKET_POOL_SIZE > 0 时使用） */
typedef struct CanIf_TxPacket_s
{
	STAILQ_ENTRY(CanIf_TxPacket_s) entry;
	PduIdType                      txPduId;
	PduLengthType                  length;
	uint8_t                        data[CANIF_TX_PACKET_DATA_SIZE];
} CanIf_TxPacketType;
typedef STAILQ_HEAD(CanIf_TxPacketList_s, CanIf_TxPacket_s) CanIf_TxPacketListType;

/* ============================ [ 数据 ] ============================ */

/** @brief 工程配置表（定义在 CanIf_Cfg.c） */
extern const CanIf_ConfigType CanIf_Config;

#if CANIF_RX_PACKET_POOL_SIZE > 0
static CanIf_RxPacketListType s_rxPackets;
static CanIf_RxPacketType     s_rxSlots[CANIF_RX_PACKET_POOL_SIZE];
static mempool_t              s_rxPool;
#endif

#if CANIF_TX_PACKET_POOL_SIZE > 0
static CanIf_TxPacketListType s_txPackets;
static CanIf_TxPacketType     s_txSlots[CANIF_TX_PACKET_POOL_SIZE];
static mempool_t              s_txPool;
#endif

/* ============================ [ 内部：接收分发 ] ============================ */

/**
 * @brief 按 ID/掩码在 RX 表里找目标 PDU 并回调上层
 * @note  表按 canid 升序；主机侧表可能无序，用线性兜底（仅主机工具需要）
 */
static void CanIf_RxDispatch(const Can_HwType *mailbox, const PduInfoType *pdu)
{
	const CanIf_CtrlConfigType *config;
	const CanIf_RxPduType *rxPdu = NULL;
	uint16_t low;
	uint16_t high;
	uint16_t middle;
	uint32_t canId;

	DET_VALIDATE((NULL != mailbox) && (NULL != pdu) && (NULL != pdu->SduDataPtr),
	             0xFF, CANIF_E_PARAM_POINTER, return);
	DET_VALIDATE(mailbox->ControllerId < CANIF_CONFIG->numOfCtrls,
	             0xFF, CANIF_E_PARAM_POINTER, return);

	/* @SWS_CANIF_00073：切到 CANIF_OFFLINE 的通道禁止调用上层接收指示回调；
	 * CANIF_TX_OFFLINE / CANIF_TX_OFFLINE_ACTIVE 只关发送，接收保持
	 * （@SWS_CANIF_00489 / @SWS_CANIF_00137）。检查放在分发汇聚点，
	 * 同时覆盖"同步分发"和"进 RX 池后模式才切到 OFFLINE"两条路径。 */
	if (CANIF_OFFLINE == CANIF_CONFIG->CtrlContexts[mailbox->ControllerId].PduMode)
	{
		return;
	}

	config = &CANIF_CONFIG->CtrlConfigs[mailbox->ControllerId];
	canId = mailbox->CanId & CAN_CANID_MASK;

	if (0u == config->numOfRxPdus)
	{
		return;
	}

	/* 有序表二分：找第一个 canid 大于目标的位置 */
	low = 0u;
	high = config->numOfRxPdus - 1u;
	if (canId < config->rxPdus[0].canid)
	{
		low = high + 1u;   /* 目标比首项还小，跳过二分 */
	}
	while ((NULL == rxPdu) && (low <= high))
	{
		middle = (uint16_t)(low + ((high - low) >> 1));
		if (config->rxPdus[middle].canid == (canId & config->rxPdus[middle].mask))
		{
			rxPdu = &config->rxPdus[middle];
		}
		else if (config->rxPdus[middle].canid > canId)
		{
			high = (uint16_t)(middle - 1u);
		}
		else
		{
			low = (uint16_t)(middle + 1u);
		}
	}

#if defined(linux) || defined(_WIN32)
	/* 主机工具的表不保证排序：线性兜底 */
	for (middle = 0u; (middle < config->numOfRxPdus) && (NULL == rxPdu); middle++)
	{
		if (config->rxPdus[middle].canid ==
		    (canId & config->rxPdus[middle].mask))
		{
			rxPdu = &config->rxPdus[middle];
		}
	}
#endif

	if ((NULL != rxPdu) && (NULL != rxPdu->rxInd))
	{
		rxPdu->rxInd(rxPdu->rxPduId, pdu);
	}

#ifdef USE_MIRROR
	if (TRUE == CANIF_CONFIG->CtrlContexts[mailbox->ControllerId].bMirroringActive)
	{
		Mirror_ReportCanFrame(mailbox->ControllerId, mailbox->CanId,
		                      pdu->SduLength, pdu->SduDataPtr);
	}
#endif
}

/* ============================ [ 内部：发送 ] ============================ */

/**
 * @brief 单个 PDU 的发送（PDU 模式必须是 ONLINE）
 * @retval E_OK     已交给 Can 驱动
 * @retval CAN_BUSY 驱动邮箱忙（调用方决定是否入池）
 */
static Std_ReturnType CanIf_TransmitOne(PduIdType txPduId, const PduInfoType *pdu)
{
	const CanIf_TxPduType *txPdu;
	CanIf_CtrlContextType *context;
	Can_PduType canPdu;
	Std_ReturnType ret;

	DET_VALIDATE(NULL != CANIF_CONFIG, 0x49, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(txPduId < CANIF_CONFIG->numOfTxPdus, 0x49,
	             CANIF_E_INVALID_TXPDUID, return E_NOT_OK);
	DET_VALIDATE((NULL != pdu) && (NULL != pdu->SduDataPtr), 0x49,
	             CANIF_E_PARAM_POINTER, return E_NOT_OK);

	txPdu = &CANIF_CONFIG->txPdus[txPduId];
	context = &CANIF_CONFIG->CtrlContexts[txPdu->ControllerId];
	/* @SWS_CANIF_00073 / @SWS_CANIF_00489：OFFLINE 与 TX_OFFLINE 禁止把发送请求
	 * 转给 CanDrv，返回 E_NOT_OK 给上层。TX_OFFLINE_ACTIVE 的"模拟发送"按
	 * @SWS_CANIF_00072 需要 CanIfTxOfflineActiveSupport=TRUE；本工程没有该配置，
	 * 按 TX_OFFLINE 处理（不发送、不产生确认），接收路径不受影响。 */
	if (CANIF_ONLINE != context->PduMode)
	{
		return E_NOT_OK;
	}

	canPdu.swPduHandle = txPduId;
	canPdu.length = pdu->SduLength;
	canPdu.sdu = pdu->SduDataPtr;
	/* 动态 ID：PDU 表给出指针；发送时优先用 MetaData（PduR 覆盖） */
	if (NULL != txPdu->p_canid)
	{
		canPdu.id = (NULL != pdu->MetaDataPtr)
		            ? *(Can_IdType *)pdu->MetaDataPtr
		            : *txPdu->p_canid;
	}
	else
	{
		canPdu.id = txPdu->canid;
	}

#ifdef CANIF_USE_TX_CALLOUT
	ret = CanIf_UserTxCallout(txPdu->ControllerId, &canPdu);
	if (E_OK == ret)
	{
#endif
		ret = Can_Write(txPdu->hoh, &canPdu);
#ifdef CANIF_USE_TX_CALLOUT
	}
#endif

#ifdef USE_MIRROR
	if (E_OK == ret)
	{
		if (TRUE == context->bMirroringActive)
		{
			Mirror_ReportCanFrame(txPdu->ControllerId, canPdu.id,
			                      pdu->SduLength, pdu->SduDataPtr);
		}
	}
#endif

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
	if (E_OK == ret)
	{
		if (0u == context->txTimeoutTimer)
		{
			context->txTimeoutTimer =
			    CANIF_CONFIG->CtrlConfigs[txPdu->ControllerId].txTimerout;
		}
	}
#endif

	return ret;
}

/* ============================ [ 内部：TX 超时 ] ============================ */

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
/**
 * @brief 发送超时监控：每拍递减，减到 0 上报 CanSM
 * @note  只在 TX 真正发出去后启动（见 CanIf_TransmitOne）
 */
static void CanIf_MainFunction_TxTimeout(void)
{
	uint8_t i;
	CanIf_CtrlContextType *context;
	boolean expired;

	for (i = 0u; i < CANIF_CONFIG->numOfCtrls; i++)
	{
		context = &CANIF_CONFIG->CtrlContexts[i];
		expired = FALSE;

		EnterCritical();
		if (context->txTimeoutTimer > 0u)
		{
			context->txTimeoutTimer--;
			if (0u == context->txTimeoutTimer)
			{
				expired = TRUE;
			}
		}
		ExitCritical();

		if (TRUE == expired)
		{
			CanSM_TxTimeoutException(i);
		}
	}
}
#endif

/* ============================ [ 公共：初始化与模式 ] ============================ */

void CanIf_Init(const CanIf_ConfigType *configPtr)
{
	uint8_t i;

#ifdef CANIF_USE_PB_CONFIG
	s_config = (NULL != configPtr) ? configPtr : &CanIf_Config;
#else
	(void)configPtr;   /* 单工程一份配置 */
#endif
	for (i = 0u; i < CANIF_CONFIG->numOfCtrls; i++)
	{
		CANIF_CONFIG->CtrlContexts[i].PduMode = CANIF_OFFLINE;
#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
		CANIF_CONFIG->CtrlContexts[i].txTimeoutTimer = 0u;
#endif
#ifdef USE_MIRROR
		CANIF_CONFIG->CtrlContexts[i].bMirroringActive = FALSE;
#endif
	}

#if CANIF_RX_PACKET_POOL_SIZE > 0
	STAILQ_INIT(&s_rxPackets);
	mp_init(&s_rxPool, (uint8_t *)&s_rxSlots, sizeof(CanIf_RxPacketType),
	        ARRAY_SIZE(s_rxSlots));
#endif
#if CANIF_TX_PACKET_POOL_SIZE > 0
	STAILQ_INIT(&s_txPackets);
	mp_init(&s_txPool, (uint8_t *)&s_txSlots, sizeof(CanIf_TxPacketType),
	        ARRAY_SIZE(s_txSlots));
#endif
}

Std_ReturnType CanIf_SetControllerMode(uint8_t controllerId,
                                       Can_ControllerStateType controllerMode)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x03, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x03,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE((CAN_CS_STARTED == controllerMode) ||
	             (CAN_CS_STOPPED == controllerMode) ||
	             (CAN_CS_SLEEP == controllerMode), 0x03,
	             CANIF_E_PARAM_CTRLMODE, return E_NOT_OK);

#ifdef USE_MIRROR
	if ((TRUE == CANIF_CONFIG->CtrlContexts[controllerId].bMirroringActive) &&
	    (CAN_CS_STARTED == controllerMode))
	{
		Mirror_ReportCanState(controllerId, MIRROR_CAN_NS_BUS_ONLINE);
	}
#endif

	return Can_SetControllerMode(controllerId, controllerMode);
}

Std_ReturnType CanIf_GetControllerMode(uint8_t controllerId,
                                       Can_ControllerStateType *controllerModePtr)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x04, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x04,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE(NULL != controllerModePtr, 0x04, CANIF_E_PARAM_POINTER,
	             return E_NOT_OK);

	return Can_GetControllerMode(controllerId, controllerModePtr);
}

Std_ReturnType CanIf_SetPduMode(uint8_t controllerId,
                                CanIf_PduModeType pduModeRequest)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x09, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x09,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE(pduModeRequest <= CANIF_ONLINE, 0x09,
	             CANIF_E_PARAM_PDU_MODE, return E_NOT_OK);

	CANIF_CONFIG->CtrlContexts[controllerId].PduMode = pduModeRequest;

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
	if (CANIF_ONLINE != pduModeRequest)
	{
		CANIF_CONFIG->CtrlContexts[controllerId].txTimeoutTimer = 0u;
	}
#endif

#if CANIF_TX_PACKET_POOL_SIZE > 0
	if (CANIF_ONLINE != pduModeRequest)
	{
		/* @SWS_CANIF_00073 / @SWS_CANIF_00489：切离 ONLINE 必须清空 CanIf 的
		 * 发送缓冲，避免上线瞬间把旧帧发出去。清空只动"还没交给 CanDrv"的帧；
		 * 已经在硬件里的帧无法撤回，其晚到确认由 CanIf_TxConfirmation() 按
		 * 新模式丢弃（见那里的说明）。 */
		EnterCritical();
		STAILQ_INIT(&s_txPackets);
		mp_init(&s_txPool, (uint8_t *)&s_txSlots, sizeof(CanIf_TxPacketType),
		        ARRAY_SIZE(s_txSlots));
		ExitCritical();
	}
#endif

	/* RX 池里的帧不在这里清：切到 OFFLINE 时由分发前的模式检查丢弃，
	 * 切到 TX_OFFLINE/TX_OFFLINE_ACTIVE 时接收仍应放行（@SWS_CANIF_00489/00137），
	 * 排队中的帧正好继续上报。这保证"模式切换瞬间"不会把仍在接收的通道误关。 */

	return E_OK;
}

Std_ReturnType CanIf_GetPduMode(uint8_t controllerId, CanIf_PduModeType *pduModePtr)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x0A, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x0A,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE(NULL != pduModePtr, 0x0A, CANIF_E_PARAM_POINTER, return E_NOT_OK);

	*pduModePtr = CANIF_CONFIG->CtrlContexts[controllerId].PduMode;

	return E_OK;
}

/* ============================ [ 公共：发送与确认 ] ============================ */

Std_ReturnType CanIf_Transmit(PduIdType txPduId, const PduInfoType *pdu)
{
	Std_ReturnType ret;

	ret = CanIf_TransmitOne(txPduId, pdu);

#if CANIF_TX_PACKET_POOL_SIZE > 0
	if (CAN_BUSY == ret)
	{
		if (pdu->SduLength <= CANIF_TX_PACKET_DATA_SIZE)
		{
			CanIf_TxPacketType *packet =
			    (CanIf_TxPacketType *)mp_alloc(&s_txPool);
			if (NULL != packet)
			{
				packet->txPduId = txPduId;
				packet->length = pdu->SduLength;
				(void)memcpy(packet->data, pdu->SduDataPtr, pdu->SduLength);
				EnterCritical();
				STAILQ_INSERT_TAIL(&s_txPackets, packet, entry);
				ExitCritical();
				ret = E_OK;
			}
		}
	}
#endif

	return ret;
}

void CanIf_SetDynamicTxId(PduIdType txPduId, Can_IdType canId)
{
	const CanIf_TxPduType *txPdu;

	DET_VALIDATE(NULL != CANIF_CONFIG, 0x0C, CANIF_E_UNINIT, return);
	DET_VALIDATE(txPduId < CANIF_CONFIG->numOfTxPdus, 0x0C,
	             CANIF_E_INVALID_TXPDUID, return);

	txPdu = &CANIF_CONFIG->txPdus[txPduId];
	if (NULL != txPdu->p_canid)
	{
		*txPdu->p_canid = canId;
	}
}

void CanIf_TxConfirmation(PduIdType txPduId)
{
	const CanIf_TxPduType *txPdu;

	DET_VALIDATE(NULL != CANIF_CONFIG, 0x13, CANIF_E_UNINIT, return);
	DET_VALIDATE(txPduId < CANIF_CONFIG->numOfTxPdus, 0x13,
	             CANIF_E_PARAM_LPDU, return);

	txPdu = &CANIF_CONFIG->txPdus[txPduId];

	/* @SWS_CANIF_00073 / @SWS_CANIF_00489：OFFLINE 与 TX_OFFLINE 通道禁止调用
	 * 上层发送确认回调。切模式前已经交给硬件的帧可能在总线上继续发出、之后才
	 * 产生确认，这里同样丢弃 —— 这是 SWS 的明确要求，不能为了"让上层不卡死"
	 * 而补报确认。上层的恢复靠自身超时（CanTp 的 N_As/N_Cr、PduR 的确认管理），
	 * 超时到点会按传输失败收尾，不会永久等待。
	 *
	 * TX_OFFLINE_ACTIVE 的确认按 @SWS_CANIF_00072 应在 CanIf_Transmit() 内同步
	 * 模拟，不经过本回调；本工程没有启用 CanIfTxOfflineActiveSupport（无可配的
	 * CanIfTxOfflineActiveSupport 参数，模式按 TX_OFFLINE 处理，CanIf_Transmit
	 * 返回 E_NOT_OK、不产生确认），因此真实总线上的该模式晚到确认也一律丢弃。 */
	if (CANIF_ONLINE != CANIF_CONFIG->CtrlContexts[txPdu->ControllerId].PduMode)
	{
		return;
	}

	if (NULL != txPdu->txConfirm)
	{
		txPdu->txConfirm(txPdu->txPduId, E_OK);
	}

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM)
	CANIF_CONFIG->CtrlContexts[txPdu->ControllerId].txTimeoutTimer = 0u;
#endif
}

/* ============================ [ 公共：接收与总线事件 ] ============================ */

void CanIf_RxIndication(const Can_HwType *mailbox, const PduInfoType *pdu)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x14, CANIF_E_UNINIT, return);
	DET_VALIDATE((NULL != mailbox) && (NULL != pdu) && (NULL != pdu->SduDataPtr),
	             0x14, CANIF_E_PARAM_POINTER, return);

	/* @SWS_CANIF_00073：OFFLINE 通道不向上层指示接收。
	 * 这里先挡一次，避免离线帧占用 RX 池；CanIf_RxDispatch() 里还有一次，
	 * 用于覆盖"入池之后模式才切到 OFFLINE"的窗口。 */
	if ((mailbox->ControllerId < CANIF_CONFIG->numOfCtrls) &&
	    (CANIF_OFFLINE == CANIF_CONFIG->CtrlContexts[mailbox->ControllerId].PduMode))
	{
		return;
	}

#ifdef CANIF_USE_RX_CALLOUT
	if (E_OK != CanIf_UserRxCallout(mailbox, pdu))
	{
		return;
	}
#endif

#if CANIF_RX_PACKET_POOL_SIZE > 0
	{
		CanIf_RxPacketType *packet = NULL;

		if (pdu->SduLength <= CANIF_RX_PACKET_DATA_SIZE)
		{
			packet = (CanIf_RxPacketType *)mp_alloc(&s_rxPool);
			if (NULL != packet)
			{
				packet->mailbox = *mailbox;
				packet->length = pdu->SduLength;
				(void)memcpy(packet->data, pdu->SduDataPtr, pdu->SduLength);
				EnterCritical();
				STAILQ_INSERT_TAIL(&s_rxPackets, packet, entry);
				ExitCritical();
			}
		}
		if (NULL == packet)
		{
			/* 池满或超长：退化为同步分发，不丢帧 */
			CanIf_RxDispatch(mailbox, pdu);
		}
	}
#else
	/* 同步分发：`sdu` 指向 CanAc 的栈缓冲，必须在返回前消费完 */
	CanIf_RxDispatch(mailbox, pdu);
#endif
}

void CanIf_ControllerBusOff(uint8_t controllerId)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x16, CANIF_E_UNINIT, return);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x16,
	             CANIF_E_PARAM_CONTROLLERID, return);

#ifdef USE_CANSM
	CanSM_ControllerBusOff(controllerId);
#endif
#ifdef USE_MIRROR
	if (TRUE == CANIF_CONFIG->CtrlContexts[controllerId].bMirroringActive)
	{
		Mirror_ReportCanState(controllerId, MIRROR_CAN_NS_BUS_OFF);
	}
#endif
}

/* ============================ [ 回调：Can → CanIf ] ============================ */

void CanIf_ControllerModeIndication(uint8_t controllerId,
                                    Can_ControllerStateType controllerMode)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x17, CANIF_E_UNINIT, return);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x17,
	             CANIF_E_PARAM_CONTROLLERID, return);
	DET_VALIDATE((CAN_CS_STARTED == controllerMode) ||
	             (CAN_CS_STOPPED == controllerMode) ||
	             (CAN_CS_SLEEP == controllerMode), 0x17,
	             CANIF_E_PARAM_CTRLMODE, return);

#ifdef USE_CANSM
	/* SWS_CANIF_00699：转交 CanSM 记录/核对控制器模式 */
	CanSM_ControllerModeIndication(controllerId, controllerMode);
#endif
}

void CanIf_TrcvModeIndication(uint8_t transceiverId,
                              CanTrcv_TrcvModeType transceiverMode)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x18, CANIF_E_UNINIT, return);
	DET_VALIDATE(transceiverId < CANIF_CONFIG->numOfCtrls, 0x18,
	             CANIF_E_PARAM_TRCV, return);
	DET_VALIDATE(transceiverMode <= CANTRCV_TRCVMODE_NORMAL, 0x18,
	             CANIF_E_PARAM_TRCVMODE, return);

	/* 本工程没有 TrcvMode 的上层消费者（CanSM 无对应接口），保留校验不转发 */
}

void CanIf_ControllerErrorStatePassive(uint8_t controllerId,
                                       uint16_t rxErrorCounter,
                                       uint16_t txErrorCounter)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x19, CANIF_E_UNINIT, return);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x19,
	             CANIF_E_PARAM_CONTROLLERID, return);
	(void)rxErrorCounter;
	(void)txErrorCounter;

	/* 当前栈没有 Dem 消费者；接口保留，接线随 Dem 集成再做 */
}

void CanIf_ErrorNotification(uint8_t controllerId, Can_ErrorType errorType)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x1A, CANIF_E_UNINIT, return);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x1A,
	             CANIF_E_PARAM_CONTROLLERID, return);
	(void)errorType;

	/* 当前栈没有错误事件消费者（Dem 未接线）；接口保留 */
}

/* ============================ [ 公共：错误状态查询 ] ============================ */

Std_ReturnType CanIf_GetControllerErrorState(uint8_t controllerId,
                                             Can_ErrorStateType *errorStatePtr)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x51, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x51,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE(NULL != errorStatePtr, 0x51, CANIF_E_PARAM_POINTER,
	             return E_NOT_OK);

	return Can_GetControllerErrorState(controllerId, errorStatePtr);
}

Std_ReturnType CanIf_GetControllerTxErrorCounter(uint8_t controllerId,
                                                 uint8_t *txErrorCounterPtr)
{
	uint16_t counter = 0u;
	Std_ReturnType ret;

	DET_VALIDATE(NULL != CANIF_CONFIG, 0x52, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x52,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);
	DET_VALIDATE(NULL != txErrorCounterPtr, 0x52, CANIF_E_PARAM_POINTER,
	             return E_NOT_OK);

	ret = Can_GetControllerTxErrorCounter(controllerId, &counter);
	if (E_OK == ret)
	{
		*txErrorCounterPtr = (counter > 255u) ? 255u : (uint8_t)counter;
	}

	return ret;
}

/* ============================ [ 公共：周期处理 ] ============================ */

void CanIf_MainFunction_Fast(void)
{
#if CANIF_TX_PACKET_POOL_SIZE > 0
	PduInfoType pdu;
	CanIf_TxPacketType *packet = NULL;
	Std_ReturnType ret;
#endif

	DET_VALIDATE(NULL != CANIF_CONFIG, 0xF1, CANIF_E_UNINIT, return);

#if CANIF_RX_PACKET_POOL_SIZE > 0
	{
		PduInfoType rxPdu;
		CanIf_RxPacketType *rxPacket;

		EnterCritical();
		rxPacket = STAILQ_FIRST(&s_rxPackets);
		while (NULL != rxPacket)
		{
			STAILQ_REMOVE_HEAD(&s_rxPackets, entry);
			InterLeaveCritical();
			rxPdu.SduDataPtr = rxPacket->data;
			rxPdu.SduLength = rxPacket->length;
			rxPdu.MetaDataPtr = (uint8_t *)&rxPacket->mailbox;
			CanIf_RxDispatch(&rxPacket->mailbox, &rxPdu);
			mp_free(&s_rxPool, (uint8_t *)rxPacket);
			InterEnterCritical();
			rxPacket = STAILQ_FIRST(&s_rxPackets);
		}
		ExitCritical();
	}
#endif

#if CANIF_TX_PACKET_POOL_SIZE > 0
	EnterCritical();
	packet = STAILQ_FIRST(&s_txPackets);
	while (NULL != packet)
	{
		STAILQ_REMOVE_HEAD(&s_txPackets, entry);
		InterLeaveCritical();
		pdu.SduDataPtr = packet->data;
		pdu.SduLength = packet->length;
		pdu.MetaDataPtr = NULL;
		ret = CanIf_TransmitOne(packet->txPduId, &pdu);
		if (E_OK == ret)
		{
			mp_free(&s_txPool, (uint8_t *)packet);
		}
		InterEnterCritical();
		if (E_OK != ret)
		{
			break;   /* 驱动仍忙：留到下一拍 */
		}
		packet = STAILQ_FIRST(&s_txPackets);
	}
	ExitCritical();
#endif

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM) && (1 == CANIF_MAIN_FUNCTION_PERIOD)
	CanIf_MainFunction_TxTimeout();
#endif
}

void CanIf_MainFunction(void)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0xF2, CANIF_E_UNINIT, return);

#if defined(CANIF_USE_TX_TIMEOUT) && defined(USE_CANSM) && (1 != CANIF_MAIN_FUNCTION_PERIOD)
	CanIf_MainFunction_TxTimeout();
#endif
}

/* ============================ [ 公共：镜像与版本 ] ============================ */

#ifdef USE_MIRROR
Std_ReturnType CanIf_EnableBusMirroring(uint8_t controllerId, boolean mirroringActive)
{
	DET_VALIDATE(NULL != CANIF_CONFIG, 0x4C, CANIF_E_UNINIT, return E_NOT_OK);
	DET_VALIDATE(controllerId < CANIF_CONFIG->numOfCtrls, 0x4C,
	             CANIF_E_PARAM_CONTROLLERID, return E_NOT_OK);

	CANIF_CONFIG->CtrlContexts[controllerId].bMirroringActive = mirroringActive;

	return E_OK;
}
#endif

void CanIf_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x0B, CANIF_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CANIF;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
