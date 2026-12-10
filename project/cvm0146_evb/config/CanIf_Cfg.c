/**
 * @file    CanIf_Cfg.c
 * @brief   CanIf 配置表：RX 过滤表 + TX PDU 表 + 控制器上下文
 *
 * @details @section CANIFCFG_C_RX RX 过滤表的匹配规则
 *          `CanIf_RxDispatch()` 用**软件二分查找**在 `rxPdus[]` 里找目标：
 *          @code
 *          canid = Mailbox->CanId & CAN_CANID_MASK;   // 0x1FFFFFFF
 *          if (rxPdu->canid == (canid & rxPdu->mask)) 命中
 *          @endcode
 *          所以：
 *          - **表必须按 `canid` 升序排列**（二分查找的前提），否则在目标板上查不到；
 *          - `mask` 决定匹配精度：`0x1FFFFFFF` = ID 必须完全一致；
 *            要匹配一段 ID（如某个 PGN）就把低位清零；
 *          - 扩展帧不需要额外标记 —— `CanId` 的 bit31 在 `& CAN_CANID_MASK` 时被掩掉了。
 *
 *          @section CANIFCFG_C_ORDER 表顺序为什么重要
 *          二分查找要求有序。当前两条：`0x321` < `0x18FF0001`，顺序正确。
 *          M3 接 DBC 生成器后，生成器必须**排序后再输出**，
 *          否则症状是"某些报文偶尔收不到"——因为二分查找走错分支。
 *
 *          @section CANIFCFG_C_HOH hoh 字段填什么
 *          `hoh` 在 CanIf 里**只用于 Mirror 上报**，不参与分发
 *          （分发靠 `rxPduId`）。这里填真实的邮箱号，方便抓总线时对照。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-10 | binbina | 首版：2 收 2 发，含 29 位扩展帧 |
 */

#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "CanIf_Priv.h"

#include "Can_HwCfg.h"
#include "PduR_CanIf.h"     /* M3：诊断 PDU 要走 PduR 往上 */
#include "PduR_Cfg.h"       /* PDUR_CANTP_TO_DCM_RX / PDUR_DCM_TO_CANTP_TX */

/* ============================ [ 外部回调 ] ============================ */
/*
 * 这些是"CanIf 之上的那一层"，现在直接是应用（M3 接 PduR 后换成
 * `PduR_CanIfRxIndication` / `PduR_CanIfTxConfirmation`，本文件不用改结构）。
 *
 * 刻意不 include 应用头：CanIf 的配置由 `LibraryCanIf` 编译，
 * 它看不到应用层的头文件（也不该看到）。AS 的生成器用的是同一个手法，
 * 直接把 `void Xxx_RxIndication(...)` 的原型写进生成的 .c。
 */

/** @brief 收到一帧报文（应用实现） */
void App_CanIfRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr);

/** @brief 一帧发送完成（应用实现） */
void App_CanIfTxConfirmation(PduIdType TxPduId, Std_ReturnType result);

/** @brief Latch an LED bench command from the CAN receive interrupt. */
void LedBench_RxIndication(PduIdType rxPduId, const PduInfoType *pdu);

/* @generated BEGIN: CAN0 rx table */
/* ---- PduR 转发 shim（CAN0）----
 * 诊断 / Com / NM 是协议报文，交给 PduR；应用只看信号与统计。
 * CanIf 的 pduId 与 PduR 的 pathId 是两套编号，这里显式换算。
 */
static void CanIfCfg_DiagRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	(void)RxPduId;   /* 每条链路只有一个 PDU，不需要区分 */
	PduR_CanIfRxIndication((PduIdType)PDUR_CANIF_TO_CANTP_RX, PduInfoPtr);
}
static void CanIfCfg_DiagTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
	(void)TxPduId;
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CANTP_TX_CONFIRM, result);
}
static void CanIfCfg_ComRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	(void)RxPduId;   /* 每条链路只有一个 PDU，不需要区分 */
	PduR_CanIfRxIndication((PduIdType)PDUR_CANIF_TO_COM_RX, PduInfoPtr);
}
static void CanIfCfg_ComTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
	(void)TxPduId;
	PduR_CanIfTxConfirmation((PduIdType)PDUR_COM_TX_CONFIRM, result);
}
static void CanIfCfg_NmRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	(void)RxPduId;   /* 每条链路只有一个 PDU，不需要区分 */
	PduR_CanIfRxIndication((PduIdType)PDUR_CANIF_TO_CANNM_RX, PduInfoPtr);
}
static void CanIfCfg_NmTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
	(void)TxPduId;
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CANNM_TX_CONFIRM, result);
}

/**
 * @brief CAN0 接收过滤表（按 canid 升序，二分查找依赖它）
 * @warning 掩码项覆盖的区间之间不能重叠；重叠时命中哪一项取决于二分走向。
 *          软件掩码是 11/29 位原值，不是硬件移位值（硬件掩码在 Can_Cfg.c）。
 */
static const CanIf_RxPduType CanIf_RxPdus_CAN0[] = {
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_STD_FAST,
		0x000000A0u,			/* canid */
		0x000007F8u,	/* mask：区间 */
		7u,			/* hoh：mb7（STD_FAST） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_STD_LIGHT,
		0x00000100u,			/* canid */
		0x000007F8u,	/* mask：区间 */
		8u,			/* hoh：mb8（STD_LIGHT） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_STD_BODY,
		0x00000110u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		9u,			/* hoh：mb9（STD_BODY） */
	},
	{
		CanIfCfg_ComRxIndication,	/* rxInd */
		CANIF_RX_COM_TEST,
		0x00000201u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		14u,			/* hoh：mb14（COM_RX） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_TEST,
		0x00000321u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		1u,			/* hoh：mb1（TESTRX） */
	},
	{
		CanIfCfg_NmRxIndication,	/* rxInd */
		CANIF_RX_NM,
		0x00000500u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		12u,			/* hoh：mb12（NM_RX） */
	},
	{
		LedBench_RxIndication,	/* rxInd */
		CANIF_RX_LED_CONTROL,
		0x00000771u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		10u,			/* hoh：mb10（LED_CONTROL） */
	},
	{
		CanIfCfg_DiagRxIndication,	/* rxInd */
		CANIF_RX_DIAG_REQ,
		0x000007E0u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		5u,			/* hoh：mb5（DIAG_REQ） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_D,
		0x18FEA100u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		6u,			/* hoh：mb6（J1939_SEG_FE） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_C,
		0x18FEB100u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		6u,			/* hoh：mb6（J1939_SEG_FE） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_B,
		0x18FEC100u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		6u,			/* hoh：mb6（J1939_SEG_FE） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_ODO,
		0x18FEE000u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		6u,			/* hoh：mb6（J1939_SEG_FE） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_A,
		0x18FEF100u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		6u,			/* hoh：mb6（J1939_SEG_FE） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_EXT_TEST,
		0x18FF0001u,			/* canid */
		0x1FFFFFFFu,	/* mask：精确匹配 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_PGN,
		0x18FF0100u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_DOOR,
		0x18FF0200u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_WIPER,
		0x18FF0300u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_MULTI,
		0x18FF0400u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_ALARM,
		0x18FF0500u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_FAST,
		0x18FF0600u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
	{
		App_CanIfRxIndication,	/* rxInd */
		CANIF_RX_J1939_MAXID,
		0x18FFFF00u,			/* canid */
		0x1FFFFF00u,	/* mask：区间 */
		2u,			/* hoh：mb2（J1939_SEG_FF） */
	},
};
/* @generated END: CAN0 rx table */

/**
 * @brief CAN1 接收过滤表
 * @warning 同样**必须按 canid 升序**。当前只有一条，天然有序；
 *          加第二条时要注意"表内有序"，而不是"整表全局有序" ——
 *          `CanIf_RxDispatch()` 是按 `ControllerId` 选表后各自二分的。
 */
/* @generated BEGIN: CAN1 real matrix */
/* ---- PduR 回调 shim（CAN1）----
 *
 * 每条报文一个：`CanIf_TxPduType` 只有函数指针，pathId 只能靠
 * 「每条一个函数」带进去。先调 App 统计回调，再进 PduR。
 */
static void CanIfCfg_TxPduR_CAN1_LCSF(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_LCSF_TX, result);
} /* BCM_LCSF → CANIF_TX_CAN1_LCSF */
static void CanIfCfg_TxPduR_CAN1_CTRL(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_CTRL_TX, result);
} /* BCM_Ctrl → CANIF_TX_CAN1_CTRL */
static void CanIfCfg_TxPduR_CAN1_OEL(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_OEL_TX, result);
} /* BCM_OEL → CANIF_TX_CAN1_OEL */
static void CanIfCfg_TxPduR_CAN1_OWW(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_OWW_TX, result);
} /* BCM_OWW → CANIF_TX_CAN1_OWW */
static void CanIfCfg_TxPduR_CAN1_DOOR(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_DOOR_CTRL_TX, result);
} /* BCM_DoorCtrl → CANIF_TX_CAN1_DOOR */
static void CanIfCfg_TxPduR_CAN1_DM1(PduIdType TxPduId, Std_ReturnType result)
{
	App_CanIfTxConfirmation(TxPduId, result);      /* `!b` burst 的确认计数 */
	PduR_CanIfTxConfirmation((PduIdType)PDUR_CAN1_BCM_DM1_TX, result);
} /* BCM_DM1 → CANIF_TX_CAN1_DM1 */

/* ---- PduR 接收 shim（CAN1）----
 * 先喂 `!k` 的 pdu 计数（M19 判据），再交给 PduR。
 */
static void CanIfCfg_RxPduR_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_EOI(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_EOI_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_TCO1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_TCO1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ESCL1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ESCL1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ESCLM_PEPS(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ESCLM_PEPS_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_PEPS_ESCLM(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_PEPS_ESCLM_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_CRASH_NOTIFICATION(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_CRASH_NOTIFICATION_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ACL(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ACL_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ERC3(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ERC3_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ERC1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ERC1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ETC2(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ETC2_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_DM1_TPMS(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_DM1_TPMS_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_CCVS(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_CCVS_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_TIRE_CONDITION(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_TIRE_CONDITION_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_AMB_AMBIENT_CONDITIONS(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_AMB_AMBIENT_CONDITIONS_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_PEPS1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_PEPS1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_IC_MSG(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_IC_MSG_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_DW_STATE(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_DW_STATE_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_VCU_4(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_VCU_4_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ID1(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ID1_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ID2(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ID2_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ID3(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ID3_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_PEPS2(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_PEPS2_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ESCL_NM(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ESCL_NM_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_EEC3(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_EEC3_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ECC2(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ECC2_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_TP_DT(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_TP_DT_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_TP_CM(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_TP_CM_RX, PduInfoPtr);
}
static void CanIfCfg_RxPduR_CAN1_ETC5(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
	App_CanIfRxIndication(RxPduId, PduInfoPtr);   /* `!k` 的 pdu 计数（M19 判据） */
	PduR_CanIfRxIndication((PduIdType)PDUR_CAN1_ETC5_RX, PduInfoPtr);
}

static const CanIf_RxPduType CanIf_RxPdus_CAN1[] = {
	{
		CanIfCfg_RxPduR_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1,	/* rxInd */
		CANIF_RX_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1,
		0x0CF00400u,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_EOI,	/* rxInd */
		CANIF_RX_CAN1_EOI,
		0x0CFD9200u,			/* canid：PF=0xFD */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		12u,			/* hoh：mb12（PF=0xFD 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_TCO1,	/* rxInd */
		CANIF_RX_CAN1_TCO1,
		0x0CFE6CEEu,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ESCL1,	/* rxInd */
		CANIF_RX_CAN1_ESCL1,
		0x10FFB04Du,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ESCLM_PEPS,	/* rxInd */
		CANIF_RX_CAN1_ESCLM_PEPS,
		0x10FFB24Du,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_PEPS_ESCLM,	/* rxInd */
		CANIF_RX_CAN1_PEPS_ESCLM,
		0x10FFB634u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_CRASH_NOTIFICATION,	/* rxInd */
		CANIF_RX_CAN1_CRASH_NOTIFICATION,
		0x14F02B54u,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ACL,	/* rxInd */
		CANIF_RX_CAN1_ACL,
		0x18EEFF00u,			/* canid：PF=0xEE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		10u,			/* hoh：mb10（PF=0xEE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ERC3,	/* rxInd */
		CANIF_RX_CAN1_ERC3,
		0x18F00000u,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ERC1,	/* rxInd */
		CANIF_RX_CAN1_ERC1,
		0x18F0000Fu,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1,	/* rxInd */
		CANIF_RX_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1,
		0x18F0010Bu,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ETC2,	/* rxInd */
		CANIF_RX_CAN1_ETC2,
		0x18F00503u,			/* canid：PF=0xF0 */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		11u,			/* hoh：mb11（PF=0xF0 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1,	/* rxInd */
		CANIF_RX_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1,
		0x18FD0700u,			/* canid：PF=0xFD */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		12u,			/* hoh：mb12（PF=0xFD 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5,	/* rxInd */
		CANIF_RX_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5,
		0x18FDC40Bu,			/* canid：PF=0xFD */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		12u,			/* hoh：mb12（PF=0xFD 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1,	/* rxInd */
		CANIF_RX_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1,
		0x18FE4F0Bu,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_DM1_TPMS,	/* rxInd */
		CANIF_RX_CAN1_DM1_TPMS,
		0x18FECA33u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1,	/* rxInd */
		CANIF_RX_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1,
		0x18FEF100u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_CCVS,	/* rxInd */
		CANIF_RX_CAN1_CCVS,
		0x18FEF121u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_TIRE_CONDITION,	/* rxInd */
		CANIF_RX_CAN1_TIRE_CONDITION,
		0x18FEF433u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_AMB_AMBIENT_CONDITIONS,	/* rxInd */
		CANIF_RX_CAN1_AMB_AMBIENT_CONDITIONS,
		0x18FEF500u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_PEPS1,	/* rxInd */
		CANIF_RX_CAN1_PEPS1,
		0x18FF0534u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_IC_MSG,	/* rxInd */
		CANIF_RX_CAN1_IC_MSG,
		0x18FF0917u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_DW_STATE,	/* rxInd */
		CANIF_RX_CAN1_DW_STATE,
		0x18FF0CECu,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_VCU_4,	/* rxInd */
		CANIF_RX_CAN1_VCU_4,
		0x18FF12EFu,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ID1,	/* rxInd */
		CANIF_RX_CAN1_ID1,
		0x18FF4C56u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ID2,	/* rxInd */
		CANIF_RX_CAN1_ID2,
		0x18FF4D56u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ID3,	/* rxInd */
		CANIF_RX_CAN1_ID3,
		0x18FF4E56u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_PEPS2,	/* rxInd */
		CANIF_RX_CAN1_PEPS2,
		0x18FF7534u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ESCL_NM,	/* rxInd */
		CANIF_RX_CAN1_ESCL_NM,
		0x18FF904Du,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_EEC3,	/* rxInd */
		CANIF_RX_CAN1_EEC3,
		0x18FFBA19u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ECC2,	/* rxInd */
		CANIF_RX_CAN1_ECC2,
		0x18FFBC19u,			/* canid：PF=0xFF */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		14u,			/* hoh：mb14（PF=0xFF 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_TP_DT,	/* rxInd */
		CANIF_RX_CAN1_TP_DT,
		0x1CEBFF21u,			/* canid：PF=0xEB */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		8u,			/* hoh：mb8（PF=0xEB 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_TP_CM,	/* rxInd */
		CANIF_RX_CAN1_TP_CM,
		0x1CECFF21u,			/* canid：PF=0xEC */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		9u,			/* hoh：mb9（PF=0xEC 段） */
	},
	{
		CanIfCfg_RxPduR_CAN1_ETC5,	/* rxInd */
		CANIF_RX_CAN1_ETC5,
		0x1CFEC321u,			/* canid：PF=0xFE */
		0x1FFFFFFFu,	/* mask：精确匹配（29 位全比较，含源地址） */
		13u,			/* hoh：mb13（PF=0xFE 段） */
	},
};
/* @generated END: CAN1 real matrix */





/* ============================ [ TX PDU 表 ] ============================ */

/**
 * @brief CAN0 发送 PDU 表
 * @note  `hoh` 用 `CAN_HW_HTH_*` 宏引用 `Can_Cfg.c` 的 HTH 表，
 *        避免"CanIf 指向了别的邮箱"这类静默错误。
 *        `ControllerId` 必须是 `CanIf_CtrlContexts[]` 的合法下标。
 */
/* @generated BEGIN: CanIf TX PDUs */
static const CanIf_TxPduType CanIf_TxPdus[] = {
	/* HTH0  · CAN0 mb0  · 0x123 HEARTBEAT */
	{
		App_CanIfTxConfirmation,      /* txConfirm */
		CANIF_TX_HEARTBEAT,   /* txPduId（canIfMacro） */
		0x123u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		0u,         /* hoh：HTH 0 */
		CANIF_CHL_CAN0,                 /* ControllerId */
	},
	/* HTH1  · CAN0 mb3  · 0x18FF0002 EXT_TX */
	{
		App_CanIfTxConfirmation,      /* txConfirm */
		CANIF_TX_EXT_TEST,   /* txPduId（canIfMacro） */
		0x18FF0002u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		1u,         /* hoh：HTH 1 */
		CANIF_CHL_CAN0,                 /* ControllerId */
	},
	/* HTH2  · CAN1 mb0  · 0x124 CANIF_TX_CAN1_TEST */
	{
		App_CanIfTxConfirmation,      /* txConfirm */
		CANIF_TX_CAN1_TEST,   /* txPduId（canIfMacro） */
		0x124u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		2u,         /* hoh：HTH 2 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH3  · CAN0 mb0  · 0x7E8 CANIF_TX_DIAG_RESP */
	{
		CanIfCfg_DiagTxConfirmation,      /* txConfirm */
		CANIF_TX_DIAG_RESP,   /* txPduId（canIfMacro） */
		0x7E8u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		3u,         /* hoh：HTH 3 */
		CANIF_CHL_CAN0,                 /* ControllerId */
	},
	/* HTH4  · CAN0 mb0  · 0x500 CANIF_TX_NM */
	{
		CanIfCfg_NmTxConfirmation,      /* txConfirm */
		CANIF_TX_NM,   /* txPduId（canIfMacro） */
		0x500u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		4u,         /* hoh：HTH 4 */
		CANIF_CHL_CAN0,                 /* ControllerId */
	},
	/* HTH5  · CAN0 mb0  · 0x200 CANIF_TX_COM_TEST */
	{
		CanIfCfg_ComTxConfirmation,      /* txConfirm */
		CANIF_TX_COM_TEST,   /* txPduId（canIfMacro） */
		0x200u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		5u,         /* hoh：HTH 5 */
		CANIF_CHL_CAN0,                 /* ControllerId */
	},
	/* HTH6  · CAN1 mb0  · 0x18FE4021 CANIF_TX_CAN1_LCSF */
	{
		CanIfCfg_TxPduR_CAN1_LCSF,      /* txConfirm */
		CANIF_TX_CAN1_LCSF,   /* txPduId（canIfMacro） */
		0x18FE4021u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		6u,         /* hoh：HTH 6 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH7  · CAN1 mb0  · 0x18FF0C21 CANIF_TX_CAN1_CTRL */
	{
		CanIfCfg_TxPduR_CAN1_CTRL,      /* txConfirm */
		CANIF_TX_CAN1_CTRL,   /* txPduId（canIfMacro） */
		0x18FF0C21u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		7u,         /* hoh：HTH 7 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH8  · CAN1 mb0  · 0xCFDCC21 CANIF_TX_CAN1_OEL */
	{
		CanIfCfg_TxPduR_CAN1_OEL,      /* txConfirm */
		CANIF_TX_CAN1_OEL,   /* txPduId（canIfMacro） */
		0xCFDCC21u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		8u,         /* hoh：HTH 8 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH9  · CAN1 mb0  · 0x18FDCD21 CANIF_TX_CAN1_OWW */
	{
		CanIfCfg_TxPduR_CAN1_OWW,      /* txConfirm */
		CANIF_TX_CAN1_OWW,   /* txPduId（canIfMacro） */
		0x18FDCD21u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		9u,         /* hoh：HTH 9 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH10 · CAN1 mb0  · 0x18FE4E21 CANIF_TX_CAN1_DOOR */
	{
		CanIfCfg_TxPduR_CAN1_DOOR,      /* txConfirm */
		CANIF_TX_CAN1_DOOR,   /* txPduId（canIfMacro） */
		0x18FE4E21u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		10u,         /* hoh：HTH 10 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH11 · CAN1 mb0  · 0x18FECA21 CANIF_TX_CAN1_DM1 */
	{
		CanIfCfg_TxPduR_CAN1_DM1,      /* txConfirm */
		CANIF_TX_CAN1_DM1,   /* txPduId（canIfMacro） */
		0x18FECA21u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		11u,         /* hoh：HTH 11 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
	/* HTH12 · CAN1 mb0  · 0x772 CANIF_TX_LED_STATUS */
	{
		App_CanIfTxConfirmation,      /* txConfirm */
		CANIF_TX_LED_STATUS,   /* txPduId（canIfMacro） */
		0x772u,      /* canid */
		NULL,        /* p_canid：固定 ID */
		12u,         /* hoh：HTH 12 */
		CANIF_CHL_CAN1,                 /* ControllerId */
	},
};
/* @generated END: CanIf TX PDUs */





/* ============================ [ 控制器 ] ============================ */

/**
 * @brief 每个控制器的运行上下文（PDU 模式等），`CanIf_Init` 会改写
 * @note  必须是**非 const**：`CanIf_SetPduMode()` 会把 `PduMode` 改成 ONLINE。
 * @note  数组长度跟着通道宏走 —— 加通道时这里自动扩容，不会漏。
 */
static CanIf_CtrlContextType CanIf_CtrlContexts[CANIF_CHL_CAN1 + 1u];

/** @brief 每个控制器的 RX 过滤表与超时参数（下标与 CtrlContexts 一致） */
static const CanIf_CtrlConfigType CanIf_CtrlConfigs[] = {
	{
		CanIf_RxPdus_CAN0,                          /* rxPdus */
		(uint16_t)ARRAY_SIZE(CanIf_RxPdus_CAN0),    /* numOfRxPdus */
		/* 下面一项只在 CANIF_USE_TX_TIMEOUT && USE_CANSM 时存在 */
	},
	{
		CanIf_RxPdus_CAN1,                          /* rxPdus */
		(uint16_t)ARRAY_SIZE(CanIf_RxPdus_CAN1),    /* numOfRxPdus */
	},
};

/* ============================ [ 总表 ] ============================ */

const CanIf_ConfigType CanIf_Config = {
	CanIf_TxPdus,                               /* txPdus */
	CanIf_CtrlContexts,                         /* CtrlContexts */
	CanIf_CtrlConfigs,                          /* CtrlConfigs */
	(uint16_t)ARRAY_SIZE(CanIf_TxPdus),         /* numOfTxPdus */
	(uint8_t)ARRAY_SIZE(CanIf_CtrlContexts),    /* numOfCtrls */
};

/* ============================ [ 配置自检 ] ============================ */

/**
 * @brief 检查接收过滤表是否满足二分查找的前置条件
 * @retval true  两张表都合法
 * @retval false 有项自身不合法，或有乱序
 *
 * @details 为什么需要它：`CanIf_RxDispatch()`（`CanIf.c:104`）用**二分查找**，
 *          但 C 语言没法在编译期检查"数组是否有序"，所以只能在初始化时验一遍。
 *
 *          检查两条：
 *          1. **每一项都落在自己的掩码区间内** —— `canid & mask == canid`。
 *             不满足时这条**永远匹配不上**（比较的是"掩码后的来帧 ID"与
 *             "原样存储的 canid"是否相等）。典型错法：写 `canid=0x18FF0100`
 *             却配 `mask=0x1FFF0000`，`0x18FF0100 & 0x1FFF0000 = 0x18FF0000`
 *             `!= 0x18FF0100`，于是静默失效。
 *          2. **全表按 `canid` 严格升序**（精确项与掩码项一起比）。
 *
 *          违反任何一条都**不会报错**，症状只是"某条报文收不到"。
 *          本工程真的踩过：加 J1939 报文时把 `0x18FF0001` 留在原位
 *          （排在 `0x18FExxxx` 之前），结果它自己收不到了，
 *          而新加的四条全正常 —— 看起来像"老功能被新配置破坏"。
 *
 * @note  **不检查"掩码区间是否重叠"**，这是刻意的：
 *        重叠与否取决于 `canid` 的**高位**，而掩码可能只覆盖低位。
 *        例如 CAN0 的 `0x0A0 + mask 0x7F8` 只匹配 11 位标准 ID 的 bit3~10，
 *        扩展帧 `0x18FF00A0` 的低 11 位同样是 `0x0A0` —— 按"区间重叠"
 *        判会报错，但实际运行完全正常（扩展帧由 J1939 段邮箱先收走）。
 *        写成通用检查会大量误报，反而把这个函数变成"永远在警告"的噪声。
 *        重叠由**表的设计者**保证，见各表顶部的注释。
 */
bool CanIfCfg_CheckRxOrder(void)
{
	const CanIf_CtrlConfigType *ctrl;
	const CanIf_RxPduType *p;
	uint16_t i;
	uint8_t c;

	for (c = 0u; c < CanIf_Config.numOfCtrls; c++) {
		ctrl = &CanIf_Config.CtrlConfigs[c];

		for (i = 0u; i < ctrl->numOfRxPdus; i++) {
			p = &ctrl->rxPdus[i];

			/* 1) 自身必须落在自己的掩码区间内 */
			if ((p->canid & p->mask) != p->canid) {
				return false;
			}

			/* 2) 与上一项严格升序（精确项和掩码项一起比） */
			if ((i > 0u) && (p->canid <= ctrl->rxPdus[i - 1u].canid)) {
				return false;
			}
		}
	}

	return true;
}
