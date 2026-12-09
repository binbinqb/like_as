/**
 * @file    CanAc.c
 * @brief   CVM0146 CAN 平台访问层：控制器生命周期、发送、中断与状态查询
 *
 * @details 分工：`Can.c`（驱动）只管状态机、HTH 校验与 `CAN_BUSY` 语义；
 *          本文件负责全部硬件动作 —— 时钟、邮箱表翻译、启停、收发中断、bus-off。
 *
 *          @section CANAC_RULES 本平台的四条硬约束（都来自实测，改动前先读）
 *
 *          1. **每通道只做一次完整 Configure。** 本平台 FlexCAN 一旦进过低功耗
 *             （`MCR.MDIS=1`）就再也出不来，`Configure` 内部的软复位往返会把
 *             通道永久报废。所以配置一次、之后 STARTED 只清 `FRZ`/`HALT`。
 *          2. **STOPPED / SLEEP 只进 freeze+halt。** 不写 `MDIS`、不关模块时钟。
 *             节点睡眠电流由收发器决定（CanSM 控 STB），MCU 侧省电归 EcuM/Mcu。
 *          3. **厂商驱动的每个握手都会死等。** 必须通过 `waitExpired` 回调给预算，
 *             预算用尽置粘滞的 `waitFailed`，调用方回读它决定成败。
 *          4. **TX 邮箱必须开中断。** 发送完成中断是 `s_txPending` 的唯一释放点，
 *             关掉的表现是"首帧能发、之后永远 CAN_BUSY"。
 *
 *          背景证据见 `doc/设计评审/CAN协议栈规范符合性与重写方案.md`。
 *
 * @author  binbina
 * @version V2.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V2.0.0 | 2026-12-09 | binbina | 按可读性重写：小函数分段、注释只留约束与原因、调试拆分到 CanAcDbg.c |
 */

#include "CanAc_Local.h"
#include "CanAc.h"

#include "CanIf.h"
#include "CanIf_Can.h"   /* CanAc 上行：RxIndication / TxConfirmation / ControllerBusOff */
#include "Det.h"

/* ============================ [ 常量 ] ============================ */

/** @brief 位时序采样跳宽：相对位时间 0.01% 单位 */
#define CANAC_SJW_PERMILLE      (2500u)

/** @brief 单控制器邮箱条数上限（翻译表维度） */
#define CANAC_MAX_MSG_CFGS      (32u)

/**
 * @brief 单次等待的轮询预算
 * @note  正常握手只需几个总线周期；这里给"几十毫秒"量级，只为防死机
 */
#define CANAC_WAIT_SPIN_LIMIT   (200000u)

/** @brief 工程配置表（定义在 Can_Cfg.c，声明在 Can_Priv.h） */
#define CAN_CONFIG              (&Can_Config)

/* ============================ [ 数据 ] ============================ */

/** @brief 每通道独立的等待上下文（共用计数器会互相吃预算） */
typedef struct
{
	volatile uint32_t spin;
} CanAc_WaitCtxType;

static CanAc_WaitCtxType s_waitCtx[CAN_CFG_NUM_CHANNELS];

/** @brief 翻译后的厂商格式邮箱表 */
static FlexCanDrv_MsgCfgType s_flexCfgs[CAN_CFG_NUM_CHANNELS][CANAC_MAX_MSG_CFGS];

/** @brief 每通道实际翻译出的邮箱条数 */
static uint8_t s_flexCfgNum[CAN_CFG_NUM_CHANNELS];

/** @brief 该通道是否已完成过一次完整 Configure */
static bool s_configured[CAN_CFG_NUM_CHANNELS];

/** @brief 发送句柄：邮箱表下标 → CanIf_TxConfirmation 的 TxPduId */
static PduIdType s_txHandle[CAN_CFG_NUM_CHANNELS][CANAC_MAX_MSG_CFGS];

/** @brief 发送占用：受理置位、TX 完成中断释放，忙时返回 CAN_BUSY */
static bool s_txPending[CAN_CFG_NUM_CHANNELS][CANAC_MAX_MSG_CFGS];

/** @brief 接收帧计数（每通道） */
static uint32_t s_rxTotal[CAN_CFG_NUM_CHANNELS];

/** @brief 按邮箱号分开的接收帧计数（区分"硬件没收"与"CanIf 过滤"） */
static uint32_t s_rxPerMb[CAN_CFG_NUM_CHANNELS][CANAC_MAX_MB];

/** @brief 邮箱中断进入次数 */
static uint32_t s_isrCount[CAN_CFG_NUM_CHANNELS];

/** @brief bus-off 累计次数（中断写、主循环读；饱和 0xFFFF 不回零） */
static volatile uint16_t s_busOffCnt[CAN_CFG_NUM_CHANNELS];

/** @brief 首次 bus-off 现场（只记第一次，后续不覆盖） */
static FlexCanDrv_ErrStatusType s_busOffSnap[CAN_CFG_NUM_CHANNELS];

/* ============================ [ 驱动对象与等待预算 ] ============================ */

FlexCanDrvType *CanAc_DriverObj(uint8_t controller)
{
	switch (controller)
	{
	case 0u:
		return &g_mcu.flexCanDrv0;
	case 1u:
		return &g_mcu.flexCanDrv1;
	default:
		return NULL;
	}
}

/**
 * @brief 厂商驱动的超时回调
 * @param[in] context 本通道的 `CanAc_WaitCtxType`
 * @retval true 预算用尽
 */
static bool CanAc_WaitExpired(void *context)
{
	CanAc_WaitCtxType *ctx = (CanAc_WaitCtxType *)context;

	if (ctx == NULL)
	{
		return false;   /* 无上下文无法计时；正常路径不会走到 */
	}

	return (++ctx->spin > CANAC_WAIT_SPIN_LIMIT) ? true : false;
}

/**
 * @brief 安装等待钩子、重置预算并取驱动对象
 * @note  每次调厂商驱动前都要调：`waitFailed` 是粘滞标志，不清会让本次调用立即失败
 */
static FlexCanDrvType *CanAc_WaitBegin(uint8_t controller)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);

	if (obj == NULL)
	{
		return NULL;
	}

	s_waitCtx[controller].spin = 0u;
	obj->waitExpired = CanAc_WaitExpired;
	obj->waitContext = &s_waitCtx[controller];
	obj->waitFailed = false;

	return obj;
}

/* ============================ [ PCC 时钟 ] ============================ */

/**
 * @brief 使能该通道 CAN 模块的配置时钟与工作时钟
 *
 * @details 厂商驱动只在 `Configure()` 内部开时钟，而 CanSM 可能在第一次
 *          Configure 之前就请求 STOPPED/SLEEP。没有时钟时对 MCR 的写入全部无效，
 *          后续握手循环会永远等下去（表现为整机静默）。所以任何驱动调用前
 *          都必须先确保时钟已开。
 *
 * @note PCC 默认加锁，写位前先写解锁键；写完不重新加锁，与厂商做法一致。
 */
static bool CanAc_EnableClock(uint8_t controller)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	PccRegType *pcc;
	uint8_t en0;
	uint8_t en1;

	if ((obj == NULL) || (obj->pccReg == NULL))
	{
		return false;
	}
	pcc = obj->pccReg;

	PccReg_SetLockKey(pcc, 0x70637577u);

	if (0u == controller)
	{
		PccReg_SetCkEn1CfgCan0(pcc, 1u);
		PccReg_SetCkEn0Can0(pcc, 1u);
		en0 = PccReg_GetCkEn0Can0(pcc);
		en1 = PccReg_GetCkEn1CfgCan0(pcc);
	}
	else
	{
		PccReg_SetCkEn1CfgCan1(pcc, 1u);
		PccReg_SetCkEn0Can1(pcc, 1u);
		en0 = PccReg_GetCkEn0Can1(pcc);
		en1 = PccReg_GetCkEn1CfgCan1(pcc);
	}

	return ((en0 != 0u) && (en1 != 0u)) ? true : false;
}

/* ============================ [ 邮箱表翻译与查找 ] ============================ */

/**
 * @brief 中性邮箱表 → 厂商格式（只在首次 Init 调用一次）
 * @retval E_NOT_OK 表过长或通道非法；截断会变成静默故障，所以宁可失败
 */
static Std_ReturnType CanAc_TranslateCfgs(uint8_t controller)
{
	const CanHw_MsgTableType *table;
	uint8_t num;
	uint8_t i;

	if (controller >= CAN_CFG_NUM_CHANNELS)
	{
		return E_NOT_OK;
	}

	table = &CanHw_MsgTables[controller];
	num = table->num;
	if (num > CANAC_MAX_MSG_CFGS)
	{
		s_flexCfgNum[controller] = 0u;
		return E_NOT_OK;
	}

	for (i = 0u; i < num; i++)
	{
		const CanHw_MsgCfgType *src = &table->cfgs[i];
		FlexCanDrv_MsgCfgType *dst = &s_flexCfgs[controller][i];

		dst->msgBufId       = src->msgBufId;
		dst->msgBufLen      = src->msgBufLen;
		dst->msgId          = src->msgId;
		dst->isExtMsgId     = src->isExt;
		dst->msgType        = (src->dir == CAN_HW_MB_TX) ? FLEXCANDRV_MSGTYPE_TX
		                                                 : FLEXCANDRV_MSGTYPE_RX;
		dst->dlc            = (FlexCanDrv_DLCType)src->dlc;
		dst->isFd           = false;             /* 本工程只用经典 CAN */
		dst->intEnable      = src->intEnable;
		dst->individualMask = src->individualMask;
	}

	s_flexCfgNum[controller] = num;

	return E_OK;
}

/** @brief 已翻译邮箱条数 */
uint8_t CanAc_MsgCount(uint8_t controller)
{
	return (controller < CAN_CFG_NUM_CHANNELS) ? s_flexCfgNum[controller] : 0u;
}

/** @brief 第 index 条已翻译邮箱；越界返回 NULL */
const FlexCanDrv_MsgCfgType *CanAc_MsgCfg(uint8_t controller, uint8_t index)
{
	if ((controller >= CAN_CFG_NUM_CHANNELS) || (index >= s_flexCfgNum[controller]))
	{
		return NULL;
	}
	return &s_flexCfgs[controller][index];
}

/** @brief 邮箱号 → 翻译表下标；不存在返回 -1 */
static int32_t CanAc_FindMailbox(uint8_t controller, uint16_t msgBufId)
{
	uint32_t i;

	if (controller >= CAN_CFG_NUM_CHANNELS)
	{
		return -1;
	}

	for (i = 0u; i < (uint32_t)s_flexCfgNum[controller]; i++)
	{
		if (s_flexCfgs[controller][i].msgBufId == msgBufId)
		{
			return (int32_t)i;
		}
	}

	return -1;
}

/** @brief 邮箱号 → 中断掩码寄存器下标与位 */
static void CanAc_MailboxBit(uint16_t msgBufId, uint32_t *regId, uint32_t *bit)
{
	*regId = (uint32_t)msgBufId / 32u;
	*bit = (uint32_t)1u << ((uint32_t)msgBufId % 32u);
}

/* ============================ [ 生命周期：启动 ] ============================ */

/**
 * @brief 首次启动：整块配置 + 软复位 + 进 Normal 模式
 * @note  `cfg` 是栈变量；`FlexCanDrv_GetDefaultCfg()` 漏掉了部分字段，
 *        必须先清零再取默认值，否则残留栈内容会随机打开告警中断。
 */
static Std_ReturnType CanAc_ConfigureFirst(uint8_t controller,
                                           const Can_ChannelConfigType *config,
                                           FlexCanDrvType *obj)
{
	FlexCanDrv_ControllerCfgType cfg;
	uint32_t busClk = 0u;

	(void)memset(&cfg, 0, sizeof(cfg));
	FlexCanDrv_GetDefaultCfg(&cfg);

	cfg.clkSrc               = FLEXCANDRV_CLKSRC_CHICLK;   /* 模块时钟取 APB */
	cfg.fdEnable             = false;                      /* 经典 CAN */
	cfg.fdISOEnable          = false;
	cfg.fifoEnable           = false;                      /* 用邮箱逐帧匹配 ID */
	cfg.enhancefifoEnable    = false;
	cfg.individualMaskEnable = true;                       /* 每邮箱独立掩码 */
	cfg.msgBufDataLenSel     = FLEXCANDRV_MB_SIZE_BYTE_8;

	cfg.busoffIntEnable      = true;    /* 只开 bus-off；告警/错误中断会引发风暴 */
	cfg.errorIntEnable       = false;
	cfg.warningIntEnable     = false;

	cfg.msgNum               = s_flexCfgNum[controller];
	cfg.msgCfg               = s_flexCfgs[controller];

	/* 位时序必须用实际模块时钟算；写死会得到错误波特率 */
	(void)ClockDrv_GetFreq(&g_mcu.clockDrv, CLOCKDRV_APB, &busClk);
	FlexCanDrv_BitTimingCalc(&cfg.bitTiming, busClk, config->baudrate,
	                         (uint16_t)((uint32_t)config->samplePoint * 100u),
	                         (uint16_t)CANAC_SJW_PERMILLE, 0u);

	FlexCanDrv_Configure(obj, &cfg);

	return E_OK;
}

/**
 * @brief 再次启动：只清 freeze/halt，配置与掩码全部保留（O(1)）
 */
static Std_ReturnType CanAc_Restart(uint8_t controller, FlexCanDrvType *obj)
{
	(void)controller;
	FlexCanDrv_Start(obj);
	return E_OK;
}

/** @brief 按配置打开邮箱中断（TX 也必须开：它是发送完成为数不多的释放点） */
static void CanAc_EnableMailboxIrqs(uint8_t controller, FlexCanDrvType *obj)
{
	uint32_t i;

	for (i = 0u; i < (uint32_t)s_flexCfgNum[controller]; i++)
	{
		if (s_flexCfgs[controller][i].intEnable)
		{
			FlexCanDrv_EnableMsgObjInterrupt(obj,
			                                 (uint8_t)s_flexCfgs[controller][i].msgBufId);
		}
	}
}

/** @brief 打开该通道用到的 NVIC 中断 */
static void CanAc_EnableNvic(uint8_t controller)
{
	if (0u == controller)
	{
		IrqDrv_EnableIrq(CAN0_ORed_0_15_MB_IRQn);
		/* 标准帧段邮箱 16/17 落在 16~31 组；漏掉这条会让它们一直满着 */
		IrqDrv_EnableIrq(CAN0_ORed_16_31_MB_IRQn);
		IrqDrv_EnableIrq(CAN0_ORed_IRQn);          /* bus-off 上报 */
	}
	else if (1u == controller)
	{
		IrqDrv_EnableIrq(CAN1_ORed_0_15_MB_IRQn);
		IrqDrv_EnableIrq(CAN1_ORed_IRQn);
	}
	else
	{
		/* 多通道时在此扩展 */
	}
}

/**
 * @brief 启动控制器（`Can_SetControllerMode(STARTED)` 的落地实现）
 * @retval E_OK     已启动
 * @retval E_NOT_OK 通道非法、表翻译失败或硬件握手超时
 */
static Std_ReturnType CanAc_StartController(uint8_t controller,
                                            const Can_ChannelConfigType *config)
{
	FlexCanDrvType *obj;

	if ((config == NULL) || (controller >= CAN_CFG_NUM_CHANNELS))
	{
		return E_NOT_OK;
	}

	obj = CanAc_WaitBegin(controller);
	if (obj == NULL)
	{
		return E_NOT_OK;
	}

	if (E_OK != CanAc_TranslateCfgs(controller))
	{
		return E_NOT_OK;
	}

	if (!s_configured[controller])
	{
		(void)CanAc_ConfigureFirst(controller, config, obj);
	}
	else
	{
		(void)CanAc_Restart(controller, obj);
	}

	/* Configure/Start 内部握手失败会提前 return，只能回看标志。
	 * 不检查的后果：控制器实际没启动却记为 STARTED，之后永远跳过启动。 */
	if (obj->waitFailed)
	{
		Platform_Printf("[can] ch%u start timeout (MCR=0x%08x)\n",
		                (unsigned)controller, (unsigned)obj->flexCanReg->MCR);
		return E_NOT_OK;
	}
	s_configured[controller] = true;

	CanAc_EnableMailboxIrqs(controller, obj);
	CanAc_EnableNvic(controller);

	return E_OK;
}

/* ============================ [ 生命周期：停止与睡眠 ] ============================ */

/**
 * @brief 停止控制器（`CAN_CS_STOPPED`）：只进 freeze+halt，不碰低功耗
 *
 * @details 不能调 `SoftReset`/写 `MDIS`：一旦进过低功耗通道就再也出不来（见
 *          文件头约束 1/2）。复位后模块默认就在低功耗态时直接报成功 ——
 *          那本身就意味着"不会在总线上通信"。
 */
static Std_ReturnType CanAc_StopController(uint8_t controller)
{
	FlexCanDrvType *obj;

	obj = CanAc_WaitBegin(controller);
	if (obj == NULL)
	{
		return E_NOT_OK;
	}

	/* CanSM 可能在首次 Configure 之前就请求 STOPPED，此时也要先有时钟才能写 freeze */
	if (!CanAc_EnableClock(controller))
	{
		Platform_Printf("[can] ch%u PCC clock enable failed\n", (unsigned)controller);
		return E_NOT_OK;
	}

	if (0u != FlexCanReg_GetLowPowerAck(obj->flexCanReg))
	{
		return E_OK;   /* 已在低功耗：语义上等同已停止 */
	}

	FlexCanReg_SetFreezeMode(obj->flexCanReg, true);
	FlexCanReg_SetHaltMode(obj->flexCanReg, true);

	while (0u == FlexCanReg_GetFreezeAck(obj->flexCanReg))
	{
		if (CanAc_WaitExpired(obj->waitContext))
		{
			Platform_Printf("[can] ch%u freeze timeout (MCR=0x%08x LPMACK=%u)\n",
			                (unsigned)controller, (unsigned)obj->flexCanReg->MCR,
			                (unsigned)FlexCanReg_GetLowPowerAck(obj->flexCanReg));
			return E_NOT_OK;
		}
	}

	return E_OK;
}

/* ============================ [ 对外：AC 接口 ] ============================ */

Std_ReturnType CanAc_GlobalInit(const Can_ConfigType *Config)
{
	(void)Config;   /* 两路共用的一次性初始化当前无事可做 */
	return E_OK;
}

Std_ReturnType CanAc_GlobalDeInit(const Can_ConfigType *Config)
{
	(void)Config;
	return E_OK;
}

Std_ReturnType CanAc_Init(uint8_t Controller, const Can_ChannelConfigType *config)
{
	return CanAc_StartController(Controller, config);
}

Std_ReturnType CanAc_DeInit(uint8_t Controller, const Can_ChannelConfigType *config)
{
	(void)config;
	return CanAc_StopController(Controller);
}

Std_ReturnType CanAc_SetSleepMode(uint8_t Controller, const Can_ChannelConfigType *config)
{
	/* 与 STOPPED 完全相同：只进 freeze+halt；省电由收发器 STB（CanSM）负责 */
	return CanAc_DeInit(Controller, config);
}

bool CanAc_IsConfigured(uint8_t controller)
{
	return (controller < CAN_CFG_NUM_CHANNELS) ? s_configured[controller] : false;
}

Std_ReturnType CanAc_SetupPinMode(const Can_CtrlPinType *pin)
{
	(void)pin;   /* USE_PORT 下引脚由 Port_Cfg 统一配置，保留桩维持接口完整 */
	return E_OK;
}

Std_ReturnType CanAc_WritePin(const Can_CtrlPinType *pin, uint8_t value)
{
	(void)pin;
	(void)value;
	return E_OK;
}

/* ============================ [ 发送 ] ============================ */

Std_ReturnType CanAc_Transmit(uint8_t controller, uint16_t msgBufId,
                              const uint8_t *sdu, uint8_t length,
                              PduIdType swPduHandle)
{
	FlexCanDrvType *obj;
	FlexCanDrv_MsgObjType msg;
	const FlexCanDrv_MsgCfgType *cfg;
	int32_t mbIndex;

	obj = CanAc_DriverObj(controller);
	if ((sdu == NULL) || (obj == NULL))
	{
		return E_NOT_OK;
	}

	mbIndex = CanAc_FindMailbox(controller, msgBufId);
	if (mbIndex < 0)
	{
		return E_NOT_OK;   /* HTH 表与邮箱表不一致 */
	}
	cfg = CanAc_MsgCfg(controller, (uint8_t)mbIndex);
	if (cfg == NULL)
	{
		return E_NOT_OK;
	}

	if (s_txPending[controller][mbIndex])
	{
		return CAN_BUSY;   /* 上一帧未发完；覆盖会丢数据与确认句柄 */
	}

	s_txHandle[controller][mbIndex] = swPduHandle;
	s_txPending[controller][mbIndex] = true;

	memset(&msg, 0, sizeof(msg));
	msg.msgBufId = (uint8_t)msgBufId;
	msg.dlc = cfg->dlc;
	if (length > 0u)
	{
		(void)memcpy(&msg.data[0], sdu, (size_t)length);
	}

	/* 先写数据再触发：反过来会发出一帧上一次的数据 */
	FlexCanDrv_SetTxMsg(obj, &msg);
	FlexCanDrv_TransmitMsg(obj, &msg);

	return E_OK;
}

/* ============================ [ 邮箱中断 ] ============================ */

/**
 * @brief 邮箱中断主体：清标志、分发 RX、上报 TX 完成
 * @note  中断上下文；`CanIf_RxIndication` 必须同步消费 `sdu`（数据指针在栈上）
 */
static void CanAc_MbIsr(uint8_t controller)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	FlexCanDrv_MsgObjType msg;
	Can_HwType mailbox;
	PduInfoType pdu;
	uint32_t i;

	if (obj == NULL)
	{
		return;
	}

	for (i = 0u; i < (uint32_t)CanAc_MsgCount(controller); i++)
	{
		const FlexCanDrv_MsgCfgType *cfg = CanAc_MsgCfg(controller, (uint8_t)i);

		if ((cfg == NULL) || !FlexCanDrv_GetMsgObjFlag(obj, (uint8_t)cfg->msgBufId))
		{
			continue;
		}

		/* 先清标志再取数据：不清会立刻重入并读到同一帧 */
		FlexCanDrv_ClearMsgObjFlag(obj, (uint8_t)cfg->msgBufId);

		if (cfg->msgType == FLEXCANDRV_MSGTYPE_TX)
		{
			/* 先释放占用、再报确认：确认回调里可能立刻发下一帧 */
			s_txPending[controller][i] = false;
			CanIf_TxConfirmation(s_txHandle[controller][i]);
			continue;
		}

		memset(&msg, 0, sizeof(msg));
		msg.msgBufId = (uint8_t)cfg->msgBufId;
		FlexCanDrv_GetRxMsg(obj, &msg);

		mailbox.CanId = msg.msgId;
		if (cfg->isExtMsgId)
		{
			mailbox.CanId |= CAN_EXTENDED_ID_TYPE;   /* AUTOSAR：bit31 = 扩展帧 */
		}
		mailbox.Hoh = (Can_HwHandleType)cfg->msgBufId;
		mailbox.ControllerId = controller;

		/* 在交给 CanIf 之前记账：区分"硬件没收到"与"CanIf 过滤掉了" */
		s_rxTotal[controller]++;
		if (cfg->msgBufId < CANAC_MAX_MB)
		{
			s_rxPerMb[controller][cfg->msgBufId]++;
		}

		pdu.SduDataPtr = &msg.data[0];
		pdu.SduLength = msg.dlc;
		pdu.MetaDataPtr = NULL;

		CanIf_RxIndication(&mailbox, &pdu);
	}
}

void CAN0_ORed_0_15_MB_Handler(void)
{
	s_isrCount[0]++;
	CanAc_MbIsr(0u);
}

void CAN0_ORed_16_31_MB_Handler(void)
{
	s_isrCount[0]++;
	CanAc_MbIsr(0u);
}

void CAN1_ORed_0_15_MB_Handler(void)
{
	s_isrCount[1]++;
	CanAc_MbIsr(1u);
}

/**
 * @brief 错误中断：抓现场、计数、清发送占用、上报 CanIf
 * @note  顺序：读 ESR1 → 清三个中断源 → 记录 → 清占用 → 上报。
 *        恢复动作不放中断里（归 CanSM）；三个源必须都清，否则中断反复触发。
 */
static void CanAc_OredIsr(uint8_t controller)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	FlexCanDrv_ErrStatusType st;
	uint32_t i;

	if (obj == NULL)
	{
		return;
	}

	memset(&st, 0, sizeof(st));
	FlexCanDrv_GetErrorStatusFlag(obj, &st);
	FlexCanDrv_ClearErrStatusFlag(obj,
	                              (uint32_t)FLEXCANDRV_ESR_STATUS_BOFFINT_MASK |
	                              (uint32_t)FLEXCANDRV_ESR_STATUS_TWRNINT_MASK |
	                              (uint32_t)FLEXCANDRV_ESR_STATUS_RWRNINT_MASK);

	if (0u == st.busOffInt)
	{
		return;   /* 只可能是告警源（当前未开） */
	}

	if (0u == s_busOffCnt[controller])
	{
		s_busOffSnap[controller] = st;   /* 只留第一次的现场 */
	}
	if (s_busOffCnt[controller] != 0xFFFFu)
	{
		s_busOffCnt[controller]++;
	}

	/* 硬件丢弃待发帧后 TX 完成中断不会来；不清占用则该通道永久 CAN_BUSY */
	for (i = 0u; i < (uint32_t)CanAc_MsgCount(controller); i++)
	{
		const FlexCanDrv_MsgCfgType *cfg = CanAc_MsgCfg(controller, (uint8_t)i);

		if ((cfg != NULL) && (cfg->msgType == FLEXCANDRV_MSGTYPE_TX))
		{
			s_txPending[controller][i] = false;
		}
	}

	CanIf_ControllerBusOff(controller);
}

void CAN0_ORed_Handler(void)
{
	CanAc_OredIsr(0u);
}

void CAN1_ORed_Handler(void)
{
	CanAc_OredIsr(1u);
}

/* ============================ [ bus-off 查询（功能扩展） ] ============================ */

bool CanAc_GetBusOffInfo(uint8_t controller, Can_BusOffInfoType *info)
{
	const FlexCanDrv_ErrStatusType *snap;

	if ((info == NULL) || (controller >= CAN_CFG_NUM_CHANNELS))
	{
		return false;
	}

	snap = &s_busOffSnap[controller];

	info->count = s_busOffCnt[controller];
	info->fltConf = (uint8_t)snap->fltConfSts;
	info->errBits = (uint8_t)(((snap->bit1Err  != 0u) ? CAN_BUSOFF_ERR_BIT1  : 0u) |
	                          ((snap->bit0Err  != 0u) ? CAN_BUSOFF_ERR_BIT0  : 0u) |
	                          ((snap->ackErr   != 0u) ? CAN_BUSOFF_ERR_ACK   : 0u) |
	                          ((snap->crcErr   != 0u) ? CAN_BUSOFF_ERR_CRC   : 0u) |
	                          ((snap->formErr  != 0u) ? CAN_BUSOFF_ERR_FORM  : 0u) |
	                          ((snap->stuffErr != 0u) ? CAN_BUSOFF_ERR_STUFF : 0u));

	return true;
}

bool CanAc_IsBusOff(uint8_t controller)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	FlexCanDrv_ErrStatusType st;

	if (obj == NULL)
	{
		return false;
	}

	memset(&st, 0, sizeof(st));
	FlexCanDrv_GetErrorStatusFlag(obj, &st);

	return (st.fltConfSts == FLEXCANDRV_FLTCONFSTS_BUSOFF) ? true : false;
}

void CanAc_ClearBusOffInfo(uint8_t controller)
{
	if (controller >= CAN_CFG_NUM_CHANNELS)
	{
		return;
	}

	s_busOffCnt[controller] = 0u;
	memset(&s_busOffSnap[controller], 0, sizeof(s_busOffSnap[controller]));
}

/* ============================ [ 错误状态、计数与中断控制 ] ============================ */

bool CanAc_GetFaultConf(uint8_t controller, uint8_t *fltConf)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	FlexCanDrv_ErrStatusType st;

	if ((obj == NULL) || (fltConf == NULL))
	{
		return false;
	}

	memset(&st, 0, sizeof(st));
	FlexCanDrv_GetErrorStatusFlag(obj, &st);
	*fltConf = (uint8_t)st.fltConfSts;

	return true;
}

bool CanAc_GetErrorCounters(uint8_t controller, uint16_t *rx, uint16_t *tx)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);

	if ((obj == NULL) || (rx == NULL) || (tx == NULL) || (obj->flexCanReg == NULL))
	{
		return false;
	}

	*rx = (uint16_t)FlexCanReg_GetEcrRxerrcnt(obj->flexCanReg);
	*tx = (uint16_t)FlexCanReg_GetEcrTxerrcnt(obj->flexCanReg);

	return true;
}

bool CanAc_SetInterrupts(uint8_t controller, bool enable)
{
	FlexCanDrvType *obj = CanAc_DriverObj(controller);
	uint32_t i;

	if (obj == NULL)
	{
		return false;
	}

	/* 只翻转配置上开了中断的邮箱，未用邮箱的掩码位保持关闭 */
	for (i = 0u; i < (uint32_t)s_flexCfgNum[controller]; i++)
	{
		uint32_t regId;
		uint32_t bit;

		if (!s_flexCfgs[controller][i].intEnable)
		{
			continue;
		}
		CanAc_MailboxBit(s_flexCfgs[controller][i].msgBufId, &regId, &bit);

		if (enable)
		{
			FlexCanReg_SetMsgBufInterruptEnable(obj->flexCanReg, regId, bit);
		}
		else
		{
			/* SDK 的 Disable 语法是 `IMASK &= val`：要传"目标位为 0"的掩码 */
			FlexCanReg_SetMsgBufInterruptDisable(obj->flexCanReg, regId, ~bit);
		}
	}

	return true;
}

Std_ReturnType CanAc_SetBaudrate(uint8_t controller, uint32_t baudrate,
                                 uint8_t samplePoint)
{
	/* 本平台 Configure 只能做一次（约束 1），运行期改波特率需要完整重启路径，
	 * 当前不支持 —— 返回 E_NOT_OK 让上层报 DET，而不是假装成功后继续用旧波特率 */
	(void)controller;
	(void)baudrate;
	(void)samplePoint;

	return E_NOT_OK;
}

/* ============================ [ 收发器模式：过渡实现 ] ============================ */
/*
 * SWS_CANIF_00358 要求 CanIf_SetTrcvMode 转调 CanTrcv 驱动；本工程暂无 CanTrcv
 * 模块，由平台直接控制 STB 引脚。补齐 CanTrcv 后这两个函数整体迁出。
 */

Std_ReturnType CanIf_SetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType TransceiverMode)
{
	Std_ReturnType ret = E_OK;
	const Can_ChannelConfigType *config;

	DET_VALIDATE(TransceiverId < CAN_CONFIG->numOfChannels, 0xF1,
	             CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	DET_VALIDATE(TransceiverMode <= CANTRCV_TRCVMODE_NORMAL, 0xF1,
	             CAN_E_TRANSITION, return E_NOT_OK);

	config = &CAN_CONFIG->channelConfigs[TransceiverId];

#ifdef USE_PORT
	if (DIO_INVALID_CHANNEL != config->TrcvPinSTB)
	{
		if (CANTRCV_TRCVMODE_NORMAL == TransceiverMode)
		{
			Dio_WriteChannel(config->TrcvPinSTB,
			                 config->NormalValueOfTrcvPinSTB);
		}
		else
		{
			Dio_WriteChannel(config->TrcvPinSTB,
			                 (~config->NormalValueOfTrcvPinSTB) & STD_HIGH);
		}
	}
#else
	if (config->TrcvPinSTB < config->numOfCtrlPins)
	{
		if (CANTRCV_TRCVMODE_NORMAL == TransceiverMode)
		{
			ret = CanAc_WritePin(&config->CtrlPins[config->TrcvPinSTB],
			                     config->NormalValueOfTrcvPinSTB);
		}
		else
		{
			ret = CanAc_WritePin(&config->CtrlPins[config->TrcvPinSTB],
			                     (~config->NormalValueOfTrcvPinSTB) & STD_HIGH);
		}
	}
#endif

	if (E_OK == ret)
	{
		config->context->trcvMode = TransceiverMode;
	}

	return ret;
}

Std_ReturnType CanIf_GetTrcvMode(uint8_t TransceiverId,
                                 CanTrcv_TrcvModeType *TransceiverModePtr)
{
	DET_VALIDATE(TransceiverId < CAN_CONFIG->numOfChannels, 0xF2,
	             CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	DET_VALIDATE(NULL != TransceiverModePtr, 0xF2, CAN_E_PARAM_POINTER,
	             return E_NOT_OK);

	*TransceiverModePtr = CAN_CONFIG->channelConfigs[TransceiverId].context->trcvMode;

	return E_OK;
}

/* ============================ [ 压测计数（m14 台架） ] ============================ */

uint32_t Platform_CanRxTotal(uint8_t controller)
{
	return (controller < CAN_CFG_NUM_CHANNELS) ? s_rxTotal[controller] : 0u;
}

uint32_t Platform_CanRxByMb(uint8_t controller, uint8_t mb)
{
	if ((controller >= CAN_CFG_NUM_CHANNELS) || (mb >= CANAC_MAX_MB))
	{
		return 0u;
	}
	return s_rxPerMb[controller][mb];
}

uint32_t Platform_CanIsrCount(uint8_t controller)
{
	return (controller < CAN_CFG_NUM_CHANNELS) ? s_isrCount[controller] : 0u;
}

void Platform_CanResetRxCounters(void)
{
	uint8_t ch;

	for (ch = 0u; ch < CAN_CFG_NUM_CHANNELS; ch++)
	{
		s_rxTotal[ch] = 0u;
		s_isrCount[ch] = 0u;
		memset(s_rxPerMb[ch], 0, sizeof(s_rxPerMb[ch]));
	}
}
