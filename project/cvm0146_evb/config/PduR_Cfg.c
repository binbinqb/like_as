/**
 * @file    PduR_Cfg.c
 * @brief   PduR 路由表（由 tools/new_config_tool 从 pduR.yaml 生成）
 *
 * @generated
 *
 * @details 三张表一一对应：
 *          - `PduR_SrcPdu[i]` / `PduR_DstPdu[i]`：第 i 条路由的端点；
 *          - `PduR_RoutingPaths[i]`：把端点组合成一条路径，下标即 pathId。
 *          API 表放在本文件，按模块固定：端点只引用 `&PduR_<Module>Api`。
 *
 * @warning 路由表是**全量初始化**：增删路由必须同时更新三张表与
 *          `PduR_Cfg.h` 的编号宏（由同一份 pduR.yaml 生成，勿手改）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "PduR.h"
#include "PduR_Priv.h"
#include "PduR_Cfg.h"

#include "CanIf.h"
#include "CanNm.h"
#include "CanTp.h"
#include "Com.h"
#include "Dcm.h"
#include "CanIf_Cfg.h"
#include "Com_Cfg.h"

/* ============================ [ API 表 ] ============================ */

static const PduR_ApiType PduR_CanIfApi = {
	NULL,                  /* StartOfReception */
	NULL,                  /* CopyRxData */
	NULL,                  /* TpRxIndication */
	NULL,                  /* RxIndication */
	CanIf_Transmit,        /* Transmit */
	NULL,                  /* CopyTxData */
	NULL,                  /* TxConfirmation */
};

static const PduR_ApiType PduR_CanNmApi = {
	NULL,                  /* StartOfReception */
	NULL,                  /* CopyRxData */
	NULL,                  /* TpRxIndication */
	CanNm_RxIndication,    /* RxIndication */
	NULL,                  /* Transmit */
	NULL,                  /* CopyTxData */
	CanNm_TxConfirmation,  /* TxConfirmation */
};

static const PduR_ApiType PduR_CanTpApi = {
	NULL,                  /* StartOfReception */
	NULL,                  /* CopyRxData */
	NULL,                  /* TpRxIndication */
	CanTp_RxIndication,    /* RxIndication */
	CanTp_Transmit,        /* Transmit */
	NULL,                  /* CopyTxData */
	CanTp_TxConfirmation,  /* TxConfirmation */
};

static const PduR_ApiType PduR_ComApi = {
	NULL,                  /* StartOfReception */
	NULL,                  /* CopyRxData */
	NULL,                  /* TpRxIndication */
	Com_RxIndication,      /* RxIndication */
	NULL,                  /* Transmit */
	NULL,                  /* CopyTxData */
	Com_TxConfirmation,    /* TxConfirmation */
};

static const PduR_ApiType PduR_DcmApi = {
	Dcm_StartOfReception,  /* StartOfReception */
	Dcm_CopyRxData,        /* CopyRxData */
	Dcm_TpRxIndication,    /* TpRxIndication */
	NULL,                  /* RxIndication */
	NULL,                  /* Transmit */
	Dcm_CopyTxData,        /* CopyTxData */
	Dcm_TpTxConfirmation,  /* TxConfirmation */
};

/* ============================ [ 端点 ] ============================ */

static const PduR_PduType PduR_SrcPdu[PDUR_NUM_ROUTING_PATHS] = {
	/* 0：SDU 上行：CanTp（重组完）→ Dcm */
	{ PDUR_MODULE_CANTP, 0u, &PduR_CanTpApi },
	/* 1：SDU 下行：Dcm → CanTp（开始分段发送） */
	{ PDUR_MODULE_DCM, 0u, &PduR_DcmApi },
	/* 2：N-PDU 上行：CanIf（收到一帧 0x7E0）→ CanTp */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 3：N-PDU 发送确认：CanTp ← CanIf（0x7E8 那帧发出去了） */
	{ PDUR_MODULE_CANTP, 0u, &PduR_CanTpApi },
	/* 4：N-PDU 上行：CanIf（收到一帧 0x500）→ CanNm（M9） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 5：N-PDU 发送确认：CanNm ← CanIf（0x500 那帧发出去了，M9） */
	{ PDUR_MODULE_CANNM, 0u, &PduR_CanNmApi },
	/* 6：信号上行：CanIf → Com（M10） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 7：信号发送确认：Com ← CanIf（M10） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CANTEST_TX_TEST, &PduR_ComApi },
	/* 8：0x18FE4021 BCM_LCSF（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_LCSF_TX, &PduR_ComApi },
	/* 9：0x18FF0C21 BCM_Ctrl（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_CTRL_TX, &PduR_ComApi },
	/* 10：0x0CFDCC21 BCM_OEL（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_OEL_TX, &PduR_ComApi },
	/* 11：0x18FDCD21 BCM_OWW（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_OWW_TX, &PduR_ComApi },
	/* 12：0x18FE4E21 BCM_DoorCtrl（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_DOOR_CTRL_TX, &PduR_ComApi },
	/* 13：0x18FECA21 BCM_DM1（发送） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CAN1_BCM_DM1_TX, &PduR_ComApi },
	/* 14：0x14F02B54 Crash_Notification（接收，来自 NODE_54） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 15：0x18FEF500 AMB_Ambient_Conditions（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 16：0x18FF0534 PEPS1（接收，来自 NODE_34） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 17：0x18FF7534 PEPS2（接收，来自 NODE_34） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 18：0x10FFB634 PEPS_ESCLM（接收，来自 NODE_34） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 19：0x18EEFF00 ACL（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 20：0x0CFD9200 EOI（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 21：0x18F00503 ETC2（接收，来自 NODE_03） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 22：0x10FFB04D ESCL1（接收，来自 NODE_4D） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 23：0x10FFB24D ESCLM_PEPS（接收，来自 NODE_4D） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 24：0x18FF904D ESCL_NM（接收，来自 NODE_4D） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 25：0x18FF0CEC DW_State（接收，来自 NODE_EC） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 26：0x18FF0917 IC_MSG（接收，来自 NODE_17） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 27：0x0CF00400 EEC1_Electronic_Engine_Controller_1（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 28：0x18FEF121 CCVS（接收，来自 NODE_21） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 29：0x18FF12EF VCU_4（接收，来自 NODE_EF） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 30：0x0CFE6CEE TCO1（接收，来自 NODE_EE） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 31：0x18FEF433 TireCondition（接收，来自 NODE_33） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 32：0x18FECA33 DM1_TPMS（接收，来自 NODE_33） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 33：0x18F0010B EBC1_Electronic_Brake_Controller_1（接收，来自 NODE_0B） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 34：0x18FDC40B EBC5_Electronic_Brake_Controller_5（接收，来自 NODE_0B） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 35：0x18FD0700 DLCC1_Direct_Lamp_Control_Command_1（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 36：0x18FEF100 CCVS1_Cruise_Control_Vehicle_Speed_1（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 37：0x18FE4F0B VDC1_Vehicle_Dynamic_Stability_Control_1（接收，来自 NODE_0B） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 38：0x18F0000F ERC1（接收，来自 NODE_0F） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 39：0x18F00000 ERC3（接收，来自 NODE_00） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 40：0x1CFEC321 ETC5（接收，来自 NODE_21） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 41：0x18FFBA19 EEC3（接收，来自 NODE_19） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 42：0x18FFBC19 ECC2（接收，来自 NODE_19） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 43：0x18FF4C56 ID1（接收，来自 NODE_56） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 44：0x18FF4D56 ID2（接收，来自 NODE_56） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 45：0x18FF4E56 ID3（接收，来自 NODE_56） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 46：0x1CECFF21 TP_CM（接收，来自 NODE_21） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 47：0x1CEBFF21 TP_DT（接收，来自 NODE_21） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
	/* 48：0x200 信号测试帧（M10） */
	{ PDUR_MODULE_COM, (PduIdType)COM_CANTEST_TX_TEST, &PduR_ComApi },
	/* 49：0x201 信号测试帧（M10） */
	{ PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi },
};

static const PduR_PduType PduR_DstPdu[PDUR_NUM_ROUTING_PATHS][1] = {
	/* 0：→ DCM */
	{ { PDUR_MODULE_DCM, 0u, &PduR_DcmApi } },
	/* 1：→ CANTP */
	{ { PDUR_MODULE_CANTP, 0u, &PduR_CanTpApi } },
	/* 2：→ CANTP */
	{ { PDUR_MODULE_CANTP, 0u, &PduR_CanTpApi } },
	/* 3：→ CANIF */
	{ { PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi } },
	/* 4：→ CANNM */
	{ { PDUR_MODULE_CANNM, 0u, &PduR_CanNmApi } },
	/* 5：→ CANIF */
	{ { PDUR_MODULE_CANIF, 0u, &PduR_CanIfApi } },
	/* 6：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CANTEST_RX_TEST, &PduR_ComApi } },
	/* 7：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_COM_TEST, &PduR_CanIfApi } },
	/* 8：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_LCSF, &PduR_CanIfApi } },
	/* 9：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_CTRL, &PduR_CanIfApi } },
	/* 10：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_OEL, &PduR_CanIfApi } },
	/* 11：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_OWW, &PduR_CanIfApi } },
	/* 12：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_DOOR, &PduR_CanIfApi } },
	/* 13：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_CAN1_DM1, &PduR_CanIfApi } },
	/* 14：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_CRASH_NOTIFICATION_RX, &PduR_ComApi } },
	/* 15：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_AMB_AMBIENT_CONDITIONS_RX, &PduR_ComApi } },
	/* 16：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_PEPS1_RX, &PduR_ComApi } },
	/* 17：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_PEPS2_RX, &PduR_ComApi } },
	/* 18：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_PEPS_ESCLM_RX, &PduR_ComApi } },
	/* 19：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ACL_RX, &PduR_ComApi } },
	/* 20：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_EOI_RX, &PduR_ComApi } },
	/* 21：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ETC2_RX, &PduR_ComApi } },
	/* 22：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ESCL1_RX, &PduR_ComApi } },
	/* 23：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ESCLM_PEPS_RX, &PduR_ComApi } },
	/* 24：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ESCL_NM_RX, &PduR_ComApi } },
	/* 25：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_DW_STATE_RX, &PduR_ComApi } },
	/* 26：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_IC_MSG_RX, &PduR_ComApi } },
	/* 27：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1_RX, &PduR_ComApi } },
	/* 28：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_CCVS_RX, &PduR_ComApi } },
	/* 29：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_VCU_4_RX, &PduR_ComApi } },
	/* 30：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_TCO1_RX, &PduR_ComApi } },
	/* 31：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_TIRE_CONDITION_RX, &PduR_ComApi } },
	/* 32：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_DM1_TPMS_RX, &PduR_ComApi } },
	/* 33：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1_RX, &PduR_ComApi } },
	/* 34：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5_RX, &PduR_ComApi } },
	/* 35：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1_RX, &PduR_ComApi } },
	/* 36：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1_RX, &PduR_ComApi } },
	/* 37：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1_RX, &PduR_ComApi } },
	/* 38：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ERC1_RX, &PduR_ComApi } },
	/* 39：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ERC3_RX, &PduR_ComApi } },
	/* 40：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ETC5_RX, &PduR_ComApi } },
	/* 41：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_EEC3_RX, &PduR_ComApi } },
	/* 42：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ECC2_RX, &PduR_ComApi } },
	/* 43：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ID1_RX, &PduR_ComApi } },
	/* 44：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ID2_RX, &PduR_ComApi } },
	/* 45：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_ID3_RX, &PduR_ComApi } },
	/* 46：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_TP_CM_RX, &PduR_ComApi } },
	/* 47：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CAN1_TP_DT_RX, &PduR_ComApi } },
	/* 48：→ CANIF */
	{ { PDUR_MODULE_CANIF, (PduIdType)CANIF_TX_COM_TEST, &PduR_CanIfApi } },
	/* 49：→ COM */
	{ { PDUR_MODULE_COM, (PduIdType)COM_CANTEST_RX_TEST, &PduR_ComApi } },
};

/* ============================ [ 路由路径 ] ============================ */

static const PduR_RoutingPathType PduR_RoutingPaths[PDUR_NUM_ROUTING_PATHS] = {
	{
		&PduR_SrcPdu[PDUR_CANTP_TO_DCM_RX],
		PduR_DstPdu[PDUR_CANTP_TO_DCM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_DCM_TO_CANTP_TX],
		PduR_DstPdu[PDUR_DCM_TO_CANTP_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANIF_TO_CANTP_RX],
		PduR_DstPdu[PDUR_CANIF_TO_CANTP_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANTP_TX_CONFIRM],
		PduR_DstPdu[PDUR_CANTP_TX_CONFIRM],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANIF_TO_CANNM_RX],
		PduR_DstPdu[PDUR_CANIF_TO_CANNM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANNM_TX_CONFIRM],
		PduR_DstPdu[PDUR_CANNM_TX_CONFIRM],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANIF_TO_COM_RX],
		PduR_DstPdu[PDUR_CANIF_TO_COM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_COM_TX_CONFIRM],
		PduR_DstPdu[PDUR_COM_TX_CONFIRM],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_LCSF_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_LCSF_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_CTRL_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_CTRL_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_OEL_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_OEL_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_OWW_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_OWW_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_DOOR_CTRL_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_DOOR_CTRL_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_BCM_DM1_TX],
		PduR_DstPdu[PDUR_CAN1_BCM_DM1_TX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_CRASH_NOTIFICATION_RX],
		PduR_DstPdu[PDUR_CAN1_CRASH_NOTIFICATION_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_AMB_AMBIENT_CONDITIONS_RX],
		PduR_DstPdu[PDUR_CAN1_AMB_AMBIENT_CONDITIONS_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_PEPS1_RX],
		PduR_DstPdu[PDUR_CAN1_PEPS1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_PEPS2_RX],
		PduR_DstPdu[PDUR_CAN1_PEPS2_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_PEPS_ESCLM_RX],
		PduR_DstPdu[PDUR_CAN1_PEPS_ESCLM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ACL_RX],
		PduR_DstPdu[PDUR_CAN1_ACL_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_EOI_RX],
		PduR_DstPdu[PDUR_CAN1_EOI_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ETC2_RX],
		PduR_DstPdu[PDUR_CAN1_ETC2_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ESCL1_RX],
		PduR_DstPdu[PDUR_CAN1_ESCL1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ESCLM_PEPS_RX],
		PduR_DstPdu[PDUR_CAN1_ESCLM_PEPS_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ESCL_NM_RX],
		PduR_DstPdu[PDUR_CAN1_ESCL_NM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_DW_STATE_RX],
		PduR_DstPdu[PDUR_CAN1_DW_STATE_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_IC_MSG_RX],
		PduR_DstPdu[PDUR_CAN1_IC_MSG_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1_RX],
		PduR_DstPdu[PDUR_CAN1_EEC1_ELECTRONIC_ENGINE_CONTROLLER_1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_CCVS_RX],
		PduR_DstPdu[PDUR_CAN1_CCVS_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_VCU_4_RX],
		PduR_DstPdu[PDUR_CAN1_VCU_4_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_TCO1_RX],
		PduR_DstPdu[PDUR_CAN1_TCO1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_TIRE_CONDITION_RX],
		PduR_DstPdu[PDUR_CAN1_TIRE_CONDITION_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_DM1_TPMS_RX],
		PduR_DstPdu[PDUR_CAN1_DM1_TPMS_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1_RX],
		PduR_DstPdu[PDUR_CAN1_EBC1_ELECTRONIC_BRAKE_CONTROLLER_1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5_RX],
		PduR_DstPdu[PDUR_CAN1_EBC5_ELECTRONIC_BRAKE_CONTROLLER_5_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1_RX],
		PduR_DstPdu[PDUR_CAN1_DLCC1_DIRECT_LAMP_CONTROL_COMMAND_1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1_RX],
		PduR_DstPdu[PDUR_CAN1_CCVS1_CRUISE_CONTROL_VEHICLE_SPEED_1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1_RX],
		PduR_DstPdu[PDUR_CAN1_VDC1_VEHICLE_DYNAMIC_STABILITY_CONTROL_1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ERC1_RX],
		PduR_DstPdu[PDUR_CAN1_ERC1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ERC3_RX],
		PduR_DstPdu[PDUR_CAN1_ERC3_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ETC5_RX],
		PduR_DstPdu[PDUR_CAN1_ETC5_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_EEC3_RX],
		PduR_DstPdu[PDUR_CAN1_EEC3_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ECC2_RX],
		PduR_DstPdu[PDUR_CAN1_ECC2_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ID1_RX],
		PduR_DstPdu[PDUR_CAN1_ID1_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ID2_RX],
		PduR_DstPdu[PDUR_CAN1_ID2_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_ID3_RX],
		PduR_DstPdu[PDUR_CAN1_ID3_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_TP_CM_RX],
		PduR_DstPdu[PDUR_CAN1_TP_CM_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CAN1_TP_DT_RX],
		PduR_DstPdu[PDUR_CAN1_TP_DT_RX],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANTEST_TX_TEST],
		PduR_DstPdu[PDUR_CANTEST_TX_TEST],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
	{
		&PduR_SrcPdu[PDUR_CANTEST_RX_TEST],
		PduR_DstPdu[PDUR_CANTEST_RX_TEST],
		NULL,                             /* DestTxBufferRef：不用内部缓冲 */
		NULL,                             /* GwBuffer */
		0u,                               /* GwBufferSize */
		1u,                               /* numOfDestPdus */
	},
};

/* ============================ [ 总表 ] ============================ */

const PduR_ConfigType PduR_Config = {
	PduR_RoutingPaths,
	(uint16_t)PDUR_NUM_ROUTING_PATHS,
};
