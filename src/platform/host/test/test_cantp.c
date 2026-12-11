/**
 * @file    test_cantp.c
 * @brief   Host 用例：真编译 CanTp.c，用本地 PduR/CanIf/Det stub 打异常路径
 *
 * @details @section CANTPTEST_WHY 为什么 CanTp 能脱离 CanIf 单测
 *          `CanTp.c` 对下只调 `CanIf_Transmit()`、对上只调 `PduR_CanTp*()`，
 *          两者都是**函数接口**而不是具体驱动：Host 用 stub 接住即可。
 *          时序（N_As/N_Bs/N_Cr/STmin）由 10 ms / 1 ms 主函数驱动，
 *          测试可以精确控制拍数，不需要真实总线。
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | 未初始化行为、版本、非法通道 DET |
 *          | B | SF 发送：PCI/长度/填充、忙时 E_NOT_OK、发送确认完成 |
 *          | C | CanIf 返回忙：进入 RETRY；分"真实 Dcm 顺序取数"与"支持 retry 回退"两种上层，暴露重试契约缺口 |
 *          | D | SF 接收：长度合法/为 0/超长三种边界 |
 *          | E | FF/CF 接收：申请缓冲、发 FC、CS 收齐、SN 错误中止 |
 *          | F | N_Cr 超时、StartOfReception 溢出回 OVFLW、CopyRxData 失败 |
 *          | G | 多帧发送：等 FC、FC(CTS/WAIT/OVFLW)、BS 重发 FC、STmin 间隔 |
 *          | H | N_As/N_Bs 超时、发送确认失败、CopyTxData 失败、功能寻址限制 |
 *          | I | 参数错误 / 非法通道 DET；1 ms 主函数与 10 ms 主函数入口 |
 *          | J | 长度边界：SF 0/1/7、FF 8/255/256/4095/4096（FF_DL 截断现状） |
 *          | K | padding 0/0xCC/0xA5、接收侧不校验 padding、功能寻址 RX 不区分 |
 *          | L | FC 细节：BS 分块、STmin(0xF1..0xF9/0x7F/保留值)、非法 FS、FC 长度不足 |
 *          | M | 超时边界（N_As/N_Bs/N_Cr=0）、CF 忙重试、FC 发送重试、上层 BUSY/OVFL 现状 |
 *          | N | DET/非法通道/空指针补充、未知 PCI、空闲状态发送确认 |
 *
 *          @section CANTPTEST_R1 R0 冻结的已知偏差（R1 待改）
 *          - **FF_DL 4096 入口接受但帧内 DL 截断**：`CanTp_SendFf()` 只把
 *            `sduLength` 的低 12 位拼进 PCI（`(sduLength >> 8) & 0x0F`），
 *            `4096` 发出后对端看到 `FF_DL=0`（`CanTp.c:423`），发送入口没有
 *            按 `0xFFFF` 上限校验/拒绝。
 *          - **StartOfReception 返 BUSY 时回 OVFLW**：`CanTp_HandleFf()`
 *            对 `BUFREQ_E_BUSY` 与 `BUFREQ_E_NOT_OK` 一视同仁，均回
 *            FC(OVFLW) 并复位（`CanTp.c:242-248`）；ISO 15765-2 要求
 *            BUSY 时回 FC(WAIT) 保留接收上下文。
 *          - **CopyTxData 返 BUSY 直接中止**：`CanTp_FetchTxData()` 把
 *            `BUFREQ_E_BUSY` 当失败（`CanTp.c:351-356`），应等待重试。
 *          - **STmin 保留值按 0**：`CanTp_DecodeStMin()` 把 `>0x7F` 全部当 0
 *            （`CanTp.c:147-154`），ISO 要求保留值 `0xFA..0xFF` 按 `0x7F`。
 *          - **N_As/N_Bs/N_Cr 配 0 时超时被静默关闭**：`timer==0` 被主函数
 *            当作"未启动"（`CanTp.c:724-731`），配置 0 的通道永不超时。
 *          - **空闲收到 E_NOT_OK 发送确认仍回调 PduR**：`CanTp_TxConfirmation()`
 *            先判失败再看状态（`CanTp.c:616-620`），无在途帧时也会
 *            `PduR_CanTpTxConfirmation(E_NOT_OK)`。
 *
 *          @note R0 只冻结现状：上述偏差均以 `R1 待改：` 前缀断言，不改运行时。
 *
 *          @note 本用例发现的待定夺问题：CanIf 返回 CAN_BUSY 触发
 *          `CANTP_ST_TX_RETRY` 后，`CanTp.c` 再次调
 *          `PduR_CanTpCopyTxData(..., NULL, ...)`，但真实 `Dcm_CopyTxData()`
 *          忽略 retry 参数、无条件推进 TxIndex（`Dcm.c` 的 `(void)retry;` 与
 *          `TxIndex += SduLength`）。组合结果是重试帧取不到原数据而中止
 *          （Host C1 组断言），或取到下一段数据造成错位。本用例**不改运行时**，
 *          并把"状态机本身正确"与"上层重取契约缺口"分开断言。
 *
 *          @note 本用例不覆盖：功能寻址/扩展寻址/取消传输（CanTp.c 未实现，
 *          接口也不声明）；真实 CanIf 队列、驱动中断上下文、总线位时序。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-10 | binbina | 首版：P6c CanTp 异常路径 Host 用例 |
 * | V1.1.0 | 2026-12-11 | binbina | P7 R0 回归安全网：补长度/padding/功能寻址/FC/超时背压/DET 六组边界，已知偏差标 R1 待改 |
 */

#include <stdio.h>
#include <string.h>

#include "CanTp.h"
#include "CanTp_Priv.h"
#include "CanTp_Cfg.h"    /* 真实配置头：通道号/时序宏，与目标板一致 */
#include "CanIf.h"
#include "PduR_CanTp.h"
#include "Det.h"

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

static void Check(const char *name, int cond)
{
	if (0 != cond)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s\n", name);
	}
}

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
static uint16_t s_detModule;
static uint8_t  s_detApi;
static uint8_t  s_detError;

Std_ReturnType Det_ReportError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                               uint8_t ErrorId)
{
	(void)InstanceId;
	s_detCount++;
	s_detModule = ModuleId;
	s_detApi = ApiId;
	s_detError = ErrorId;
	return E_OK;
}

/** @brief 断言一次 DET 上报（模块固定 CANTP） */
static void CheckDet(const char *name, uint8_t api, uint8_t error)
{
	int ok = (1 == s_detCount) && ((uint16_t)MODULE_ID_CANTP == s_detModule) &&
	         (api == s_detApi) && (error == s_detError);

	if (!ok)
	{
		(void)printf("  (det 实际: count=%d module=%u api=0x%02X err=0x%02X)\n",
		             s_detCount, (unsigned)s_detModule, (unsigned)s_detApi,
		             (unsigned)s_detError);
	}
	Check(name, ok);
}

/* ============================ [ 合成通道配置 + 上下文 ] ============================ */

#define TST_LL_DL      (8u)
#define TST_CH         (0u)
#define TST_CH_INVALID (1u)

static uint8_t s_chData[64];
static CanTp_ChannelContextType s_chCtx[1];

/* 非 const：个别用例要临时改 comType/BS/STmin */
static CanTp_ChannelConfigType s_chCfg[1] =
{
	{
		.data              = s_chData,
		.AddressingFormat  = CANTP_STANDARD,
		.CanIfTxPduId      = (PduIdType)0x22u,
		.PduR_RxPduId      = (PduIdType)0x33u,
		.PduR_TxPduId      = (PduIdType)0x44u,
		.N_As              = 3u,
		.N_Bs              = 4u,
		.N_Cr              = 5u,
		.STmin             = 0u,
		.BS                = 0u,
		.N_TA              = 0u,
		.CanTpRxWftMax     = 2u,
		.LL_DL             = (uint8_t)TST_LL_DL,
		.padding           = 0xCCu,
		.comType           = CANTP_PHYSICAL,
	},
};

const CanTp_ConfigType CanTp_Config =
{
	.channelConfigs  = s_chCfg,
	.channelContexts = s_chCtx,
	.numOfChannels   = 1u,
};

/** @brief 断言通道状态机状态 */
static void CheckState(const char *name, uint8_t expect)
{
	uint8_t actual = s_chCtx[0].state;

	if (expect == actual)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（expect state=%u actual=%u）\n",
		             name, (unsigned)expect, (unsigned)actual);
	}
}

/* ============================ [ CanIf stub ] ============================ */

static int      s_canIfCalls;
static PduIdType s_canIfLastId;
static PduLengthType s_canIfLastLen;
static uint8_t  s_canIfLastData[64];
static Std_ReturnType s_canIfRet;

Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType *PduInfoPtr)
{
	s_canIfCalls++;
	s_canIfLastId = TxPduId;
	s_canIfLastLen = PduInfoPtr->SduLength;
	(void)memset(s_canIfLastData, 0, sizeof(s_canIfLastData));
	if (PduInfoPtr->SduLength <= (PduLengthType)sizeof(s_canIfLastData))
	{
		(void)memcpy(s_canIfLastData, PduInfoPtr->SduDataPtr,
		             (size_t)PduInfoPtr->SduLength);
	}
	return s_canIfRet;
}

/* ============================ [ PduR stub ] ============================ */

static int s_startCalls;
static PduLengthType s_startLen;          /**< StartOfReception 的 tpSduLength */
static uint8_t s_rxAssembled[64];         /**< CopyRxData 拼出的接收数据 */
static PduLengthType s_rxAssembledLen;
static int s_copyRxCalls;
static BufReq_ReturnType s_startRet;
static BufReq_ReturnType s_copyRxRet;

static int s_copyTxCalls;
static uint8_t s_txSource[64];            /**< CopyTxData 的数据源 */
static PduLengthType s_txSourceLen;
static PduLengthType s_txSourceOffset;
static BufReq_ReturnType s_copyTxRet;
static int s_txRetryRewind;               /**< 1 = 模拟"支持按 retry 回退"的上层 */

static int s_rxIndCalls;
static Std_ReturnType s_rxIndLast;
static int s_txConfCalls;
static Std_ReturnType s_txConfLast;

BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType *info,
                                       const RetryInfoType *retry,
                                       PduLengthType *availableDataPtr)
{
	(void)id;
	(void)retry;
	s_copyTxCalls++;
	if (BUFREQ_OK != s_copyTxRet)
	{
		return s_copyTxRet;
	}
	if ((s_txSourceOffset + info->SduLength) > s_txSourceLen)
	{
		/* 默认模拟真实 Dcm_CopyTxData：忽略 retry 参数、只按 TxIndex 顺序推进，
		 * 数据取完就拒绝。s_txRetryRewind=1 时模拟"按 retry 语义回退上一块"的
		 * 上层，用于把缺陷隔离在"上层是否支持重取"这一层。 */
		if ((0 != s_txRetryRewind) && (s_txSourceOffset >= info->SduLength))
		{
			s_txSourceOffset -= info->SduLength;
		}
		else
		{
			return BUFREQ_E_NOT_OK;
		}
	}
	(void)memcpy(info->SduDataPtr, &s_txSource[s_txSourceOffset],
	             (size_t)info->SduLength);
	s_txSourceOffset += info->SduLength;
	*availableDataPtr = s_txSourceLen - s_txSourceOffset;
	return BUFREQ_OK;
}

BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType *info,
                                             PduLengthType tpSduLength,
                                             PduLengthType *bufferSizePtr)
{
	(void)id;
	(void)info;
	s_startCalls++;
	s_startLen = tpSduLength;
	*bufferSizePtr = (PduLengthType)sizeof(s_rxAssembled);
	return s_startRet;
}

BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType *info,
                                       PduLengthType *bufferSizePtr)
{
	(void)id;
	s_copyRxCalls++;
	if (BUFREQ_OK != s_copyRxRet)
	{
		return s_copyRxRet;
	}
	if ((s_rxAssembledLen + info->SduLength) <= (PduLengthType)sizeof(s_rxAssembled))
	{
		(void)memcpy(&s_rxAssembled[s_rxAssembledLen], info->SduDataPtr,
		             (size_t)info->SduLength);
		s_rxAssembledLen += info->SduLength;
	}
	*bufferSizePtr = (PduLengthType)sizeof(s_rxAssembled) - s_rxAssembledLen;
	return BUFREQ_OK;
}

void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result)
{
	(void)id;
	s_rxIndCalls++;
	s_rxIndLast = result;
}

void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result)
{
	(void)id;
	s_txConfCalls++;
	s_txConfLast = result;
}

/* ============================ [ 用例辅助 ] ============================ */

/** @brief 重置 stub/配置/通道（每个子用例开头调用） */
static void Tst_Reset(void)
{
	(void)memset(s_chData, 0, sizeof(s_chData));
	(void)memset(s_chCtx, 0, sizeof(s_chCtx));
	(void)memset(s_rxAssembled, 0, sizeof(s_rxAssembled));
	(void)memset(s_txSource, 0, sizeof(s_txSource));

	s_chCfg[0].N_As = 3u;
	s_chCfg[0].N_Bs = 4u;
	s_chCfg[0].N_Cr = 5u;
	s_chCfg[0].STmin = 0u;
	s_chCfg[0].BS = 0u;
	s_chCfg[0].CanTpRxWftMax = 2u;
	s_chCfg[0].LL_DL = (uint8_t)TST_LL_DL;
	s_chCfg[0].padding = 0xCCu;
	s_chCfg[0].comType = CANTP_PHYSICAL;

	s_canIfCalls = 0;
	s_canIfLastId = 0u;
	s_canIfLastLen = 0u;
	(void)memset(s_canIfLastData, 0, sizeof(s_canIfLastData));
	s_canIfRet = E_OK;

	s_startCalls = 0;
	s_startLen = 0u;
	s_rxAssembledLen = 0u;
	s_copyRxCalls = 0;
	s_startRet = BUFREQ_OK;
	s_copyRxRet = BUFREQ_OK;
	s_copyTxCalls = 0;
	s_txSourceLen = 0u;
	s_txSourceOffset = 0u;
	s_copyTxRet = BUFREQ_OK;
	s_txRetryRewind = 0;

	s_rxIndCalls = 0;
	s_rxIndLast = 0xFFu;
	s_txConfCalls = 0;
	s_txConfLast = 0xFFu;

	s_detCount = 0;
	s_detModule = 0u;
	s_detApi = 0u;
	s_detError = 0u;

	CanTp_Init(NULL);
}

/** @brief 注入一帧 N-PDU 到 CanTp（通道 0） */
static void Tst_RxFrame(const uint8_t *data, PduLengthType len)
{
	PduInfoType info;

	info.SduDataPtr = (uint8_t *)data;
	info.SduLength = len;
	info.MetaDataPtr = NULL;

	CanTp_RxIndication((PduIdType)TST_CH, &info);
}

/**
 * @brief 发起一次发送（通道 0）
 * @note  同时把数据装进 PduR stub 的发送源：CanTp 不缓存整包，每帧都通过
 *        `PduR_CanTpCopyTxData()` 现取，stub 必须能按偏移吐出同一份数据。
 */
static Std_ReturnType Tst_Transmit(const uint8_t *data, PduLengthType len)
{
	PduInfoType info;
	PduLengthType copyLen = len;

	/* 大长度（FF_DL 边界用例）只保留前 64 字节：CanTp 首帧只取 6 字节，
	 * 但 stub 的 s_txSourceLen 必须是声明的整包长度，否则取数会失败。 */
	if (copyLen > (PduLengthType)sizeof(s_txSource))
	{
		copyLen = (PduLengthType)sizeof(s_txSource);
	}
	if (copyLen > 0u)
	{
		(void)memmove(s_txSource, data, (size_t)copyLen);
	}
	s_txSourceLen = len;
	s_txSourceOffset = 0u;

	info.SduDataPtr = (uint8_t *)data;
	info.SduLength = len;
	info.MetaDataPtr = NULL;

	return CanTp_Transmit((PduIdType)TST_CH, &info);
}

/** @brief 确认一帧发送完成（通道 0） */
static void Tst_TxConfirm(Std_ReturnType result)
{
	CanTp_TxConfirmation((PduIdType)TST_CH, result);
}

/** @brief 注入一个 FC（流控）帧：fs=0x30 CTS / 0x31 WAIT / 0x32 OVFLW */
static void Tst_InjFc(uint8_t fs, uint8_t bs, uint8_t stMin)
{
	uint8_t fc[TST_LL_DL] = { 0u };

	fc[0] = (uint8_t)(0x30u | (fs & 0x0Fu));
	fc[1] = bs;
	fc[2] = stMin;
	Tst_RxFrame(fc, (PduLengthType)TST_LL_DL);
}

/** @brief 跑 10 ms 主函数 n 拍（通道 0） */
static void Tst_RunMain(int times)
{
	int i;

	for (i = 0; i < times; i++)
	{
		CanTp_MainFunction();
	}
}

/* ============================ [ 用例 ] ============================ */

/** @brief A. 未初始化 / 初始化 / 版本 / 非法通道 */
static void Phase_UninitAndInit(void)
{
	Std_VersionInfoType ver;
	uint8_t sf[2] = { 0x01u, 0x55u };

	(void)printf("-- A. 未初始化 / 初始化 / 版本 --\n");

	/* 未初始化：s_config 为 NULL，所有入口只报 DET 不崩 */
	s_detCount = 0;
	CanTp_MainFunction();
	CheckDet("未初始化 MainFunction 上报 CANTP_E_UNINIT（api=0x06）", 0x06u,
	         CANTP_E_UNINIT);

	s_detCount = 0;
	CheckEq("未初始化 Transmit → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Tst_Transmit(sf, (PduLengthType)sizeof(sf)));
	CheckDet("未初始化 Transmit 上报 CANTP_E_UNINIT（api=0x02）", 0x02u, CANTP_E_UNINIT);

	s_detCount = 0;
	CanTp_InitChannel((uint8_t)TST_CH);
	CheckDet("未初始化 InitChannel 上报 CANTP_E_UNINIT（api=0x01）", 0x01u, CANTP_E_UNINIT);

	/* 未初始化时接收/确认/快速主函数入口也只报 DET 不崩 */
	s_detCount = 0;
	CanTp_RxIndication((PduIdType)TST_CH, NULL);
	CheckDet("未初始化 RxIndication 上报 CANTP_E_UNINIT（api=0x04）", 0x04u,
	         CANTP_E_UNINIT);

	s_detCount = 0;
	CanTp_TxConfirmation((PduIdType)TST_CH, E_OK);
	CheckDet("未初始化 TxConfirmation 上报 CANTP_E_UNINIT（api=0x05）", 0x05u,
	         CANTP_E_UNINIT);

	s_detCount = 0;
	CanTp_MainFunction_Fast();
	CheckDet("未初始化 MainFunction_Fast 上报 CANTP_E_UNINIT（api=0x07）", 0x07u,
	         CANTP_E_UNINIT);

	/* 初始化后 */
	CanTp_Init(NULL);
	CheckState("Init 后通道空闲", CANTP_ST_IDLE);

	(void)memset(&ver, 0, sizeof(ver));
	CanTp_GetVersionInfo(&ver);
	CheckEq("版本 moduleID = MODULE_ID_CANTP", (uint32_t)MODULE_ID_CANTP,
	        (uint32_t)ver.moduleID);
	CheckEq("版本 2.0.0", 2u, (uint32_t)ver.sw_major_version);
	CanTp_GetVersionInfo(NULL);   /* 不崩 */

	s_detCount = 0;
	CanTp_InitChannel((uint8_t)TST_CH_INVALID);
	CheckDet("InitChannel 非法通道上报 CANTP_E_PARAM_ID（api=0x01）", 0x01u,
	         CANTP_E_PARAM_ID);

	s_detCount = 0;
	CanTp_GetVersionInfo(NULL);
	CheckDet("GetVersionInfo(NULL) 上报 CANTP_E_PARAM_POINTER（api=0x03）",
	         0x03u, CANTP_E_PARAM_POINTER);
}

/** @brief B. SF 发送 */
static void Phase_SfTx(void)
{
	uint8_t payload[3] = { 0x11u, 0x22u, 0x33u };
	uint8_t data[10];

	(void)printf("-- B. SF 发送 --\n");

	Tst_Reset();
	CheckEq("SF 发送 → E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(payload, (PduLengthType)sizeof(payload)));
	CheckEq("SF 发送调用 CanIf 一次", 1, s_canIfCalls);
	CheckEq("CanIf 收到 CanIfTxPduId=0x22", 0x22u, (uint32_t)s_canIfLastId);
	CheckEq("SF 帧 SduLength = LL_DL(8)", 8u, (uint32_t)s_canIfLastLen);
	CheckEq("SF PCI = 0x03（长度 3）", 0x03u, s_canIfLastData[0]);
	Check("SF 载荷 11 22 33", (0x11u == s_canIfLastData[1]) &&
	      (0x22u == s_canIfLastData[2]) && (0x33u == s_canIfLastData[3]));
	Check("SF 尾部用 padding(0xCC) 填满", (0xCCu == s_canIfLastData[4]) &&
	      (0xCCu == s_canIfLastData[7]));
	CheckState("SF 发出后等发送确认", CANTP_ST_TX_SF_CONFIRM);
	CheckEq("SF 发送等 N_As 超时(3)", 3u, (uint32_t)s_chCtx[0].timer);

	/* 发送期间再次 Transmit 必须忙拒 */
	s_detCount = 0;
	CheckEq("发送未完成时再次 Transmit → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Tst_Transmit(payload, (PduLengthType)sizeof(payload)));
	CheckEq("忙拒不是参数错误（不报 DET）", 0, s_detCount);

	Tst_TxConfirm(E_OK);
	CheckEq("发送确认后 PduR 收到 TxConfirmation 一次", 1, s_txConfCalls);
	CheckEq("TxConfirmation 结果 E_OK", (uint32_t)E_OK, (uint32_t)s_txConfLast);
	CheckState("发送确认后通道回到 IDLE", CANTP_ST_IDLE);

	/* 再发一帧确认通道可复用 */
	(void)memset(data, 0x5A, sizeof(data));
	payload[0] = 0x5Au;
	payload[1] = 0xA5u;
	CheckEq("确认后再发 SF → E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(payload, 2u));
	CheckEq("再发 SF PCI = 0x02", 0x02u, s_canIfLastData[0]);
}

/**
 * @brief C. CanIf 忙 → RETRY；同时暴露"重试不通知上层"的缺陷
 *
 * @note  `CanTp.c` 在 CanIf 返回忙时进入 TX_RETRY，但重发前会再次调
 *        `PduR_CanTpCopyTxData(..., NULL, ...)`，而真实 `Dcm_CopyTxData()`
 *        忽略 retry 参数、无条件推进 TxIndex（`Dcm.c` 里 `(void)retry;`）。
 *        于是"重试取到的是下一段数据 / 取不到数据"，Host 用两种上层模型
 *        把状态机与这个契约缺口分开钉住：
 *        - 真实 Dcm 语义 → 重试取数失败，发送中止（缺陷已登记，不改运行时）；
 *        - 支持 retry 回退的上层 → 同一状态机能正确重发（状态机本身没问题）。
 */
static void Phase_SfTxBusyRetry(void)
{
	uint8_t payload[2] = { 0x66u, 0x77u };

	(void)printf("-- C. CanIf 忙：缓存帧重试（不重复向上取数）--\n");

	/* C1. SF 忙重试：不再次 PduR_CanTpCopyTxData，重发同一帧 */
	Tst_Reset();
	s_canIfRet = CAN_BUSY;
	CheckEq("CanIf 忙时 Transmit 仍返回 E_OK（进入 RETRY）", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(payload, 2u));
	CheckState("CanIf 忙 → 状态 TX_RETRY", CANTP_ST_TX_RETRY);
	CheckEq("第一次 CanIf 调用仍发生", 1, s_canIfCalls);
	CheckEq("第一次取数一次", 1, s_copyTxCalls);

	s_canIfRet = E_OK;
	CanTp_MainFunction_Fast();
	CheckEq("重试不再向上取数（缓存帧）", 1, s_copyTxCalls);
	CheckEq("重试重发 CanIf +1", 2, s_canIfCalls);
	CheckEq("重发仍为同一 SF（PCI 0x02）", 0x02u, s_canIfLastData[0]);
	Check("重发载荷未错位", (0x66u == s_canIfLastData[1]) &&
	      (0x77u == s_canIfLastData[2]));
	CheckState("重发成功 → 等发送确认", CANTP_ST_TX_SF_CONFIRM);

	Tst_TxConfirm(E_OK);
	CheckEq("重发确认 → PduR TxConfirmation E_OK", (uint32_t)E_OK,
	        (uint32_t)s_txConfLast);
	CheckState("确认后 IDLE", CANTP_ST_IDLE);

	/* C2. FF 忙重试：同样复用缓存帧，不重复取数、SN 不重复推进 */
	{
		uint8_t big[10] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u };

		Tst_Reset();
		s_canIfRet = CAN_BUSY;
		(void)Tst_Transmit(big, 10u);
		CheckState("FF 忙 → 状态 TX_RETRY", CANTP_ST_TX_RETRY);
		CheckEq("FF 第一次取数一次", 1, s_copyTxCalls);

		s_canIfRet = E_OK;
		CanTp_MainFunction_Fast();
		CheckEq("FF 重试不再取数", 1, s_copyTxCalls);
		CheckEq("FF 重试重发 CanIf +1", 2, s_canIfCalls);
		CheckEq("重发仍为 FF（PCI 0x10）", 0x10u, s_canIfLastData[0]);
		CheckEq("FF 重发载荷首字节", 0x01u, s_canIfLastData[2]);
		CheckState("FF 重发成功 → 等发送确认", CANTP_ST_TX_FF_CONFIRM);

		Tst_TxConfirm(E_OK);
		CheckState("FF 确认后等 FC", CANTP_ST_TX_WAIT_FC);
	}
}

/** @brief D. SF 接收边界 */
static void Phase_SfRx(void)
{
	uint8_t sfOk[TST_LL_DL] = { 0x03u, 0xAAu, 0xBBu, 0xCCu, 0u, 0u, 0u, 0u };
	uint8_t sfZero[TST_LL_DL] = { 0x00u, 0x11u, 0u, 0u, 0u, 0u, 0u, 0u };
	uint8_t sfOver[TST_LL_DL] = { 0x07u, 0x00u, 0u, 0u, 0u, 0u, 0u, 0u };

	(void)printf("-- D. SF 接收边界 --\n");

	Tst_Reset();
	Tst_RxFrame(sfOk, (PduLengthType)TST_LL_DL);
	CheckEq("SF 接收：StartOfReception 一次", 1, s_startCalls);
	CheckEq("SF 接收：提交长度 3", 3u, (uint32_t)s_startLen);
	CheckEq("SF 接收：CopyRxData 一次", 1, s_copyRxCalls);
	CheckEq("SF 接收：数据拼出 3 字节", 3u, (uint32_t)s_rxAssembledLen);
	Check("SF 接收：数据内容 AA BB CC", (0xAAu == s_rxAssembled[0]) &&
	      (0xBBu == s_rxAssembled[1]) && (0xCCu == s_rxAssembled[2]));
	CheckEq("SF 接收：RxIndication 结果 E_OK", (uint32_t)E_OK, (uint32_t)s_rxIndLast);

	/* SF 长度 0：忽略，不调 PduR */
	Tst_Reset();
	Tst_RxFrame(sfZero, (PduLengthType)TST_LL_DL);
	CheckEq("SF 长度 0 被忽略（不调 StartOfReception）", 0, s_startCalls);
	CheckEq("SF 长度 0 被忽略（不调 RxIndication）", 0, s_rxIndCalls);

	/* SF 声称长度超过本帧：忽略 */
	Tst_Reset();
	Tst_RxFrame(sfOver, 3u);
	CheckEq("SF 长度超帧长被忽略", 0, s_startCalls);
}

/** @brief E/F. FF+CF 接收、序号错误、超时与溢出 */
static void Phase_FfCfRx(void)
{
	uint8_t ff[TST_LL_DL] = { 0x10u, 0x0Au, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u };
	uint8_t cfOk[TST_LL_DL] = { 0x21u, 0x77u, 0x88u, 0x99u, 0xAAu, 0u, 0u, 0u };
	uint8_t cfBad[TST_LL_DL] = { 0x22u, 0x77u, 0u, 0u, 0u, 0u, 0u, 0u };
	uint8_t ffInvalid[TST_LL_DL] = { 0x10u, 0x06u, 0x11u, 0x22u, 0u, 0u, 0u, 0u };

	(void)printf("-- E. FF/CF 接收 --\n");

	/* 正常：FF 申请 10 字节、收 6 字节、回 FC(CTS) */
	Tst_Reset();
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	CheckEq("FF 接收：StartOfReception 一次", 1, s_startCalls);
	CheckEq("FF 接收：tpSduLength = 10", 10u, (uint32_t)s_startLen);
	CheckEq("FF 接收：首帧拷入 6 字节", 6u, (uint32_t)s_rxAssembledLen);
	CheckState("FF 接收后等 CF", CANTP_ST_RX_WAIT_CF);
	CheckEq("FF 后发流控帧（CanIf 一次）", 1, s_canIfCalls);
	CheckEq("流控帧 PCI = FC CTS(0x30)", 0x30u, s_canIfLastData[0]);
	CheckEq("流控帧 BS = 配置 0", 0x00u, s_canIfLastData[1]);
	CheckEq("流控帧 STmin = 配置 0", 0x00u, s_canIfLastData[2]);
	CheckEq("流控帧等发送确认（fcPending=1）", 1u, (uint32_t)s_chCtx[0].fcPending);
	Tst_TxConfirm(E_OK);   /* 流控帧发送确认，避免污染后续 */
	CheckEq("流控帧确认后 fcPending 清零", 0u, (uint32_t)s_chCtx[0].fcPending);
	CheckEq("FF 等 CF 超时 = N_Cr(5)", 5u, (uint32_t)s_chCtx[0].timer);

	/* CF：收齐剩余 4 字节 */
	Tst_RxFrame(cfOk, (PduLengthType)TST_LL_DL);
	CheckEq("CF 接收：CopyRxData 累计 2 次", 2, s_copyRxCalls);
	CheckEq("CF 接收：总长 10", 10u, (uint32_t)s_rxAssembledLen);
	CheckEq("CF 接收：RxIndication E_OK", (uint32_t)E_OK, (uint32_t)s_rxIndLast);
	CheckState("收齐后通道 IDLE", CANTP_ST_IDLE);

	/* CF 序号错误：中止并回 E_NOT_OK */
	Tst_Reset();
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	Tst_TxConfirm(E_OK);
	Tst_RxFrame(cfBad, (PduLengthType)TST_LL_DL);
	CheckEq("CF 序号错误 → RxIndication E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_rxIndLast);
	CheckState("CF 序号错误后通道复位", CANTP_ST_IDLE);

	/* FF 长度非法（total <= 首帧可载）：忽略 */
	Tst_Reset();
	Tst_RxFrame(ffInvalid, (PduLengthType)TST_LL_DL);
	CheckEq("FF total<=首帧长度 被忽略", 0, s_startCalls);

	/* N_Cr 超时：4 拍不触发，第 5 拍中止 */
	Tst_Reset();
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	Tst_TxConfirm(E_OK);
	Tst_RunMain(4);
	CheckEq("N_Cr 未到（4 拍）不中止", 0, s_rxIndCalls);
	Tst_RunMain(1);
	CheckEq("N_Cr 到期 → RxIndication E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_rxIndLast);
	CheckState("N_Cr 超时后通道复位", CANTP_ST_IDLE);

	/* StartOfReception 拒绝 → 回 FC OVFLW 并复位 */
	Tst_Reset();
	s_startRet = BUFREQ_E_NOT_OK;
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	CheckEq("StartOfReception 拒绝时回 OVFLW 流控", 0x32u, s_canIfLastData[0]);
	CheckEq("StartOfReception 拒绝时不发 RxIndication", 0, s_rxIndCalls);
	CheckState("OVFLW 后通道复位", CANTP_ST_IDLE);
	s_startRet = BUFREQ_OK;

	/* 首帧 CopyRxData 失败 → RxIndication E_NOT_OK */
	Tst_Reset();
	s_copyRxRet = BUFREQ_E_NOT_OK;
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	CheckEq("FF CopyRxData 失败 → RxIndication E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_rxIndLast);
	CheckState("FF CopyRxData 失败后复位", CANTP_ST_IDLE);
	s_copyRxRet = BUFREQ_OK;

	/* CF CopyRxData 失败 → 中止 */
	Tst_Reset();
	Tst_RxFrame(ff, (PduLengthType)TST_LL_DL);
	Tst_TxConfirm(E_OK);
	s_copyRxRet = BUFREQ_E_NOT_OK;
	Tst_RxFrame(cfOk, (PduLengthType)TST_LL_DL);
	CheckEq("CF CopyRxData 失败 → RxIndication E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_rxIndLast);
	CheckState("CF CopyRxData 失败后复位", CANTP_ST_IDLE);
	s_copyRxRet = BUFREQ_OK;

	/* BS=1 接收：收满一块后补发 FC */
	Tst_Reset();
	s_chCfg[0].BS = 1u;
	{
		uint8_t ff18[TST_LL_DL] = { 0x10u, 0x12u, 0x11u, 0x22u, 0x33u,
		                            0x44u, 0x55u, 0x66u };
		uint8_t cf1[TST_LL_DL] = { 0x21u, 0xA1u, 0xA2u, 0xA3u, 0xA4u,
		                           0xA5u, 0xA6u, 0xA7u };
		uint8_t cf2[TST_LL_DL] = { 0x22u, 0xB1u, 0xB2u, 0xB3u, 0xB4u,
		                           0u, 0u, 0u };
		Tst_RxFrame(ff18, (PduLengthType)TST_LL_DL);
		Tst_TxConfirm(E_OK);
		CheckEq("BS=1 首帧后先发一次 FC", 1, s_canIfCalls);
		Tst_RxFrame(cf1, (PduLengthType)TST_LL_DL);
		CheckEq("BS=1 收满 1 个 CF 后补发 FC", 2, s_canIfCalls);
		CheckEq("补发的仍是 FC CTS", 0x30u, s_canIfLastData[0]);
		Tst_TxConfirm(E_OK);
		Tst_RxFrame(cf2, (PduLengthType)TST_LL_DL);
		CheckEq("BS=1 收齐 18 字节", 18u, (uint32_t)s_rxAssembledLen);
		CheckEq("BS=1 收齐 → RxIndication E_OK", (uint32_t)E_OK,
		        (uint32_t)s_rxIndLast);
	}
	s_chCfg[0].BS = 0u;
}

/** @brief G/H. 多帧发送：FC 处理 / 超时 / 失败 */
static void Phase_TxFf(void)
{
	uint8_t src[18];

	(void)printf("-- G/H. 多帧发送（FF/FC/CF）--\n");

	(void)memset(src, 0, sizeof(src));
	{
		uint8_t i;
		for (i = 0u; i < (uint8_t)sizeof(src); i++)
		{
			src[i] = (uint8_t)(0x10u + i);
		}
	}

	/* ---- 正常 CTS：FF → 等 FC → CF → 发送完成 ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	CheckEq("多帧发送 → E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 10u));
	CheckEq("FF PCI 高 4 位 = 0x1、长度高 4 位=0", 0x10u, s_canIfLastData[0]);
	CheckEq("FF 长度低字节 = 10", 0x0Au, s_canIfLastData[1]);
	CheckEq("FF 首帧载 6 字节", 6u, (uint32_t)s_chCtx[0].txOffset);
	CheckState("FF 发出后等发送确认", CANTP_ST_TX_FF_CONFIRM);

	Tst_TxConfirm(E_OK);
	CheckState("FF 确认后等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("等 FC 超时 = N_Bs(4)", 4u, (uint32_t)s_chCtx[0].timer);

	Tst_InjFc(0x00u, 0x00u, 0x00u);   /* CTS */
	CheckEq("FC(CTS) 后发第一帧 CF", 2, s_canIfCalls);
	CheckEq("CF PCI SN = 1", 0x21u, s_canIfLastData[0]);
	Check("CF 携带源数据第 6~9 字节", (0x16u == s_canIfLastData[1]) &&
	      (0x17u == s_canIfLastData[2]) && (0x18u == s_canIfLastData[3]) &&
	      (0x19u == s_canIfLastData[4]));
	Check("CF 尾部 padding", (uint8_t)0xCCu == s_canIfLastData[5]);
	CheckState("CF 发出后等发送确认", CANTP_ST_TX_CF_CONFIRM);
	Tst_TxConfirm(E_OK);
	CheckEq("最后一帧 CF 确认 → PduR TxConfirmation E_OK", (uint32_t)E_OK,
	        (uint32_t)s_txConfLast);
	CheckState("发送完成后 IDLE", CANTP_ST_IDLE);

	/* ---- FC WAIT：超过 WFTmax(2) 中止 ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	Tst_InjFc(0x01u, 0u, 0u);   /* WAIT #1 */
	CheckState("FC(WAIT) #1 继续等 FC", CANTP_ST_TX_WAIT_FC);
	Tst_InjFc(0x01u, 0u, 0u);   /* WAIT #2 */
	CheckState("FC(WAIT) #2 继续等 FC", CANTP_ST_TX_WAIT_FC);
	Tst_InjFc(0x01u, 0u, 0u);   /* WAIT #3 → 超过 WFTmax */
	CheckEq("WAIT 超过 WFTmax → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_txConfLast);
	CheckState("WAIT 超限后复位", CANTP_ST_IDLE);

	/* ---- FC OVFLW：中止发送 ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	Tst_InjFc(0x02u, 0u, 0u);   /* OVFLW */
	CheckEq("FC(OVFLW) → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_txConfLast);
	CheckState("OVFLW 后复位", CANTP_ST_IDLE);

	/* ---- FC 帧长 <3：忽略（不改变等待状态/定时器） ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	{
		uint8_t shortFc[2] = { 0x30u, 0x00u };
		uint16_t timerBefore = s_chCtx[0].timer;
		Tst_RxFrame(shortFc, 2u);
		CheckEq("FC 帧长<3 被忽略（定时器不变）", (uint32_t)timerBefore,
		        (uint32_t)s_chCtx[0].timer);
		CheckState("FC 帧长<3 仍等 FC", CANTP_ST_TX_WAIT_FC);
	}

	/* ---- N_Bs 超时：3 拍不中止，第 4 拍中止 ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	Tst_RunMain(3);
	CheckEq("N_Bs 未到（3 拍）不中止", 0, s_txConfCalls);
	Tst_RunMain(1);
	CheckEq("N_Bs 到期 → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_txConfLast);
	CheckState("N_Bs 超时后复位", CANTP_ST_IDLE);

	/* ---- N_As 超时（SF 等发送确认）---- */
	Tst_Reset();
	{
		uint8_t sf[2] = { 0x55u, 0x66u };
		(void)Tst_Transmit(sf, 2u);
		Tst_RunMain(2);
		CheckEq("N_As 未到（2 拍）不中止", 0, s_txConfCalls);
		Tst_RunMain(1);
		CheckEq("N_As 到期 → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
		        (uint32_t)s_txConfLast);
		CheckState("N_As 超时后复位", CANTP_ST_IDLE);
	}

	/* ---- 发送确认 E_NOT_OK：直接中止 ---- */
	Tst_Reset();
	{
		uint8_t sf[2] = { 0x55u, 0x66u };
		(void)Tst_Transmit(sf, 2u);
		Tst_TxConfirm(E_NOT_OK);
		CheckEq("发送确认失败 → PduR TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
		        (uint32_t)s_txConfLast);
		CheckState("确认失败后复位", CANTP_ST_IDLE);
	}

	/* ---- CopyTxData 失败：发送中止 ---- */
	Tst_Reset();
	s_copyTxRet = BUFREQ_E_NOT_OK;
	{
		uint8_t sf[2] = { 0x55u, 0x66u };
		CheckEq("CopyTxData 失败 → Transmit E_NOT_OK", (uint32_t)E_NOT_OK,
		        (uint32_t)Tst_Transmit(sf, 2u));
		CheckEq("CopyTxData 失败 → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
		        (uint32_t)s_txConfLast);
		CheckState("CopyTxData 失败后复位", CANTP_ST_IDLE);
	}
	s_copyTxRet = BUFREQ_OK;

	/* ---- STmin：FC(CTS) STmin=5 → 5 个 1 ms 拍后才发 CF ---- */
	Tst_Reset();
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	Tst_InjFc(0x00u, 0x00u, 5u);   /* CTS，STmin=5ms */
	CheckState("STmin>0 → 进入 CF 间隔等待", CANTP_ST_TX_CF_GAP);
	CheckEq("STmin 倒计时 = 5", 5u, (uint32_t)s_chCtx[0].stMinTimer);
	{
		int i;
		for (i = 0; i < 4; i++)
		{
			CanTp_MainFunction_Fast();
		}
	}
	CheckEq("STmin 未到（4 个 1ms 拍）不发 CF", 1, s_canIfCalls);
	CanTp_MainFunction_Fast();
	CheckEq("STmin 到期后发 CF", 2, s_canIfCalls);

	/* ---- BS=1 发送：CF 确认后回等 FC ---- */
	Tst_Reset();
	s_txSourceLen = 18u;
	(void)memcpy(s_txSource, src, 18u);
	(void)Tst_Transmit(s_txSource, 18u);
	Tst_TxConfirm(E_OK);            /* FF1 确认 */
	Tst_InjFc(0x00u, 1u, 0u);       /* CTS，BS=1 */
	CheckEq("BS=1 发第一帧 CF", 2, s_canIfCalls);
	Tst_TxConfirm(E_OK);            /* CF1 确认 → 回等 FC */
	CheckState("BS=1 发满一块后回等 FC", CANTP_ST_TX_WAIT_FC);
	Tst_InjFc(0x00u, 1u, 0u);       /* 第二次 CTS */
	CheckEq("第二次 FC(CTS) 后发第二帧 CF", 3, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=1 发送完成 → TxConfirmation E_OK", (uint32_t)E_OK,
	        (uint32_t)s_txConfLast);
	CheckState("BS=1 发送完成后 IDLE", CANTP_ST_IDLE);

	/* ---- 功能寻址不能发多帧 ---- */
	Tst_Reset();
	s_chCfg[0].comType = CANTP_FUNCTIONAL;
	s_txSourceLen = 10u;
	(void)memcpy(s_txSource, src, 10u);
	CheckEq("功能寻址发多帧 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 10u));
	CheckEq("功能寻址发多帧不调 CanIf", 0, s_canIfCalls);
	CheckState("功能寻址拒绝后 IDLE", CANTP_ST_IDLE);
	s_chCfg[0].comType = CANTP_PHYSICAL;
}

/** @brief I. 参数错误 / 非法通道 / 主函数入口 */
static void Phase_ApiErrors(void)
{
	uint8_t sf[2] = { 0x55u, 0x66u };

	(void)printf("-- I. 参数错误 / 非法通道 DET --\n");

	Tst_Reset();

	s_detCount = 0;
	CheckEq("Transmit 非法通道 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanTp_Transmit((PduIdType)TST_CH_INVALID, NULL));
	CheckDet("Transmit 非法通道上报 CANTP_E_INVALID_TX_ID", 0x02u,
	         CANTP_E_INVALID_TX_ID);

	s_detCount = 0;
	CheckEq("Transmit 空指针 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanTp_Transmit((PduIdType)TST_CH, NULL));
	CheckDet("Transmit 空指针上报 CANTP_E_PARAM_POINTER", 0x02u,
	         CANTP_E_PARAM_POINTER);

	{
		PduInfoType info;
		uint8_t zero = 0u;
		info.SduDataPtr = &zero;
		info.SduLength = 0u;
		info.MetaDataPtr = NULL;
		s_detCount = 0;
		CheckEq("Transmit 长度 0 → E_NOT_OK", (uint32_t)E_NOT_OK,
		        (uint32_t)CanTp_Transmit((PduIdType)TST_CH, &info));
		CheckDet("Transmit 长度 0 上报 CANTP_E_PARAM_POINTER", 0x02u,
		         CANTP_E_PARAM_POINTER);
	}

	s_detCount = 0;
	CanTp_RxIndication((PduIdType)TST_CH_INVALID, NULL);
	CheckDet("RxIndication 非法通道上报 CANTP_E_INVALID_RX_ID", 0x04u,
	         CANTP_E_INVALID_RX_ID);

	s_detCount = 0;
	CanTp_RxIndication((PduIdType)TST_CH, NULL);
	CheckDet("RxIndication 空指针上报 CANTP_E_PARAM_POINTER", 0x04u,
	         CANTP_E_PARAM_POINTER);

	s_detCount = 0;
	CanTp_TxConfirmation((PduIdType)TST_CH_INVALID, E_OK);
	CheckDet("TxConfirmation 非法通道上报 CANTP_E_INVALID_TX_ID", 0x05u,
	         CANTP_E_INVALID_TX_ID);

	s_detCount = 0;
	CanTp_MainFunction_Channel((uint8_t)TST_CH_INVALID);
	CheckDet("MainFunction_Channel 非法通道上报 CANTP_E_PARAM_ID", 0x06u,
	         CANTP_E_PARAM_ID);

	s_detCount = 0;
	CanTp_MainFunction_ChannelFast((uint8_t)TST_CH_INVALID);
	CheckDet("MainFunction_ChannelFast 非法通道上报 CANTP_E_PARAM_ID", 0x07u,
	         CANTP_E_PARAM_ID);

	/* 正常入口：SF 收发后主函数空转不改变状态 */
	Tst_Reset();
	CheckEq("正常 SF 发送 → E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(sf, 2u));
	Tst_TxConfirm(E_OK);
	CanTp_MainFunction();
	CanTp_MainFunction_Fast();
	CheckState("空闲时主函数空转不改状态", CANTP_ST_IDLE);
}

/* ============================ [ J~N：P7 R0 边界补充 ] ============================ */

/** @brief 用固定图案填发送源（0x10, 0x11, ...） */
static void Tst_FillSource(PduLengthType len)
{
	PduLengthType index;

	for (index = 0u; (index < len) && (index < (PduLengthType)sizeof(s_txSource)); index++)
	{
		s_txSource[index] = (uint8_t)(0x10u + index);
	}
}

/** @brief 发起一条多帧发送并确认首帧（进入等 FC） */
static void Tst_StartFf(PduLengthType len)
{
	Tst_Reset();
	Tst_FillSource(len);
	(void)Tst_Transmit(s_txSource, len);
	Tst_TxConfirm(E_OK);
}

/** @brief J. 长度边界：SF 0/1/7、FF 8/255/256/4095/4096 */
static void Phase_LengthBoundaries(void)
{
	uint8_t one[1] = { 0x42u };
	uint8_t seven[7] = { 0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u, 0xA7u };
	uint8_t eight[8] = { 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u, 0xB5u, 0xB6u, 0xB7u };

	(void)printf("-- J. 长度边界（SF/FF 分支）--\n");

	/* 长度 0：不进入发送状态机 */
	Tst_Reset();
	CheckEq("长度 0 Transmit → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Tst_Transmit(one, 0u));
	CheckEq("长度 0 不调 CanIf", 0, s_canIfCalls);
	CheckState("长度 0 后仍 IDLE", CANTP_ST_IDLE);

	/* 长度 1：SF 最小长度 */
	Tst_Reset();
	CheckEq("长度 1 → SF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(one, 1u));
	CheckEq("长度 1 PCI = 0x01", 0x01u, s_canIfLastData[0]);
	CheckEq("长度 1 CanIf 帧长仍为 LL_DL(8)", 8u, (uint32_t)s_canIfLastLen);
	Check("长度 1 载荷 42 + padding 填满", (0x42u == s_canIfLastData[1]) &&
	      (0xCCu == s_canIfLastData[2]) && (0xCCu == s_canIfLastData[7]));
	CheckState("长度 1 等发送确认", CANTP_ST_TX_SF_CONFIRM);
	Tst_TxConfirm(E_OK);

	/* 长度 7：SF 最大长度，恰好填满无 padding */
	Tst_Reset();
	CheckEq("长度 7 → SF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(seven, 7u));
	CheckEq("长度 7 PCI = 0x07", 0x07u, s_canIfLastData[0]);
	Check("长度 7 载荷 A1..A7", (0xA1u == s_canIfLastData[1]) &&
	      (0xA7u == s_canIfLastData[7]));
	Check("长度 7 末字节为载荷而非 padding", 0xA7u == s_canIfLastData[7]);
	Tst_TxConfirm(E_OK);

	/* 长度 8：跨入 FF 分支 */
	Tst_Reset();
	CheckEq("长度 8 → FF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(eight, 8u));
	CheckEq("长度 8 转 FF（PCI 0x10）", 0x10u, s_canIfLastData[0]);
	CheckEq("长度 8 FF_DL 低字节 = 0x08", 0x08u, s_canIfLastData[1]);
	CheckEq("长度 8 FF 首帧载 6 字节", 6u, (uint32_t)s_chCtx[0].txOffset);
	Check("长度 8 FF 首帧载荷 B0..B5", (0xB0u == s_canIfLastData[2]) &&
	      (0xB5u == s_canIfLastData[7]));
	CheckState("长度 8 FF 后等发送确认", CANTP_ST_TX_FF_CONFIRM);
	Tst_TxConfirm(E_OK);
	CheckState("长度 8 FF 确认后等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("长度 8 等 FC 超时 = N_Bs(4)", 4u, (uint32_t)s_chCtx[0].timer);

	/* FF_DL = 255（0x0FF）：高 4 位为 0 */
	Tst_Reset();
	CheckEq("FF_DL 255 发送受理 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 255u));
	CheckEq("FF_DL 255 PCI 高 4 位 = 0x10", 0x10u, s_canIfLastData[0]);
	CheckEq("FF_DL 255 低字节 = 0xFF", 0xFFu, s_canIfLastData[1]);
	CheckEq("FF_DL 255 内部 sduLength", 255u, (uint32_t)s_chCtx[0].sduLength);

	/* FF_DL = 256（0x100）：高 4 位 = 1 */
	Tst_Reset();
	CheckEq("FF_DL 256 发送受理 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 256u));
	CheckEq("FF_DL 256 PCI 高 4 位 = 0x11", 0x11u, s_canIfLastData[0]);
	CheckEq("FF_DL 256 低字节 = 0x00", 0x00u, s_canIfLastData[1]);

	/* FF_DL = 4095（0xFFF）：12 位上限 */
	Tst_Reset();
	CheckEq("FF_DL 4095 发送受理 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 4095u));
	CheckEq("FF_DL 4095 PCI 高 4 位 = 0x1F", 0x1Fu, s_canIfLastData[0]);
	CheckEq("FF_DL 4095 低字节 = 0xFF", 0xFFu, s_canIfLastData[1]);

	/* FF_DL = 4096：入口接受但帧内高 4 位丢失（R1 待改） */
	Tst_Reset();
	CheckEq("R1 待改：FF_DL 4096 发送入口受理（无 0xFFF 上限拒绝）", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(s_txSource, 4096u));
	CheckEq("R1 待改：FF_DL 4096 帧内只保留低 12 位 → PCI 高 4 位回落 0x10",
	        0x10u, s_canIfLastData[0]);
	CheckEq("R1 待改：FF_DL 4096 帧内低字节被截断为 0x00", 0x00u,
	        s_canIfLastData[1]);
	CheckEq("R1 待改：FF_DL 4096 内部 sduLength 仍是 4096", 4096u,
	        (uint32_t)s_chCtx[0].sduLength);
}

/** @brief K. padding / 接收侧不校验 padding / 功能寻址现状 */
static void Phase_PaddingAndFunctional(void)
{
	uint8_t sf3[3] = { 0x11u, 0x22u, 0x33u };
	uint8_t sf2[2] = { 0x44u, 0x55u };
	uint8_t ff10[TST_LL_DL] = { 0x10u, 0x0Au, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u };
	uint8_t sfPad[TST_LL_DL] = { 0x03u, 0xAAu, 0xBBu, 0xCCu, 0x00u, 0xFFu, 0x55u, 0xAAu };
	uint8_t cfTail[TST_LL_DL] = { 0x21u, 0x01u, 0x02u, 0x03u, 0x04u, 0xEEu, 0xEEu, 0xEEu };
	uint8_t sfF[2] = { 0xABu, 0xCDu };
	uint8_t eight[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u };

	(void)printf("-- K. padding / 功能寻址现状 --\n");

	/* padding = 0：短帧尾部填 0 */
	Tst_Reset();
	s_chCfg[0].padding = 0x00u;
	CheckEq("padding=0 SF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(sf3, 3u));
	Check("padding=0 尾部 5 字节填 0", (0u == s_canIfLastData[4]) &&
	      (0u == s_canIfLastData[5]) && (0u == s_canIfLastData[6]) &&
	      (0u == s_canIfLastData[7]));
	Tst_TxConfirm(E_OK);

	/* padding = 0xA5：短帧尾部填配置值 */
	Tst_Reset();
	s_chCfg[0].padding = 0xA5u;
	CheckEq("padding=0xA5 SF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(sf2, 2u));
	Check("padding=0xA5 尾部 6 字节填 0xA5", (0xA5u == s_canIfLastData[3]) &&
	      (0xA5u == s_canIfLastData[5]) && (0xA5u == s_canIfLastData[7]));
	Tst_TxConfirm(E_OK);

	/* 流控帧同样使用配置的 padding */
	Tst_Reset();
	s_chCfg[0].padding = 0x5Au;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckEq("FF 后发流控帧一次", 1, s_canIfCalls);
	Check("FC 帧用配置 padding(0x5A) 填满", (0x30u == s_canIfLastData[0]) &&
	      (0x5Au == s_canIfLastData[3]) && (0x5Au == s_canIfLastData[7]));
	Tst_TxConfirm(E_OK);

	/* 接收侧不校验 padding：只按 PCI 长度交付 */
	Tst_Reset();
	Tst_RxFrame(sfPad, (PduLengthType)TST_LL_DL);
	CheckEq("接收 SF 只认 PCI 长度(3)", 3u, (uint32_t)s_rxAssembledLen);
	Check("接收 SF 只交付 PCI 长度内数据", (0xAAu == s_rxAssembled[0]) &&
	      (0xBBu == s_rxAssembled[1]) && (0xCCu == s_rxAssembled[2]));
	CheckEq("接收 SF padding 非 0xCC 也不拒绝", (uint32_t)E_OK,
	        (uint32_t)s_rxIndLast);

	/* 接收 CF 多余字节按剩余长度截断 */
	Tst_Reset();
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	Tst_TxConfirm(E_OK);
	Tst_RxFrame(cfTail, (PduLengthType)TST_LL_DL);
	CheckEq("接收 CF 按剩余长度截断（共 10）", 10u, (uint32_t)s_rxAssembledLen);
	Check("接收 CF 尾部 3 个填充字节不进入上层",
	      (0x01u == s_rxAssembled[6]) && (0x04u == s_rxAssembled[9]));
	CheckEq("接收 CF 尾部多余字节不校验", (uint32_t)E_OK, (uint32_t)s_rxIndLast);

	/* 功能寻址 RX：当前实现不区分物理/功能 */
	Tst_Reset();
	s_chCfg[0].comType = CANTP_FUNCTIONAL;
	Tst_RxFrame(sfPad, (PduLengthType)TST_LL_DL);
	CheckEq("功能寻址 RX 当前照收 SF（StartOfReception）", 1, s_startCalls);
	CheckEq("功能寻址 RX 当前照收 SF（RxIndication E_OK）", (uint32_t)E_OK,
	        (uint32_t)s_rxIndLast);

	Tst_Reset();
	s_chCfg[0].comType = CANTP_FUNCTIONAL;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckEq("功能寻址 RX 当前照收 FF（StartOfReception）", 1, s_startCalls);
	CheckEq("功能寻址 FF 后照发 FC", 1, s_canIfCalls);
	CheckEq("功能寻址 FF 后 FC 仍是 CTS", 0x30u, s_canIfLastData[0]);
	CheckState("功能寻址 FF 后等 CF", CANTP_ST_RX_WAIT_CF);
	Tst_TxConfirm(E_OK);

	/* 功能寻址 TX：单帧可发，多帧拒绝 */
	Tst_Reset();
	s_chCfg[0].comType = CANTP_FUNCTIONAL;
	CheckEq("功能寻址 SF 发送 E_OK", (uint32_t)E_OK,
	        (uint32_t)Tst_Transmit(sfF, 2u));
	CheckEq("功能寻址 SF PCI = 0x02", 0x02u, s_canIfLastData[0]);
	Tst_TxConfirm(E_OK);

	Tst_Reset();
	s_chCfg[0].comType = CANTP_FUNCTIONAL;
	s_detCount = 0;
	CheckEq("功能寻址 8 字节多帧 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Tst_Transmit(eight, 8u));
	CheckEq("功能寻址多帧不调 CanIf", 0, s_canIfCalls);
	CheckEq("功能寻址多帧拒绝不报 DET", 0, s_detCount);
	CheckState("功能寻址多帧拒绝后 IDLE", CANTP_ST_IDLE);
	s_chCfg[0].comType = CANTP_PHYSICAL;
}

/** @brief L. FC 细节：BS / STmin / 非法 FS / 帧长不足 / 分块 */
static void Phase_FlowControlEdge(void)
{
	uint8_t fcShort[2] = { 0x30u, 0x00u };
	uint8_t fcTiny[1] = { 0x30u };
	uint8_t fcIdle[3] = { 0x30u, 0x00u, 0x00u };
	uint16_t timerBefore;
	int i;

	(void)printf("-- L. FC 细节（BS/STmin/非法 FS）--\n");

	/* STmin = 0xF1：当前按 0 处理，立即发 CF */
	Tst_StartFf(10u);
	Tst_InjFc(0x00u, 0x00u, 0xF1u);
	CheckEq("STmin=0xF1 当前解析为 0", 0u, (uint32_t)s_chCtx[0].stMinMs);
	CheckEq("STmin=0xF1 立即发 CF（CanIf 2 次）", 2, s_canIfCalls);
	CheckState("STmin=0xF1 后等 CF 确认", CANTP_ST_TX_CF_CONFIRM);

	/* STmin = 0xF9：同样按 0 */
	Tst_StartFf(10u);
	Tst_InjFc(0x00u, 0x00u, 0xF9u);
	CheckEq("STmin=0xF9 当前解析为 0", 0u, (uint32_t)s_chCtx[0].stMinMs);
	CheckEq("STmin=0xF9 立即发 CF", 2, s_canIfCalls);

	/* STmin = 0x7F：127 个 1 ms 拍 */
	Tst_StartFf(10u);
	Tst_InjFc(0x00u, 0x00u, 0x7Fu);
	CheckEq("STmin=0x7F 解析为 127ms", 127u, (uint32_t)s_chCtx[0].stMinMs);
	CheckEq("STmin=0x7F 倒计时 = 127", 127u, (uint32_t)s_chCtx[0].stMinTimer);
	CheckState("STmin=0x7F 进入 CF 间隔等待", CANTP_ST_TX_CF_GAP);
	for (i = 0; i < 126; i++)
	{
		CanTp_MainFunction_Fast();
	}
	CheckEq("STmin 未到（126 个 1ms 拍）不发 CF", 1, s_canIfCalls);
	CanTp_MainFunction_Fast();
	CheckEq("STmin=127 到期后发 CF", 2, s_canIfCalls);
	CheckEq("STmin 到期后倒计时清零", 0u, (uint32_t)s_chCtx[0].stMinTimer);

	/* STmin 保留值 0xFA..0xFF：当前也按 0（R1 待改） */
	Tst_StartFf(10u);
	Tst_InjFc(0x00u, 0x00u, 0xFFu);
	Check("R1 待改：STmin 保留值 0xFF 当前按 0 立即发 CF（ISO 要求按 0x7F）",
	      (0u == s_chCtx[0].stMinMs) && (2 == s_canIfCalls) &&
	      (CANTP_ST_TX_CF_CONFIRM == s_chCtx[0].state));

	/* BS = 2：发满一块回等 FC，再收下一个 FC */
	Tst_StartFf(24u);
	Tst_InjFc(0x00u, 2u, 0x00u);
	CheckEq("FC(CTS) BS=2 写入 bsCount", 2u, (uint32_t)s_chCtx[0].bsCount);
	CheckEq("BS=2 发第一帧 CF", 2, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=2 CF1 确认后发 CF2", 3, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckState("BS=2 发满一块后回等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("回等 FC 超时 = N_Bs(4)", 4u, (uint32_t)s_chCtx[0].timer);
	Tst_InjFc(0x00u, 2u, 0x00u);
	CheckEq("第二个 FC(CTS) 后发 CF3", 4, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=2 发送完成 → PduR TxConfirmation E_OK", (uint32_t)E_OK,
	        (uint32_t)s_txConfLast);
	CheckState("BS=2 发送完成后 IDLE", CANTP_ST_IDLE);

	/* 非法 FS：忽略，不清超时、不发帧 */
	Tst_StartFf(10u);
	timerBefore = s_chCtx[0].timer;
	Tst_InjFc(0x03u, 0x00u, 0x00u);
	CheckState("非法 FS(0x03) 被忽略仍等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("非法 FS 不清 N_Bs 定时器", (uint32_t)timerBefore,
	        (uint32_t)s_chCtx[0].timer);
	CheckEq("非法 FS 不调 CanIf", 1, s_canIfCalls);
	CheckEq("非法 FS 不回调 TxConfirmation", 0, s_txConfCalls);
	Tst_InjFc(0x0Fu, 0x00u, 0x00u);
	CheckState("非法 FS(0x0F) 被忽略仍等 FC", CANTP_ST_TX_WAIT_FC);

	/* CTS 清零 WAIT 计数 */
	Tst_StartFf(10u);
	Tst_InjFc(0x01u, 0x00u, 0x00u);
	Tst_InjFc(0x01u, 0x00u, 0x00u);
	CheckEq("两次 WAIT 后 wftCount = 2", 2u, (uint32_t)s_chCtx[0].wftCount);
	Tst_InjFc(0x00u, 0x00u, 0x00u);
	CheckEq("CTS 清零 WAIT 计数", 0u, (uint32_t)s_chCtx[0].wftCount);
	CheckState("CTS 后发 CF", CANTP_ST_TX_CF_CONFIRM);

	/* FC 帧长不足：忽略且不改定时 */
	Tst_StartFf(10u);
	timerBefore = s_chCtx[0].timer;
	Tst_RxFrame(fcTiny, 1u);
	CheckState("FC 帧长 1 被忽略仍等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("FC 帧长 1 不改 N_Bs 定时器", (uint32_t)timerBefore,
	        (uint32_t)s_chCtx[0].timer);
	Tst_RxFrame(fcShort, 2u);
	CheckState("FC 帧长 2 被忽略仍等 FC", CANTP_ST_TX_WAIT_FC);
	CheckEq("FC 帧长 2 不调 CanIf", 1, s_canIfCalls);

	/* 非 WAIT_FC 状态收到 FC：忽略 */
	Tst_Reset();
	s_detCount = 0;
	Tst_RxFrame(fcIdle, 3u);
	CheckEq("空闲收 FC 不调 CanIf", 0, s_canIfCalls);
	CheckEq("空闲收 FC 不回调 TxConfirmation", 0, s_txConfCalls);
	CheckEq("空闲收 FC 不报 DET", 0, s_detCount);
	CheckState("空闲收 FC 后仍 IDLE", CANTP_ST_IDLE);

	/* BS = 0：不限块，连续发完 */
	Tst_StartFf(24u);
	Tst_InjFc(0x00u, 0x00u, 0x00u);
	CheckEq("BS=0 不限块发 CF1", 2, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=0 续发 CF2", 3, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=0 续发 CF3", 4, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("BS=0 24 字节发送完成 E_OK", (uint32_t)E_OK, (uint32_t)s_txConfLast);
	CheckState("BS=0 发送完成后 IDLE", CANTP_ST_IDLE);
}

/** @brief M. 超时边界 / 忙重试 / 上层 BUSY 现状 */
static void Phase_TimeoutAndBackpressure(void)
{
	uint8_t ff10[TST_LL_DL] = { 0x10u, 0x0Au, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u };
	uint8_t ff18[TST_LL_DL] = { 0x10u, 0x12u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u };
	uint8_t cf1[TST_LL_DL] = { 0x21u, 0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u, 0xA7u };
	uint8_t sf[2] = { 0x55u, 0x66u };
	uint8_t payload[2] = { 0x66u, 0x77u };
	uint8_t sfFrame[3] = { 0x02u, 0xABu, 0xCDu };

	(void)printf("-- M. 超时边界 / 忙重试 / 上层 BUSY --\n");

	/* N_Cr = 0：超时被静默关闭 */
	Tst_Reset();
	s_chCfg[0].N_Cr = 0u;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckState("N_Cr=0 仍进入等 CF", CANTP_ST_RX_WAIT_CF);
	CheckEq("N_Cr=0 定时器为 0（被当作未启动）", 0u, (uint32_t)s_chCtx[0].timer);
	Tst_RunMain(5);
	CheckEq("R1 待改：N_Cr=0 接收永不超时（5 拍后无 RxIndication）", 0,
	        s_rxIndCalls);
	CheckState("R1 待改：N_Cr=0 5 拍后仍等 CF", CANTP_ST_RX_WAIT_CF);

	/* N_Bs = 0 */
	Tst_Reset();
	s_chCfg[0].N_Bs = 0u;
	Tst_FillSource(10u);
	(void)Tst_Transmit(s_txSource, 10u);
	Tst_TxConfirm(E_OK);
	CheckState("N_Bs=0 仍进入等 FC", CANTP_ST_TX_WAIT_FC);
	Tst_RunMain(5);
	CheckEq("R1 待改：N_Bs=0 发送永不超时（5 拍后无 TxConfirmation）", 0,
	        s_txConfCalls);
	CheckState("R1 待改：N_Bs=0 5 拍后仍等 FC", CANTP_ST_TX_WAIT_FC);

	/* N_As = 0 */
	Tst_Reset();
	s_chCfg[0].N_As = 0u;
	(void)Tst_Transmit(sf, 2u);
	Tst_RunMain(5);
	CheckEq("R1 待改：N_As=0 发送确认永不超时（5 拍后无 TxConfirmation）", 0,
	        s_txConfCalls);
	CheckState("R1 待改：N_As=0 5 拍后仍等确认", CANTP_ST_TX_SF_CONFIRM);

	/* CF 忙重试：缓存帧、不重复取数、不推进 SN/偏移 */
	Tst_Reset();
	Tst_FillSource(18u);
	(void)Tst_Transmit(s_txSource, 18u);
	Tst_TxConfirm(E_OK);
	CheckEq("CF 忙重试前取数 1 次（FF）", 1, s_copyTxCalls);
	s_canIfRet = CAN_BUSY;
	Tst_InjFc(0x00u, 0x00u, 0x00u);
	CheckState("CF 遇 CanIf 忙 → TX_RETRY", CANTP_ST_TX_RETRY);
	CheckEq("CF 忙重试：取数 2 次（CF 只取一次）", 2, s_copyTxCalls);
	CheckEq("CF 忙重试：CanIf 调用 2 次", 2, s_canIfCalls);
	CheckEq("CF 忙重试：txCached=1", 1u, (uint32_t)s_chCtx[0].txCached);
	CheckEq("CF 忙重试：SN 未推进", 1u, (uint32_t)s_chCtx[0].sn);
	CheckEq("CF 忙重试：txOffset 未推进", 6u, (uint32_t)s_chCtx[0].txOffset);
	CheckEq("CF 忙重试：N_As 计时", 3u, (uint32_t)s_chCtx[0].timer);

	s_canIfRet = E_OK;
	CanTp_MainFunction_Fast();
	CheckEq("CF 重发不再向上取数", 2, s_copyTxCalls);
	CheckEq("CF 重发 CanIf 调用 3 次", 3, s_canIfCalls);
	CheckEq("CF 重发 PCI SN=1", 0x21u, s_canIfLastData[0]);
	Check("CF 重发携带源数据第 6~12 字节", (0x16u == s_canIfLastData[1]) &&
	      (0x17u == s_canIfLastData[2]) && (0x1Cu == s_canIfLastData[7]));
	CheckState("CF 重发成功 → 等确认", CANTP_ST_TX_CF_CONFIRM);
	CheckEq("CF 重发成功 SN 推进到 2", 2u, (uint32_t)s_chCtx[0].sn);
	CheckEq("CF 重发成功 txOffset=13", 13u, (uint32_t)s_chCtx[0].txOffset);
	Tst_TxConfirm(E_OK);
	CheckEq("CF1 确认后发 CF2", 4, s_canIfCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("18 字节发送完成 E_OK", (uint32_t)E_OK, (uint32_t)s_txConfLast);
	CheckState("CF 忙重试场景发送完成后 IDLE", CANTP_ST_IDLE);

	/* 上层未取走（StartOfReception BUSY）时再来 SF：静默丢弃 */
	Tst_Reset();
	s_startRet = BUFREQ_E_BUSY;
	Tst_RxFrame(sfFrame, 3u);
	CheckEq("SF 遇上层 BUSY：StartOfReception 一次", 1, s_startCalls);
	CheckEq("SF 遇上层 BUSY：不调 CopyRxData", 0, s_copyRxCalls);
	CheckEq("SF 遇上层 BUSY：不发 RxIndication", 0, s_rxIndCalls);
	CheckState("SF 遇上层 BUSY 后仍 IDLE", CANTP_ST_IDLE);
	CheckEq("SF 遇上层 BUSY 不报 DET", 0, s_detCount);
	s_startRet = BUFREQ_OK;
	Tst_RxFrame(sfFrame, 3u);
	CheckEq("上层恢复后 SF 正常交付", 1, s_rxIndCalls);
	CheckEq("上层恢复后 RxIndication E_OK", (uint32_t)E_OK,
	        (uint32_t)s_rxIndLast);

	/* FF 遇 StartOfReception BUSY：当前回 OVFLW（R1 待改） */
	Tst_Reset();
	s_startRet = BUFREQ_E_BUSY;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckEq("R1 待改：FF 遇上层 BUSY 当前回 FC OVFLW", 0x32u,
	        s_canIfLastData[0]);
	CheckEq("FF 遇上层 BUSY 不发 RxIndication", 0, s_rxIndCalls);
	CheckState("FF 遇上层 BUSY 后复位", CANTP_ST_IDLE);
	CheckEq("FF 遇上层 BUSY 不报 DET", 0, s_detCount);

	/* 上层 OVFL：同样回 OVFLW */
	Tst_Reset();
	s_startRet = BUFREQ_E_OVFL;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckEq("上层 OVFL 也回 FC OVFLW", 0x32u, s_canIfLastData[0]);
	CheckState("上层 OVFL 后复位", CANTP_ST_IDLE);
	s_startRet = BUFREQ_OK;

	/* FC 发送失败（驱动忙）：主函数重试，不重复申请接收缓冲 */
	Tst_Reset();
	s_canIfRet = CAN_BUSY;
	Tst_RxFrame(ff10, (PduLengthType)TST_LL_DL);
	CheckState("FC 发送失败仍进入等 CF", CANTP_ST_RX_WAIT_CF);
	CheckEq("FC 发送失败置 fcRetry=1", 1u, (uint32_t)s_chCtx[0].fcRetry);
	CheckEq("FC 发送失败 fcPending=0", 0u, (uint32_t)s_chCtx[0].fcPending);
	CheckEq("FC 发送失败 CanIf 调用 1 次", 1, s_canIfCalls);
	s_canIfRet = E_OK;
	Tst_RunMain(1);
	CheckEq("主函数重发 FC", 2, s_canIfCalls);
	CheckEq("重发成功 fcRetry=0", 0u, (uint32_t)s_chCtx[0].fcRetry);
	CheckEq("重发成功 fcPending=1", 1u, (uint32_t)s_chCtx[0].fcPending);
	CheckEq("FC 重发不重复申请缓冲", 1, s_startCalls);
	Tst_TxConfirm(E_OK);
	CheckEq("FC 确认后 fcPending=0", 0u, (uint32_t)s_chCtx[0].fcPending);
	CheckState("FC 确认后仍等 CF", CANTP_ST_RX_WAIT_CF);

	/* 每收一帧 CF，N_Cr 重新计时 */
	Tst_Reset();
	Tst_RxFrame(ff18, (PduLengthType)TST_LL_DL);
	Tst_TxConfirm(E_OK);
	CheckEq("FF 后 N_Cr=5", 5u, (uint32_t)s_chCtx[0].timer);
	Tst_RunMain(3);
	CheckEq("3 拍后 N_Cr=2", 2u, (uint32_t)s_chCtx[0].timer);
	Tst_RxFrame(cf1, (PduLengthType)TST_LL_DL);
	CheckEq("收到 CF 后 N_Cr 重装 5", 5u, (uint32_t)s_chCtx[0].timer);
	Tst_RunMain(3);
	CheckEq("重装后 3 拍不超时", 0, s_rxIndCalls);
	Tst_RunMain(2);
	CheckEq("重装后到期 → RxIndication E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_rxIndLast);
	CheckState("N_Cr 超时后复位", CANTP_ST_IDLE);

	/* 忙重试期间 N_As 到期：中止 */
	Tst_Reset();
	s_canIfRet = CAN_BUSY;
	(void)Tst_Transmit(payload, 2u);
	CheckState("SF 忙进入 TX_RETRY", CANTP_ST_TX_RETRY);
	Tst_RunMain(2);
	CheckEq("忙重试 N_As 未到（2 拍）不中止", 0, s_txConfCalls);
	Tst_RunMain(1);
	CheckEq("忙重试 N_As 到期 → TxConfirmation E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_txConfLast);
	CheckState("忙重试超时后复位", CANTP_ST_IDLE);

	/* CopyTxData 返 BUSY：当前直接中止（R1 待改） */
	Tst_Reset();
	s_copyTxRet = BUFREQ_E_BUSY;
	CheckEq("R1 待改：CopyTxData 返 BUSY 当前 Transmit 直接 E_NOT_OK",
	        (uint32_t)E_NOT_OK, (uint32_t)Tst_Transmit(payload, 2u));
	CheckEq("R1 待改：CopyTxData BUSY 当前直接回调 TxConfirmation E_NOT_OK",
	        (uint32_t)E_NOT_OK, (uint32_t)s_txConfLast);
	CheckState("CopyTxData BUSY 后复位", CANTP_ST_IDLE);
	s_copyTxRet = BUFREQ_OK;

	/* 空闲收到失败发送确认：仍回调 PduR（R1 待改） */
	Tst_Reset();
	Tst_TxConfirm(E_NOT_OK);
	CheckEq("R1 待改：空闲收到失败确认仍回调 PduR E_NOT_OK", 1, s_txConfCalls);
	CheckEq("空闲失败确认回调结果 E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)s_txConfLast);
	CheckState("空闲失败确认后仍 IDLE", CANTP_ST_IDLE);
}

/** @brief N. DET / 非法通道 / 空指针补充 */
static void Phase_DetExtras(void)
{
	PduInfoType info;
	uint8_t dummy = 0u;
	uint8_t sfPad[TST_LL_DL] = { 0x03u, 0xAAu, 0xBBu, 0xCCu, 0u, 0u, 0u, 0u };
	uint8_t weird[TST_LL_DL] = { 0x55u, 0x01u, 0x02u, 0x03u, 0u, 0u, 0u, 0u };

	(void)printf("-- N. DET / 非法通道 / 空指针补充 --\n");

	/* GetVersionInfo 空指针 */
	Tst_Reset();
	s_detCount = 0;
	CanTp_GetVersionInfo(NULL);
	CheckDet("GetVersionInfo(NULL) 上报 CANTP_E_PARAM_POINTER（api=0x03）", 0x03u,
	         CANTP_E_PARAM_POINTER);

	/* RxIndication 数据指针空 */
	Tst_Reset();
	info.SduDataPtr = NULL;
	info.SduLength = 1u;
	info.MetaDataPtr = NULL;
	s_detCount = 0;
	CanTp_RxIndication((PduIdType)TST_CH, &info);
	CheckDet("RxIndication 数据指针空上报 CANTP_E_PARAM_POINTER（api=0x04）", 0x04u,
	         CANTP_E_PARAM_POINTER);

	/* RxIndication 长度为 0 */
	Tst_Reset();
	info.SduDataPtr = &dummy;
	info.SduLength = 0u;
	info.MetaDataPtr = NULL;
	s_detCount = 0;
	CanTp_RxIndication((PduIdType)TST_CH, &info);
	CheckDet("RxIndication 长度 0 上报 CANTP_E_PARAM_POINTER（api=0x04）", 0x04u,
	         CANTP_E_PARAM_POINTER);

	/* Transmit 数据指针空 */
	Tst_Reset();
	info.SduDataPtr = NULL;
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;
	s_detCount = 0;
	CheckEq("Transmit 数据指针空 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanTp_Transmit((PduIdType)TST_CH, &info));
	CheckDet("Transmit 数据指针空上报 CANTP_E_PARAM_POINTER（api=0x02）", 0x02u,
	         CANTP_E_PARAM_POINTER);

	/* 非法通道 + 有效指针 */
	Tst_Reset();
	info.SduDataPtr = sfPad;
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;
	s_detCount = 0;
	CheckEq("非法通道 Transmit（有效指针）→ E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)CanTp_Transmit((PduIdType)TST_CH_INVALID, &info));
	CheckDet("非法通道 Transmit 上报 CANTP_E_INVALID_TX_ID（api=0x02）", 0x02u,
	         CANTP_E_INVALID_TX_ID);

	/* 合法入口不报 DET */
	Tst_Reset();
	s_detCount = 0;
	CanTp_InitChannel((uint8_t)TST_CH);
	CanTp_MainFunction_Channel((uint8_t)TST_CH);
	CanTp_MainFunction_ChannelFast((uint8_t)TST_CH);
	CheckEq("合法 InitChannel/MainFunction 不报 DET", 0, s_detCount);

	/* 未知 PCI 类型（0x50）：忽略 */
	Tst_Reset();
	s_detCount = 0;
	Tst_RxFrame(weird, (PduLengthType)TST_LL_DL);
	CheckEq("未知 PCI(0x50) 不调 StartOfReception", 0, s_startCalls);
	CheckEq("未知 PCI(0x50) 不报 DET", 0, s_detCount);
	CheckState("未知 PCI(0x50) 后仍 IDLE", CANTP_ST_IDLE);

	/* 空闲状态收到成功发送确认：忽略 */
	Tst_Reset();
	Tst_TxConfirm(E_OK);
	CheckEq("空闲收到成功发送确认被忽略", 0, s_txConfCalls);
	CheckState("空闲成功确认后仍 IDLE", CANTP_ST_IDLE);
}

int main(void)
{
	(void)printf("== like_as host test: CanTp (real CanTp.c, PduR/CanIf stubs) ==\n");

	Phase_UninitAndInit();
	Phase_SfTx();
	Phase_SfTxBusyRetry();
	Phase_SfRx();
	Phase_FfCfRx();
	Phase_TxFf();
	Phase_ApiErrors();
	Phase_LengthBoundaries();
	Phase_PaddingAndFunctional();
	Phase_FlowControlEdge();
	Phase_TimeoutAndBackpressure();
	Phase_DetExtras();

	(void)printf("-- cantp: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
