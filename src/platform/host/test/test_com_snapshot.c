/**
 * @file    test_com_snapshot.c
 * @brief   Host 用例：Com 接收信号在中断整帧覆盖下取一致快照，不拼两帧
 *
 * @details @section COMSNAPTEST_WHY 为什么能确定性复现撕裂窗口
 *          `Com_RxIndication` 在中断上下文整帧覆盖 IPdu 缓冲；读侧把"更新位 + 信号字节"
 *          放进同一个短临界区后，解锁时到达的新帧不能再改写已经取走的快照。
 *          Host 用可注入的 `Std_Enter/ExitCritical` 在临界区入口或出口投递另一帧：
 *          - 出口投递：快照已取走，读到的必须是旧帧；
 *          - 入口投递：快照尚未取，读到的必须是新帧；
 *          - 若去掉临界区（hook 不再触发）、去掉快照（直接读原缓冲），
 *            或把更新位读/清挪到锁外，用例必红。
 *          覆盖：小端/大端跨字节、更新位一次性、OPAQUE 10 字节（原始拷贝不设上限）、
 *          raw 信号长度超过 IPdu 时拒绝（含 PduId 越界）、信号组接收在锁内拷贝。
 *
 * @author  binbina
 * @version V1.0.0
 */

#include <stdio.h>
#include <string.h>

#include "Com.h"
#include "Com_Cfg.h"
#include "Com_Priv.h"
#include "Std_Critical.h"

/* ============================ [ PduR stub ] ============================ */

Std_ReturnType PduR_ComTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	(void)txPduId;
	(void)pduInfoPtr;
	return E_OK;
}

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

/* ============================ [ 临界区 stub 与交错注入 ] ============================ */

typedef enum
{
	HOOK_NONE = 0,
	HOOK_ON_ENTER,
	HOOK_ON_EXIT
} TestHookMode;

static TestHookMode   s_hookMode;
static boolean        s_hookFired;
static PduIdType      s_pendingPdu;
static const uint8_t *s_pendingFrame;
static uint16_t       s_pendingLen;
static int            s_enterCount;
static int            s_exitCount;

static void TestFireHook(void)
{
	PduInfoType pdu;

	if ((HOOK_NONE == s_hookMode) || (TRUE == s_hookFired))
	{
		return;
	}
	s_hookFired = TRUE;
	pdu.SduDataPtr = (uint8_t *)s_pendingFrame;
	pdu.SduLength = s_pendingLen;
	pdu.MetaDataPtr = NULL;
	Com_RxIndication(s_pendingPdu, &pdu);   /* 模拟中断在临界区边界整帧覆盖 */
}

imask_t Std_EnterCritical(void)
{
	s_enterCount++;
	if (HOOK_ON_ENTER == s_hookMode)
	{
		TestFireHook();
	}
	return (imask_t)0;
}

void Std_ExitCritical(imask_t mask)
{
	(void)mask;
	s_exitCount++;
	if (HOOK_ON_EXIT == s_hookMode)
	{
		TestFireHook();
	}
}

/* ============================ [ 合成配置 ] ============================ */

#define TST_IPDU_RX    ((PduIdType)0u)
#define TST_IPDU_UPD   ((PduIdType)1u)
#define TST_IPDU_OPQ   ((PduIdType)2u)
#define TST_IPDU_RAW   ((PduIdType)3u)
#define TST_SIG_LE16   ((Com_SignalIdType)0u)
#define TST_SIG_BE16   ((Com_SignalIdType)1u)
#define TST_SIG_UPD    ((Com_SignalIdType)2u)
#define TST_SIG_OPQ8   ((Com_SignalIdType)3u)
#define TST_SIG_OPQ80  ((Com_SignalIdType)4u)
#define TST_SIG_ABS    ((Com_SignalIdType)5u)
#define TST_SIG_RAWOV  ((Com_SignalIdType)6u)
#define TST_SIG_BADPDU ((Com_SignalIdType)7u)

static uint8_t s_rxBuf[8];
static uint8_t s_updBuf[2];
static uint8_t s_opqBuf[10];
/* IPdu 声明 2 B，缓冲留 3 B：修复前读路径会整段拷 3 B，用例因此只断言返回值，
 * 不靠越界读制造崩溃。 */
static uint8_t s_rawBuf[3];
static uint8_t s_groupShadow[10];
static const uint8_t s_initZero[10] = { 0u };

static Com_GlobalContextType   s_globalCtx;
static Com_IPduRxContextType   s_rx0Ctx;
static Com_IPduRxContextType   s_rx1Ctx;

static const Com_IPduRxConfigType s_rx0Cfg =
{
	.context      = &s_rx0Ctx,
	.FirstTimeout = 3u,
	.Timeout      = 5u,
};

static const Com_IPduRxConfigType s_rx1Cfg =
{
	.context      = &s_rx1Ctx,
	.FirstTimeout = 0u,
	.Timeout      = 5u,
};

/* LE16 从 bit4 起跨字节；BE16 从 bit7（字节 0 的 MSB）起；UPD 用 bit7 做更新位；
 * ABS 用绝对位号 12（ptr 指向 PDU 起点），钉住 ptr+(BitPosition>>3) 兼容路径。 */
static const Com_SignalConfigType s_signals[8] =
{
	[TST_SIG_LE16] = {
		.ptr = s_rxBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_LE16, .PduId = TST_IPDU_RX,
		.BitPosition = 4u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_BE16] = {
		.ptr = s_rxBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_BE16, .PduId = TST_IPDU_RX,
		.BitPosition = 7u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_ABS] = {
		.ptr = s_rxBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_ABS, .PduId = TST_IPDU_RX,
		.BitPosition = 12u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_UPD] = {
		.ptr = s_updBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_UPD, .PduId = TST_IPDU_UPD,
		.BitPosition = 0u, .BitSize = 7u, .UpdateBit = 7u,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	/* OPAQUE 走锁内原始拷贝：8 位钉分支，80 位（10 B）钉"不设 9 B 上限"。 */
	[TST_SIG_OPQ8] = {
		.ptr = &s_updBuf[1], .initPtr = &s_groupShadow[0],
		.HandleId = TST_SIG_OPQ8, .PduId = TST_IPDU_UPD,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8N, .Endianness = COM_OPAQUE, .isGroupSignal = FALSE,
	},
	[TST_SIG_OPQ80] = {
		.ptr = s_opqBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_OPQ80, .PduId = TST_IPDU_OPQ,
		.BitPosition = 0u, .BitSize = 80u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8N, .Endianness = COM_OPAQUE, .isGroupSignal = FALSE,
	},
	/* raw 长度防御：IPdu 只有 2 B，信号要拷 3 B；BADPDU 的 PduId 越界，
	 * 钉"先判下标再解引用 IPduConfigs"的短路分支。 */
	[TST_SIG_RAWOV] = {
		.ptr = s_rawBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_RAWOV, .PduId = TST_IPDU_RAW,
		.BitPosition = 0u, .BitSize = 24u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8N, .Endianness = COM_OPAQUE, .isGroupSignal = FALSE,
	},
	[TST_SIG_BADPDU] = {
		.ptr = s_rawBuf, .initPtr = &s_initZero[0],
		.HandleId = TST_SIG_BADPDU, .PduId = (PduIdType)(TST_IPDU_RAW + 9u),
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8N, .Endianness = COM_OPAQUE, .isGroupSignal = FALSE,
	},
};

static const Com_SignalConfigType *s_rx0Signals[3] =
{
	&s_signals[TST_SIG_LE16], &s_signals[TST_SIG_BE16], &s_signals[TST_SIG_ABS],
};
static const Com_SignalConfigType *s_updSignals[2] = { &s_signals[TST_SIG_UPD], &s_signals[TST_SIG_OPQ8] };
static const Com_SignalConfigType *s_opqSignals[1] = { &s_signals[TST_SIG_OPQ80] };
static const Com_SignalConfigType *s_rawSignals[1] = { &s_signals[TST_SIG_RAWOV] };

static const Com_IPduConfigType s_ipdus[4] =
{
	[TST_IPDU_RX] = {
		.ptr = s_rxBuf, .dynLen = NULL, .signals = s_rx0Signals,
		.rxConfig = &s_rx0Cfg, .txConfig = NULL,
		.GroupRefMask = 1u, .length = 4u, .numOfSignals = 3u,
	},
	[TST_IPDU_UPD] = {
		.ptr = s_updBuf, .dynLen = NULL, .signals = s_updSignals,
		.rxConfig = &s_rx1Cfg, .txConfig = NULL,
		.GroupRefMask = 1u, .length = 2u, .numOfSignals = 2u,
	},
	[TST_IPDU_OPQ] = {
		.ptr = s_opqBuf, .dynLen = NULL, .signals = s_opqSignals,
		.rxConfig = &s_rx1Cfg, .txConfig = NULL,
		.GroupRefMask = 1u, .length = 10u, .numOfSignals = 1u,
	},
	[TST_IPDU_RAW] = {
		.ptr = s_rawBuf, .dynLen = NULL, .signals = s_rawSignals,
		.rxConfig = &s_rx1Cfg, .txConfig = NULL,
		.GroupRefMask = 1u, .length = 2u, .numOfSignals = 1u,
	},
};

const Com_ConfigType Com_Config =
{
	.IPduConfigs = s_ipdus,
	.SignalConfigs = s_signals,
	.context = &s_globalCtx,
	.numOfIPdus = 4u,
	.numOfSignals = 8u,
	.numOfGroups = 1u,
};

/* ============================ [ 辅助 ] ============================ */

static const uint8_t s_frameA[4] = { 0x21u, 0x43u, 0x65u, 0x00u };   /* LE16@bit4=0x5432，BE16@bit7=0x2143 */
static const uint8_t s_frameB[4] = { 0x87u, 0xA9u, 0xCBu, 0x00u };   /* LE16@bit4=0xBA98，BE16@bit7=0x87A9 */
static const uint8_t s_updA[2] = { 0xC2u, 0xAAu };            /* bit7=1，数据 0x42；opaque=0xAA */
static const uint8_t s_updB[2] = { 0xC2u, 0xBBu };            /* bit7=1，数据 0x42；opaque=0xBB */
static const uint8_t s_updNoFlag[2] = { 0x11u, 0x00u };       /* bit7=0：无更新 */
static const uint8_t s_opqA[10] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u };
static const uint8_t s_opqB[10] = { 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u, 0x18u, 0x19u, 0x1Au };

static void Deliver(PduIdType pduId, const uint8_t *data, uint16_t length)
{
	PduInfoType pdu;

	pdu.SduDataPtr = (uint8_t *)data;
	pdu.SduLength = length;
	pdu.MetaDataPtr = NULL;
	Com_RxIndication(pduId, &pdu);
}

static void ResetAll(void)
{
	(void)memset(s_rxBuf, 0, sizeof(s_rxBuf));
	(void)memset(s_updBuf, 0, sizeof(s_updBuf));
	(void)memset(s_opqBuf, 0, sizeof(s_opqBuf));
	(void)memset(s_rawBuf, 0, sizeof(s_rawBuf));
	(void)memset(s_groupShadow, 0, sizeof(s_groupShadow));
	s_hookMode = HOOK_NONE;
	s_hookFired = FALSE;
	s_pendingPdu = 0u;
	s_pendingFrame = NULL;
	s_pendingLen = 0u;
	s_enterCount = 0;
	s_exitCount = 0;
	Com_Init(&Com_Config);
	Com_IpduGroupStart(0u, TRUE);
}

static void ArmHook(TestHookMode mode, PduIdType pduId, const uint8_t *frame, uint16_t length)
{
	s_hookMode = mode;
	s_hookFired = FALSE;
	s_pendingPdu = pduId;
	s_pendingFrame = frame;
	s_pendingLen = length;
}

/* ============================ [ 用例 ] ============================ */

static void Test_Baseline(void)
{
	uint16_t value = 0u;

	(void)printf("-- 基线：同帧读跨字节信号 --\n");

	ResetAll();
	Deliver(TST_IPDU_RX, s_frameA, 4u);

	CheckEq("LE16 解出 0x5432", 0x5432u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_LE16, &value)) ? value : 0xFFFFu);
	value = 0u;
	CheckEq("BE16 解出 0x2143", 0x2143u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_BE16, &value)) ? value : 0xFFFFu);
	value = 0u;
	CheckEq("绝对位号 12 的小端 16 位解出 0x0654", 0x0654u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_ABS, &value)) ? value : 0xFFFFu);
}

static void Test_ExitHookSeesOldFrame(void)
{
	uint16_t value = 0u;

	(void)printf("-- 临界区出口到达新帧：快照已取走 --\n");

	ResetAll();
	Deliver(TST_IPDU_RX, s_frameA, 4u);

	ArmHook(HOOK_ON_EXIT, TST_IPDU_RX, s_frameB, 4u);
	CheckEq("出口投递 B：本次仍读旧帧 0x5432", 0x5432u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_LE16, &value)) ? value : 0xFFFFu);
	CheckEq("出口 hook 确实触发（临界区存在）", 1u, (uint32_t)(TRUE == s_hookFired));
	CheckEq("一次读只进一次临界区", 1u, (uint32_t)s_enterCount);

	value = 0u;
	CheckEq("下一次读拿到新帧 0xBA98", 0xBA98u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_LE16, &value)) ? value : 0xFFFFu);
}

static void Test_EnterHookSeesNewFrame(void)
{
	uint16_t value = 0u;

	(void)printf("-- 临界区入口到达新帧：快照应是新帧 --\n");

	ResetAll();
	Deliver(TST_IPDU_RX, s_frameA, 4u);

	ArmHook(HOOK_ON_ENTER, TST_IPDU_RX, s_frameB, 4u);
	CheckEq("入口投递 B：本次读新帧 0xBA98", 0xBA98u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_LE16, &value)) ? value : 0xFFFFu);
	CheckEq("入口 hook 确实触发", 1u, (uint32_t)(TRUE == s_hookFired));
}

static void Test_BigEndianSnapshot(void)
{
	uint16_t value = 0u;

	(void)printf("-- 大端跨字节：出口投递不污染本次快照 --\n");

	ResetAll();
	Deliver(TST_IPDU_RX, s_frameA, 4u);

	ArmHook(HOOK_ON_EXIT, TST_IPDU_RX, s_frameB, 4u);
	CheckEq("BE16 出口投递：仍读 0x2143", 0x2143u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_BE16, &value)) ? value : 0xFFFFu);

	value = 0u;
	CheckEq("BE16 下一次读 0x87A9", 0x87A9u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_BE16, &value)) ? value : 0xFFFFu);
}

static void Test_UpdateBitOneShot(void)
{
	uint8_t value = 0u;
	uint8_t noUpdate[2] = { 0x42u, 0x00u };   /* bit7=0：更新位未置 */
	uint8_t withUpdate[2] = { 0xC2u, 0x00u }; /* bit7=1，数据 0x42 */

	(void)printf("-- 更新位与快照同临界区：一次性语义 --\n");

	ResetAll();
	Deliver(TST_IPDU_UPD, noUpdate, 2u);
	CheckEq("更新位未置：读返回 E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal(TST_SIG_UPD, &value));
	CheckEq("更新位未置也要退出临界区（不能锁内 return）", 1u, (uint32_t)s_exitCount);

	Deliver(TST_IPDU_UPD, withUpdate, 2u);
	value = 0u;
	CheckEq("更新位已置：读到 0x42", 0x42u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_UPD, &value)) ? value : 0xFFu);
	CheckEq("更新位读后被清：再读返回 E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal(TST_SIG_UPD, &value));
}

/** @brief 更新位的读/清必须在临界区内（M4：读在锁外、M7：清在锁外） */
static void Test_UpdateBitInsideLock(void)
{
	uint8_t value = 0u;

	(void)printf("-- 更新位读/清必须在锁内 --\n");

	/* 入口投递"无更新位"的新帧：更新位与字节必须取自同一帧 */
	ResetAll();
	Deliver(TST_IPDU_UPD, s_updA, 2u);
	ArmHook(HOOK_ON_ENTER, TST_IPDU_UPD, s_updNoFlag, 2u);
	CheckEq("入口投递无更新位帧：更新位与字节同帧，应 E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal(TST_SIG_UPD, &value));

	/* 出口投递同样带更新位的新帧：新帧的一次性语义不能被旧读清掉 */
	ResetAll();
	Deliver(TST_IPDU_UPD, s_updA, 2u);
	ArmHook(HOOK_ON_EXIT, TST_IPDU_UPD, s_updB, 2u);
	value = 0u;
	CheckEq("出口投递带更新位帧：本次读旧帧 0x42", 0x42u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_UPD, &value)) ? value : 0xFFu);
	value = 0u;
	CheckEq("新帧的更新位未被旧读清掉：下一次仍可读", 0x42u,
	        (E_OK == Com_ReceiveSignal(TST_SIG_UPD, &value)) ? value : 0xFFu);
}

/** @brief OPAQUE 走原始字节快照（M6：不能掉进数值解包分支） */
static void Test_OpaqueSnapshot(void)
{
	uint8_t value = 0u;

	(void)printf("-- OPAQUE 字节快照 --\n");

	ResetAll();
	Deliver(TST_IPDU_UPD, s_updA, 2u);
	ArmHook(HOOK_ON_EXIT, TST_IPDU_UPD, s_updB, 2u);
	CheckEq("OPAQUE 8 位出口投递：读旧帧 0xAA", 0xAAu,
	        (E_OK == Com_ReceiveSignal(TST_SIG_OPQ8, &value)) ? value : 0x00u);
	value = 0u;
	CheckEq("OPAQUE 8 位下一次读 0xBB", 0xBBu,
	        (E_OK == Com_ReceiveSignal(TST_SIG_OPQ8, &value)) ? value : 0x00u);
}

/** @brief 10 字节 OPAQUE：原始拷贝不设 9 B 上限，且拷贝在锁内完成 */
static void Test_OpaqueLongCopy(void)
{
	uint8_t value[10];
	Std_ReturnType ret;

	(void)printf("-- OPAQUE 10 字节：锁内原始拷贝 --\n");

	ResetAll();
	Deliver(TST_IPDU_OPQ, s_opqA, 10u);
	ArmHook(HOOK_ON_EXIT, TST_IPDU_OPQ, s_opqB, 10u);
	(void)memset(value, 0, sizeof(value));
	ret = Com_ReceiveSignal(TST_SIG_OPQ80, value);
	CheckEq("10 字节出口投递：返回 E_OK", (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("10 字节全部来自旧帧", 0u, (uint32_t)memcmp(value, s_opqA, 10u));

	(void)memset(value, 0, sizeof(value));
	ret = Com_ReceiveSignal(TST_SIG_OPQ80, value);
	{
		uint32_t same = 1u;

		if (E_OK == ret)
		{
			same = (0 == memcmp(value, s_opqB, 10u)) ? 0u : 1u;
		}
		CheckEq("下一次读返回新帧", 0u, same);
	}
}

/** @brief raw 信号长度超过所属 IPdu：必须 E_NOT_OK，且校验在进入临界区之前 */
static void Test_RawLengthDefense(void)
{
	static const uint8_t shortFrame[2] = { 0x01u, 0x02u };
	uint8_t out[3];
	uint8_t byte = 0u;

	(void)printf("-- raw 长度防御：BitSize 超出 IPdu 长度 --\n");

	ResetAll();
	(void)memset(out, 0xEE, sizeof(out));
	/* IPdu 声明 2 B 且 dynLen 为 NULL：comGetMinimumLength 返回 length，2 B 帧会被接收；
	 * 于是 3 B 的 raw 信号只能在 Com_ReceiveSignal 处被拦住。 */
	Deliver(TST_IPDU_RAW, shortFrame, 2u);
	CheckEq("2 B 短帧按 length 接收（最小长度不拦）", 0x0102u,
	        ((uint32_t)s_rawBuf[0] << 8) | (uint32_t)s_rawBuf[1]);
	CheckEq("raw 3 B > IPdu 2 B：返回 E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal(TST_SIG_RAWOV, out));
	CheckEq("拒绝路径不进入临界区（校验在锁前）", 0u, (uint32_t)s_enterCount);
	CheckEq("拒绝路径不写调用方缓冲", 0xEEEEEEu,
	        ((uint32_t)out[0] << 16) | ((uint32_t)out[1] << 8) | (uint32_t)out[2]);

	CheckEq("PduId 越界：返回 E_NOT_OK（先判下标再解引用）", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal(TST_SIG_BADPDU, &byte));
	CheckEq("PduId 越界同样不进临界区", 0u, (uint32_t)s_enterCount);
}

/** @brief 信号组接收：shadow 拷贝在临界区内（项目未配置组，API 保持可复用） */
static void Test_SignalGroupReceive(void)
{
	(void)printf("-- 信号组接收：shadow 拷贝在锁内 --\n");

	/* 组 API 的类型门控是 DET_VALIDATE；本套件不定义 USE_DET，故只走合法组信号，
	 * 用 enter/exit 计数钉住"拷贝必须在临界区内"。 */
	ResetAll();
	Deliver(TST_IPDU_UPD, s_updA, 2u);
	(void)memset(s_groupShadow, 0, sizeof(s_groupShadow));
	CheckEq("组信号拷贝返回 E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_ReceiveSignalGroup(TST_SIG_OPQ8));
	CheckEq("shadow 拿到 IPdu 字节 0xAA", 0xAAu, (uint32_t)s_groupShadow[0]);
	CheckEq("shadow ← IPdu 拷贝进了一次临界区", 1u, (uint32_t)s_enterCount);
	CheckEq("临界区成对退出", 1u, (uint32_t)s_exitCount);
}

int main(void)
{
	(void)printf("== Com 接收快照一致性（Host）==\n");

	Test_Baseline();
	Test_ExitHookSeesOldFrame();
	Test_EnterHookSeesNewFrame();
	Test_BigEndianSnapshot();
	Test_UpdateBitOneShot();
	Test_UpdateBitInsideLock();
	Test_OpaqueSnapshot();
	Test_OpaqueLongCopy();
	Test_RawLengthDefense();
	Test_SignalGroupReceive();

	(void)printf("-- com_snapshot: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
