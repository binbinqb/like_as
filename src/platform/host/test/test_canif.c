/**
 * @file    test_canif.c
 * @brief   Host 用例：CanIf 按 PDU 模式门控 RX indication / TX confirmation
 *
 * @details @section CANIFTEST_WHY 为什么用真实 CanIf.c + 假配置
 *          模式矩阵（SWS_CANIF_00073 / 00489 / 00137 / 00864）决定的是"回调发不发"，
 *          不是寄存器值；用 stub Can 驱动记录调用次数即可判定，不需要真实总线。
 *          同一份源码由 host_build 编两次：池大小 0（同步路径）与池大小 2（排队路径）。
 *
 * @author  binbina
 * @version V1.0.0
 */

#include <stdio.h>
#include <string.h>

#include "CanIf.h"
#include "CanIf_Cfg.h"
#include "CanIf_Can.h"
#include "CanIf_Priv.h"
#include "Std_Critical.h"
#include "Det.h"

#if (CANIF_RX_PACKET_POOL_SIZE > 0) || (CANIF_TX_PACKET_POOL_SIZE > 0)
/** @brief host 侧临界区 stub（池化路径会用到） */
imask_t Std_EnterCritical(void)
{
	return (imask_t)0;
}

void Std_ExitCritical(imask_t mask)
{
	(void)mask;
}
#endif

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

static void CheckEq(const char *name, uint32_t expect, uint32_t actual)
{
	if (expect == actual)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（expect=0x%08X actual=0x%08X）\n",
		             name, (unsigned)expect, (unsigned)actual);
	}
}

/* ============================ [ Det stub ] ============================ */

static int      s_detCount;
static uint8_t  s_detApi;
static uint8_t  s_detError;

Std_ReturnType Det_ReportError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                               uint8_t ErrorId)
{
	(void)ModuleId;
	(void)InstanceId;
	s_detCount++;
	s_detApi = ApiId;
	s_detError = ErrorId;
	return E_OK;
}

/* ============================ [ 上层回调与 Can 驱动 stub ] ============================ */

static int       s_rxCount;
static int       s_txConfirmCount;
static int       s_canWriteCount;
static boolean   s_canWriteBusy;

static void FakeRxInd(PduIdType rxPduId, const PduInfoType *pdu)
{
	(void)pdu;
	(void)rxPduId;
	s_rxCount++;
}

static void FakeTxConfirm(PduIdType txPduId, Std_ReturnType result)
{
	(void)txPduId;
	(void)result;
	s_txConfirmCount++;
}

/* ============================ [ fake 配置 ] ============================ */

static const CanIf_RxPduType s_rxPdus[] = {
	{ FakeRxInd, 0u, 0x123u, 0x7FFu, 0u },
};

static const CanIf_TxPduType s_txPdus[] = {
	{
		.txConfirm = FakeTxConfirm,
		.txPduId = 0u,
		.canid = 0x123u,
		.p_canid = NULL,
		.hoh = 0u,
		.ControllerId = 0u,
#if CANIF_TX_PACKET_POOL_SIZE > 0
		.bUseTxPool = FALSE,
#endif
	},
};

static CanIf_CtrlContextType s_ctrlContexts[1];

static const CanIf_CtrlConfigType s_ctrlConfigs[1] = {
	{ s_rxPdus, 1u },
};

const CanIf_ConfigType CanIf_Config = {
	s_txPdus,
	s_ctrlContexts,
	s_ctrlConfigs,
	1u,
	1u,
};

/* ============================ [ Can / Det 驱动 stub ] ============================ */

Std_ReturnType Can_Write(Can_HwHandleType hth, const Can_PduType *pdu)
{
	(void)hth;
	(void)pdu;
	s_canWriteCount++;
	return (TRUE == s_canWriteBusy) ? CAN_BUSY : E_OK;
}

Std_ReturnType Can_SetControllerMode(uint8_t controller, Can_ControllerStateType transition)
{
	(void)controller;
	(void)transition;
	return E_OK;
}

Std_ReturnType Can_GetControllerMode(uint8_t controller, Can_ControllerStateType *modePtr)
{
	(void)controller;
	*modePtr = CAN_CS_STARTED;
	return E_OK;
}

Std_ReturnType Can_GetControllerErrorState(uint8_t controller, Can_ErrorStateType *errorStatePtr)
{
	(void)controller;
	*errorStatePtr = CAN_ERRORSTATE_ACTIVE;
	return E_OK;
}

Std_ReturnType Can_GetControllerTxErrorCounter(uint8_t controller, uint16_t *txCounterPtr)
{
	(void)controller;
	*txCounterPtr = 0u;
	return E_OK;
}

/* ============================ [ 辅助 ] ============================ */

static void SendRxFrame(void)
{
	Can_HwType mailbox;
	PduInfoType pdu;
	uint8_t data[8] = { 0u };

	(void)memset(&mailbox, 0, sizeof(mailbox));
	mailbox.ControllerId = 0u;
	mailbox.CanId = 0x123u;
	mailbox.Hoh = 0u;
	pdu.SduDataPtr = data;
	pdu.SduLength = 8u;
	pdu.MetaDataPtr = NULL;

	CanIf_RxIndication(&mailbox, &pdu);
}

/** @brief 收一帧并推进到"上层已收到"（池化时由 MainFunction_Fast 分发） */
static void SendRxFrameNow(void)
{
	SendRxFrame();
#if CANIF_RX_PACKET_POOL_SIZE > 0
	CanIf_MainFunction_Fast();
#endif
}

static Std_ReturnType SendTxFrame(void)
{
	PduInfoType pdu;
	uint8_t data[8] = { 0u };

	pdu.SduDataPtr = data;
	pdu.SduLength = 8u;
	pdu.MetaDataPtr = NULL;

	return CanIf_Transmit(0u, &pdu);
}

/** @brief 回到初始状态 */
static void ResetAll(void)
{
	s_rxCount = 0;
	s_txConfirmCount = 0;
	s_canWriteCount = 0;
	s_canWriteBusy = FALSE;
	s_detCount = 0;
	s_detApi = 0u;
	s_detError = 0u;
	CanIf_Init(NULL);
}

/* ============================ [ 模式矩阵用例 ] ============================ */

static void Test_ModeMatrix(void)
{
	CanIf_PduModeType mode = CANIF_ONLINE;

	(void)printf("-- 模式矩阵（SWS_CANIF_00073 / 00489 / 00137）--\n");

	ResetAll();
	CheckEq("Init 后 PDU 模式 = OFFLINE（SWS_CANIF_00864）",
	        (uint32_t)CANIF_OFFLINE, (uint32_t)CanIf_GetPduMode(0u, &mode) == E_OK ?
	        (uint32_t)mode : 0xFFu);

	/* OFFLINE：收发回调全部禁止 */
	SendRxFrameNow();
	CheckEq("OFFLINE：接收指示不上报", 0, s_rxCount);
	CheckEq("OFFLINE：CanIf_Transmit 返回 E_NOT_OK（SWS_CANIF_00073）",
	        (uint32_t)E_NOT_OK, (uint32_t)SendTxFrame());
	CheckEq("OFFLINE：发送请求没有到 Can_Write", 0, s_canWriteCount);
	CanIf_TxConfirmation(0u);
	CheckEq("OFFLINE：发送确认不上报（SWS_CANIF_00073）", 0, s_txConfirmCount);

	/* TX_OFFLINE：只关发送，接收必须保留 */
	CheckEq("SetPduMode(TX_OFFLINE) → E_OK", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE));
	SendRxFrameNow();
	CheckEq("TX_OFFLINE：接收指示仍上报（SWS_CANIF_00489）", 1, s_rxCount);
	CheckEq("TX_OFFLINE：发送请求仍拒绝", (uint32_t)E_NOT_OK, (uint32_t)SendTxFrame());
	CheckEq("TX_OFFLINE：发送请求没有到 Can_Write", 0, s_canWriteCount);
	CanIf_TxConfirmation(0u);
	CheckEq("TX_OFFLINE：发送确认不上报（SWS_CANIF_00489）", 0, s_txConfirmCount);

	/* TX_OFFLINE_ACTIVE：接收保留；本工程未启用模拟确认，发送按 TX_OFFLINE 处理 */
	CheckEq("SetPduMode(TX_OFFLINE_ACTIVE) → E_OK", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE_ACTIVE));
	SendRxFrameNow();
	CheckEq("TX_OFFLINE_ACTIVE：接收指示仍上报（SWS_CANIF_00137）", 2, s_rxCount);
	CheckEq("TX_OFFLINE_ACTIVE：发送请求拒绝（未启用模拟发送）", (uint32_t)E_NOT_OK,
	        (uint32_t)SendTxFrame());
	CanIf_TxConfirmation(0u);
	CheckEq("TX_OFFLINE_ACTIVE：真实总线晚到确认不得上报", 0, s_txConfirmCount);

	/* ONLINE：全部放行 */
	CheckEq("SetPduMode(ONLINE) → E_OK", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_ONLINE));
	SendRxFrameNow();
	CheckEq("ONLINE：接收指示上报（SWS_CANIF_00075）", 3, s_rxCount);
	CheckEq("ONLINE：CanIf_Transmit → E_OK", (uint32_t)E_OK,
	        (uint32_t)SendTxFrame());
	CheckEq("ONLINE：发送请求到达 Can_Write", 1, s_canWriteCount);
	CanIf_TxConfirmation(0u);
	CheckEq("ONLINE：发送确认上报（SWS_CANIF_00075）", 1, s_txConfirmCount);
}

/** @brief 在途发送的晚到确认：模式切离 ONLINE 后必须丢弃 */
static void Test_LateTxConfirmation(void)
{
	(void)printf("-- 在途 TX 晚到确认 --\n");

	ResetAll();
	CheckEq("恢复 ONLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_ONLINE));
	CheckEq("ONLINE 下发送受理 → E_OK", (uint32_t)E_OK, (uint32_t)SendTxFrame());
	CheckEq("发送到 Can_Write 1 次", 1, s_canWriteCount);

	/* 帧已在硬件里，模式因 bus-off 切到 TX_OFFLINE，确认之后才到 */
	CheckEq("切到 TX_OFFLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE));
	CanIf_TxConfirmation(0u);
	CheckEq("TX_OFFLINE 后的晚到确认被丢弃", 0, s_txConfirmCount);

	/* 回到 ONLINE：新发送的确认正常上报，且没有缓存的旧确认被补报 */
	CheckEq("切回 ONLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_ONLINE));
	CanIf_TxConfirmation(0u);
	CheckEq("回到 ONLINE 后确认上报", 1, s_txConfirmCount);
}

#define CANIF_TX_PDU_TEST    (0u)
#define CANIF_CTRL_TEST      (0u)

/** @brief 模式切换的排队项处理 */
static void Test_QueuedItems(void)
{
	(void)printf("-- 模式切换的排队项（池大小 %u）--\n",
	             (unsigned)CANIF_RX_PACKET_POOL_SIZE);

	ResetAll();
	CheckEq("恢复 ONLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_ONLINE));

#if CANIF_RX_PACKET_POOL_SIZE > 0
	/* 在线时收帧入 RX 池（同步回调还没发生） */
	SendRxFrame();
	CheckEq("ONLINE 收帧先入 RX 池，尚未上报", 0, s_rxCount);
	CheckEq("切到 OFFLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_OFFLINE));
	CanIf_MainFunction_Fast();
	CheckEq("OFFLINE 后池中帧被丢弃，不上报", 0, s_rxCount);

	CheckEq("切回 ONLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_ONLINE));
	SendRxFrame();
	CanIf_MainFunction_Fast();
	CheckEq("ONLINE 池中帧正常上报", 1, s_rxCount);
#else
	SendRxFrame();
	CheckEq("同步分发：ONLINE 立即上报", 1, s_rxCount);
#endif

#if CANIF_TX_PACKET_POOL_SIZE > 0
	/* CanDrv 忙时入 TX 池；切离线必须清空，恢复后也不能补发旧帧 */
	s_canWriteCount = 0;
	s_canWriteBusy = TRUE;
	CheckEq("CanDrv 忙：发送入 TX 池返回 E_OK", (uint32_t)E_OK,
	        (uint32_t)SendTxFrame());
	CheckEq("入池时已尝试调用 Can_Write", 1, s_canWriteCount);

	s_canWriteBusy = FALSE;
	CheckEq("切到 OFFLINE", (uint32_t)E_OK,
	        (uint32_t)CanIf_SetPduMode(0u, CANIF_OFFLINE));
	CanIf_MainFunction_Fast();
	CheckEq("OFFLINE 清空 TX 池：不补发旧帧", 1, s_canWriteCount);
#else
	(void)s_canWriteBusy;
#endif
}

/** @brief 参数校验（DET 打开时） */
static void Test_ParamChecks(void)
{
	CanIf_PduModeType mode = CANIF_OFFLINE;

	(void)printf("-- 参数校验 / DET --\n");

	ResetAll();
	s_detCount = 0;
	CheckEq("SetPduMode 非法模式值 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanIf_SetPduMode(CANIF_CTRL_TEST, (CanIf_PduModeType)4u));
#if defined(USE_DET)
	CheckEq("非法模式上报 CANIF_E_PARAM_PDU_MODE（api=0x09）",
	        (uint32_t)CANIF_E_PARAM_PDU_MODE, (uint32_t)((s_detCount == 1 &&
	        s_detApi == 0x09u) ? s_detError : 0xFFu));
#endif
	CheckEq("SetPduMode 非法模式不改变当前模式", (uint32_t)E_OK,
	        (uint32_t)CanIf_GetPduMode(CANIF_CTRL_TEST, &mode));
	CheckEq("当前模式仍是 OFFLINE", (uint32_t)CANIF_OFFLINE, (uint32_t)mode);

	s_detCount = 0;
	CheckEq("SetPduMode 非法控制器 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanIf_SetPduMode(1u, CANIF_ONLINE));
#if defined(USE_DET)
	CheckEq("非法控制器上报 CANIF_E_PARAM_CONTROLLERID",
	        (uint32_t)CANIF_E_PARAM_CONTROLLERID,
	        (uint32_t)((s_detCount == 1 && s_detApi == 0x09u) ? s_detError : 0xFFu));
#endif

	/* 非法控制器的接收指示不得调用上层、也不得越界 */
	s_detCount = 0;
	s_rxCount = 0;
	{
		Can_HwType mailbox;
		PduInfoType pdu;
		uint8_t data[8] = { 0u };

		(void)memset(&mailbox, 0, sizeof(mailbox));
		mailbox.ControllerId = 1u;
		mailbox.CanId = 0x123u;
		pdu.SduDataPtr = data;
		pdu.SduLength = 8u;
		pdu.MetaDataPtr = NULL;
		CanIf_RxIndication(&mailbox, &pdu);
	}
	CheckEq("非法控制器接收指示不上报", 0, s_rxCount);

	(void)CANIF_TX_PDU_TEST;
}

int main(void)
{
	(void)printf("== CanIf PDU-mode gating host check (pool rx=%u tx=%u) ==\n",
	             (unsigned)CANIF_RX_PACKET_POOL_SIZE,
	             (unsigned)CANIF_TX_PACKET_POOL_SIZE);

	Test_ModeMatrix();
	Test_LateTxConfirmation();
	Test_QueuedItems();
	Test_ParamChecks();

	(void)printf("-- canif: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
