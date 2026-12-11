/**
 * @file    test_com_pack.c
 * @brief   Host 用例：真编译 Com.c，合成小配置钉住打包/超时/更新位/组门控边界
 *
 * @details @section COMPACK_WHY 为什么编真 Com 而不是用 com_stub
 *          业务用例（test_bcm 等）用 `com_stub.c` 只验业务语义，不验打包。
 *          本用例把**目标板上同一份 `Com.c`** 编进 Host，测试自己提供一张
 *          合成配置（小、覆盖边界），从而在没有总线/CanIf 的条件下断言
 *          "帧缓冲里到底写了哪些位"：
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | 小端 8/12/16/32 位打包/解包、位偏移与跨字节（m10 TX_COUNTER/TX_FLAG/TX_LEVEL 原样） |
 *          | B | 大端 16@23（m10 RX_TEMP）、16@7、12@1 跨字节 |
 *          | C | SINT8/SINT16/SINT32 符号扩展；UINT8N memcpy 路径 |
 *          | D | 更新位一次性语义：未置位 E_NOT_OK、置位读后清零、TX 成功清位、失败保留 + Fast 重试 |
 *          | E | 首超时 FirstTimeout→Timeout、REPLACE/SUBSTITUTE 动作、RxIndication 重置为 Timeout |
 *          | F | I-PDU 组 Start/Stop 门控、Start(TRUE) 用初值重刷、DM 启停 |
 *          | G | Com_TriggerIPDUSend 定时器重装/失败吞成 E_OK、未用 API 返回码、PduR 回调 |
 *
 *          @note 配置由本文件给出（不编 Com_Cfg.c），但 **Com.c、Com_Priv.h、
 *          Com_Cfg.h 的 `COM_USE_*` 宏与目标板完全一致**（含
 *          `COM_USE_MAIN_FAST`），所以结构体字段布局、更新位/Fast 重试分支
 *          都是真代码路径。PduR 用本地 stub 记录 SduDataPtr/SduLength 以断言
 *          "发出去的是什么"。
 *
 *          @warning 本用例不证明总线上时序/抖动，也不覆盖 m10/m23 之外的真实
 *          通信矩阵位布局；真实矩阵位序仍以台架（m10/m23）为准。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-10 | binbina | 首版：P6b-2 Com 深度边界 Host 用例 |
 */

#include <stdio.h>
#include <string.h>

#include "Com.h"
#include "Com_Cfg.h"   /* COM_USE_*：结构体布局必须与 Com.c 一致 */
#include "Com_Priv.h"
#include "PduR_Com.h"
#include "Det.h"

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

/**
 * @brief 一条断言
 * @param[in] name 描述
 * @param[in] cond 条件
 */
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

/**
 * @brief 带期望/实际值的断言（失败时打印具体数值）
 */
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

/**
 * @brief 带两个期望/实际值的断言
 */
static void CheckEq2(const char *name, uint32_t e0, uint32_t a0, uint32_t e1, uint32_t a1)
{
	if ((e0 == a0) && (e1 == a1))
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（expect=[0x%02X,0x%02X] actual=[0x%02X,0x%02X]）\n",
		             name, (unsigned)e0, (unsigned)e1, (unsigned)a0, (unsigned)a1);
	}
}

/* ============================ [ PduR / DET stub ] ============================ */

static int s_pduCalls;              /**< PduR_ComTransmit 调用次数 */
static PduIdType s_pduLastId;       /**< 最近一次 TxPduId（PduR 路径号） */
static PduLengthType s_pduLastLen;  /**< 最近一次 SduLength */
static uint8_t s_pduLastData[64];   /**< 最近一次 SduDataPtr 内容快照 */
static Std_ReturnType s_pduRet;     /**< 下一次 PduR_ComTransmit 返回值 */

/** @brief PduR stub：记录调用并返回可控结果 */
Std_ReturnType PduR_ComTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	s_pduCalls++;
	s_pduLastId = txPduId;
	s_pduLastLen = pduInfoPtr->SduLength;
	(void)memset(s_pduLastData, 0, sizeof(s_pduLastData));
	if (pduInfoPtr->SduLength < (PduLengthType)sizeof(s_pduLastData))
	{
		(void)memcpy(s_pduLastData, pduInfoPtr->SduDataPtr,
		             (size_t)pduInfoPtr->SduLength);
	}
	return s_pduRet;
}

static int s_detCount;          /**< Det_ReportError 次数 */
static uint16_t s_detModule;    /**< 最近一次模块 ID */
static uint8_t s_detApi;        /**< 最近一次 API ID */
static uint8_t s_detError;      /**< 最近一次错误码 */

/** @brief Det stub：本用例不编 Det.c，只记录参数 */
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

/* ============================ [ 合成配置：信号 id ] ============================ */

enum
{
	TST_SIG_TX_COUNTER = 0,   /**< 8@0   little  （m10 TX_COUNTER） */
	TST_SIG_TX_FLAG,          /**< 1@9   little  （m10 TX_FLAG） */
	TST_SIG_TX_LEVEL,         /**< 12@16 little  （m10 TX_LEVEL） */
	TST_SIG_TX_LE16_AT4,      /**< 16@36 little  跨字节非对齐 */
	TST_SIG_TX_SINT16,        /**< 16@56 little  SINT16 */
	TST_SIG_TX_LE32,          /**< 32@72 little  32 位 */
	TST_SIG_TX_SINT8,         /**< 8@104 little  SINT8 */
	TST_SIG_TX_BE16,          /**< 16@119 big    （m10 RX_TEMP 同构）带更新位 */
	TST_SIG_TX_SINT32,        /**< 32@128 little SINT32 */
	TST_SIG_TX_U8_21,         /**< 8@168 little */
	TST_SIG_TX_BE8,           /**< 8@183 big     字节对齐大端 */
	TST_SIG_RX_LE12,          /**< 12@4  little  超时动作为 REPLACE */
	TST_SIG_RX_BE16,          /**< 16@23 big     超时动作为 SUBSTITUTE（m10 RX_TEMP） */
	TST_SIG_RX_SINT8,         /**< 8@32  little  SINT8 */
	TST_SIG_RX_SINT16,        /**< 16@40 little  SINT16 */
	TST_SIG_RX_U8,            /**< 8@56  little */
	TST_SIG_TRIG,             /**< 8@0   little  组 1 触发发送用 */
	TST_SIG_GRP,              /**< 8@0   little  组 1 接收门控用 */
	TST_SIG_TXUPD,            /**< 8@0   little  更新位 TX（成功清位/失败重试） */
	TST_SIG_RXUPD,            /**< 8@0   little  更新位 RX（一次性语义） */
	TST_SIG_BE16_AT7,         /**< 16@7  big      大端跨字节边界 */
	TST_SIG_BE12_AT1,         /**< 12@17 big      大端跨字节非对齐 */
	TST_SIG_LE12_AT4,         /**< 12@44 little   小端跨字节非对齐 */
	TST_SIG_TX_U8N,           /**< 8@184 UINT8N  memcpy 路径 */
	TST_SIG_NUM
};

/* ============================ [ 合成配置：I-PDU id ] ============================ */

enum
{
	TST_IPDU_TX0 = 0,   /**< 组 0：打包/解包主帧（24 字节） */
	TST_IPDU_RX1,       /**< 组 0：超时动作主帧（8 字节） */
	TST_IPDU_TRIG,      /**< 组 1：触发发送帧 */
	TST_IPDU_GRP,       /**< 组 1：组门控接收帧 */
	TST_IPDU_TXUPD,     /**< 组 2：更新位 TX 帧 */
	TST_IPDU_RXUPD,     /**< 组 2：更新位 RX 帧 */
	TST_IPDU_BE,        /**< 组 3：大端跨字节边界帧 */
	TST_IPDU_NUM
};

/* ============================ [ 合成配置：数据 ] ============================ */

static uint8_t s_txBuf[24];       /**< TST_IPDU_TX0 帧缓冲 */
static uint8_t s_rxBuf[8];        /**< TST_IPDU_RX1 帧缓冲 */
static uint8_t s_trigBuf[8];      /**< TST_IPDU_TRIG 帧缓冲 */
static uint8_t s_grpBuf[8];       /**< TST_IPDU_GRP 帧缓冲 */
static uint8_t s_updBuf[8];       /**< TST_IPDU_TXUPD 帧缓冲 */
static uint8_t s_rxUdBuf[8];      /**< TST_IPDU_RXUPD 帧缓冲 */
static uint8_t s_beBuf[8];        /**< TST_IPDU_BE 帧缓冲 */

static const uint8_t  s_initTxCounter = 0x00u;
static const uint8_t  s_initTxFlag    = 0x01u;
static const uint16_t s_initTxLevel   = 0x0ABCu;   /* 2748，m10 初值 */
static const uint16_t s_initTxLe16At4 = 0xABCDu;
static const int16_t  s_initTxSint16  = -2;
static const uint32_t s_initTxLe32    = 0xDEADBEEFu;
static const int8_t   s_initTxSint8   = -10;
static const uint16_t s_initTxBe16    = 0x1234u;
static const int32_t  s_initTxSint32  = -4;
static const uint8_t  s_initTxU8_21   = 0x5Au;
static const uint8_t  s_initTxBe8     = 0xA5u;
static const uint8_t  s_initTxU8N[1]  = { 0x3Cu };

static const uint16_t s_initRxLe12    = 0x0BADu;   /* REPLACE 用初值 */
static const uint16_t s_initRxBe16    = 0x0123u;   /* m10 RX_TEMP 初值 */
static const int8_t   s_initRxSint8   = -1;
static const int16_t  s_initRxSint16  = -2;
static const uint8_t  s_initRxU8      = 0xA5u;
static const uint8_t  s_initTrig      = 0x00u;
static const uint8_t  s_initGrp       = 0x00u;
static const uint8_t  s_initTxUpd     = 0x00u;
static const uint8_t  s_initRxUpd     = 0x00u;
static const uint16_t s_initBe16At7   = 0x1111u;
static const uint16_t s_initBe12At1   = 0x0222u;
static const uint16_t s_initLe12At4   = 0x0333u;

/** @brief RX_BE16 超时 SUBSTITUTE 值（与初值 0x0123 区分开） */
static const uint16_t s_substRxBe16 = 0x0EE0u;

/* 运行上下文（Com.c 会读写 timer / bTxRetry） */
static Com_SignalRxContextType s_rxLe12Ctx;
static Com_SignalRxContextType s_rxBe16Ctx;
static Com_IPduRxContextType   s_rx1Ctx;
static Com_IPduRxContextType   s_grpCtx;
static Com_IPduRxContextType   s_rxUdCtx;
static Com_IPduTxContextType   s_tx0Ctx;
static Com_IPduTxContextType   s_trigCtx;
static Com_IPduTxContextType   s_txUpdCtx;
static Com_IPduTxContextType   s_beCtx;

/* 信号级接收配置（仅两个信号有超时动作，其余为 NULL） */
static const Com_SignalRxConfigType s_rxLe12Cfg =
{
	.context                = &s_rxLe12Ctx,
	.TimeoutSubstitutionValue = NULL,
	.FirstTimeout           = 2u,
	.Timeout                = 4u,
	.DataInvalidAction      = COM_ACTION_NONE,
	.RxDataTimeoutAction    = COM_ACTION_REPLACE,
};

static const Com_SignalRxConfigType s_rxBe16Cfg =
{
	.context                = &s_rxBe16Ctx,
	.TimeoutSubstitutionValue = (const uint8_t *)&s_substRxBe16,
	.FirstTimeout           = 0u,          /* 0 → 首次就用 Timeout */
	.Timeout                = 6u,
	.DataInvalidAction      = COM_ACTION_NONE,
	.RxDataTimeoutAction    = COM_ACTION_SUBSTITUTE,
};

/* IPDU 级收发配置 */
static const Com_IPduRxConfigType s_rx1Cfg =
{
	.context      = &s_rx1Ctx,
	.FirstTimeout = 3u,
	.Timeout      = 5u,
};

static const Com_IPduRxConfigType s_grpCfg =
{
	.context      = &s_grpCtx,
	.FirstTimeout = 0u,
	.Timeout      = 2u,
};

static const Com_IPduRxConfigType s_rxUdCfg =
{
	.context      = &s_rxUdCtx,
	.FirstTimeout = 0u,
	.Timeout      = 10u,
};

static const Com_IPduTxConfigType s_tx0Cfg =
{
	.context   = &s_tx0Ctx,
	.FirstTime = 2u,
	.CycleTime = 5u,
	.TxPduId   = 0x10u,
};

static const Com_IPduTxConfigType s_trigCfg =
{
	.context   = &s_trigCtx,
	.FirstTime = 1u,
	.CycleTime = 3u,
	.TxPduId   = 0x12u,
};

static const Com_IPduTxConfigType s_txUpdCfg =
{
	.context   = &s_txUpdCtx,
	.FirstTime = 1u,
	.CycleTime = 4u,
	.TxPduId   = 0x14u,
};

static const Com_IPduTxConfigType s_beCfg =
{
	.context   = &s_beCtx,
	.FirstTime = 1u,
	.CycleTime = 7u,
	.TxPduId   = 0x16u,
};

/* 信号表：下标 = TST_SIG_*。ptr 指向帧内起始字节（与生成器一致），
 * BitPosition = start & 7（大端也按此约定，见 Com_Cfg.c 的 RX_TEMP）。 */
static const Com_SignalConfigType s_signals[TST_SIG_NUM] =
{
	[TST_SIG_TX_COUNTER] = {
		.ptr = s_txBuf, .initPtr = &s_initTxCounter,
		.HandleId = TST_SIG_TX_COUNTER, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_FLAG] = {
		.ptr = &s_txBuf[1], .initPtr = &s_initTxFlag,
		.HandleId = TST_SIG_TX_FLAG, .PduId = TST_IPDU_TX0,
		.BitPosition = 1u, .BitSize = 1u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_LEVEL] = {
		.ptr = &s_txBuf[2], .initPtr = &s_initTxLevel,
		.HandleId = TST_SIG_TX_LEVEL, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 12u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_LE16_AT4] = {
		.ptr = &s_txBuf[4], .initPtr = &s_initTxLe16At4,
		.HandleId = TST_SIG_TX_LE16_AT4, .PduId = TST_IPDU_TX0,
		.BitPosition = 4u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_SINT16] = {
		.ptr = &s_txBuf[7], .initPtr = &s_initTxSint16,
		.HandleId = TST_SIG_TX_SINT16, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_SINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_LE32] = {
		.ptr = &s_txBuf[9], .initPtr = &s_initTxLe32,
		.HandleId = TST_SIG_TX_LE32, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 32u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT32, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_SINT8] = {
		.ptr = &s_txBuf[13], .initPtr = &s_initTxSint8,
		.HandleId = TST_SIG_TX_SINT8, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_SINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_BE16] = {
		.ptr = &s_txBuf[14], .initPtr = &s_initTxBe16,
		.HandleId = TST_SIG_TX_BE16, .PduId = TST_IPDU_TX0,
		.BitPosition = 7u, .BitSize = 16u, .UpdateBit = 48u,
		.type = COM_UINT16, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_SINT32] = {
		.ptr = &s_txBuf[16], .initPtr = &s_initTxSint32,
		.HandleId = TST_SIG_TX_SINT32, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 32u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_SINT32, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_U8_21] = {
		.ptr = &s_txBuf[21], .initPtr = &s_initTxU8_21,
		.HandleId = TST_SIG_TX_U8_21, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_BE8] = {
		.ptr = &s_txBuf[22], .initPtr = &s_initTxBe8,
		.HandleId = TST_SIG_TX_BE8, .PduId = TST_IPDU_TX0,
		.BitPosition = 7u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RX_LE12] = {
		.ptr = s_rxBuf, .initPtr = &s_initRxLe12,
		.rxConfig = &s_rxLe12Cfg,
		.HandleId = TST_SIG_RX_LE12, .PduId = TST_IPDU_RX1,
		.BitPosition = 4u, .BitSize = 12u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RX_BE16] = {
		.ptr = &s_rxBuf[2], .initPtr = &s_initRxBe16,
		.rxConfig = &s_rxBe16Cfg,
		.HandleId = TST_SIG_RX_BE16, .PduId = TST_IPDU_RX1,
		.BitPosition = 7u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RX_SINT8] = {
		.ptr = &s_rxBuf[4], .initPtr = &s_initRxSint8,
		.HandleId = TST_SIG_RX_SINT8, .PduId = TST_IPDU_RX1,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_SINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RX_SINT16] = {
		.ptr = &s_rxBuf[5], .initPtr = &s_initRxSint16,
		.HandleId = TST_SIG_RX_SINT16, .PduId = TST_IPDU_RX1,
		.BitPosition = 0u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_SINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RX_U8] = {
		.ptr = &s_rxBuf[7], .initPtr = &s_initRxU8,
		.HandleId = TST_SIG_RX_U8, .PduId = TST_IPDU_RX1,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TRIG] = {
		.ptr = s_trigBuf, .initPtr = &s_initTrig,
		.HandleId = TST_SIG_TRIG, .PduId = TST_IPDU_TRIG,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_GRP] = {
		.ptr = s_grpBuf, .initPtr = &s_initGrp,
		.HandleId = TST_SIG_GRP, .PduId = TST_IPDU_GRP,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TXUPD] = {
		.ptr = s_updBuf, .initPtr = &s_initTxUpd,
		.HandleId = TST_SIG_TXUPD, .PduId = TST_IPDU_TXUPD,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = 15u,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_RXUPD] = {
		.ptr = s_rxUdBuf, .initPtr = &s_initRxUpd,
		.HandleId = TST_SIG_RXUPD, .PduId = TST_IPDU_RXUPD,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = 8u,
		.type = COM_UINT8, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_BE16_AT7] = {
		.ptr = &s_beBuf[0], .initPtr = &s_initBe16At7,
		.HandleId = TST_SIG_BE16_AT7, .PduId = TST_IPDU_BE,
		.BitPosition = 7u, .BitSize = 16u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_BE12_AT1] = {
		.ptr = &s_beBuf[2], .initPtr = &s_initBe12At1,
		.HandleId = TST_SIG_BE12_AT1, .PduId = TST_IPDU_BE,
		.BitPosition = 1u, .BitSize = 12u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_BIG_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_LE12_AT4] = {
		.ptr = &s_beBuf[5], .initPtr = &s_initLe12At4,
		.HandleId = TST_SIG_LE12_AT4, .PduId = TST_IPDU_BE,
		.BitPosition = 4u, .BitSize = 12u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT16, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
	[TST_SIG_TX_U8N] = {
		.ptr = &s_txBuf[23], .initPtr = s_initTxU8N,
		.HandleId = TST_SIG_TX_U8N, .PduId = TST_IPDU_TX0,
		.BitPosition = 0u, .BitSize = 8u, .UpdateBit = COM_UPDATE_BIT_NOT_USED,
		.type = COM_UINT8N, .Endianness = COM_LITTLE_ENDIAN, .isGroupSignal = FALSE,
	},
};

/* I-PDU 信号指针表（Com_Priv.h 的类型是 `const Com_SignalConfigType **`） */
static const Com_SignalConfigType *s_tx0Signals[] = {
	&s_signals[TST_SIG_TX_COUNTER], &s_signals[TST_SIG_TX_FLAG],
	&s_signals[TST_SIG_TX_LEVEL],   &s_signals[TST_SIG_TX_LE16_AT4],
	&s_signals[TST_SIG_TX_SINT16],  &s_signals[TST_SIG_TX_LE32],
	&s_signals[TST_SIG_TX_SINT8],   &s_signals[TST_SIG_TX_BE16],
	&s_signals[TST_SIG_TX_SINT32],  &s_signals[TST_SIG_TX_U8_21],
	&s_signals[TST_SIG_TX_BE8],     &s_signals[TST_SIG_TX_U8N],
};

static const Com_SignalConfigType *s_rx1Signals[] = {
	&s_signals[TST_SIG_RX_LE12], &s_signals[TST_SIG_RX_BE16],
	&s_signals[TST_SIG_RX_SINT8], &s_signals[TST_SIG_RX_SINT16],
	&s_signals[TST_SIG_RX_U8],
};

static const Com_SignalConfigType *s_trigSignals[] = { &s_signals[TST_SIG_TRIG] };
static const Com_SignalConfigType *s_grpSignals[] = { &s_signals[TST_SIG_GRP] };
static const Com_SignalConfigType *s_txUpdSignals[] = { &s_signals[TST_SIG_TXUPD] };
static const Com_SignalConfigType *s_rxUpdSignals[] = { &s_signals[TST_SIG_RXUPD] };

static const Com_SignalConfigType *s_beSignals[] = {
	&s_signals[TST_SIG_BE16_AT7], &s_signals[TST_SIG_BE12_AT1],
	&s_signals[TST_SIG_LE12_AT4],
};

/* I-PDU 总表（组号 = 位图位号：0/1/2/3） */
static const Com_IPduConfigType s_ipdus[TST_IPDU_NUM] =
{
	[TST_IPDU_TX0] = {
		.ptr = s_txBuf, .signals = s_tx0Signals, .txConfig = &s_tx0Cfg,
		.GroupRefMask = 0x1u, .length = (Com_DataLengthType)sizeof(s_txBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_tx0Signals),
	},
	[TST_IPDU_RX1] = {
		.ptr = s_rxBuf, .signals = s_rx1Signals, .rxConfig = &s_rx1Cfg,
		.GroupRefMask = 0x1u, .length = (Com_DataLengthType)sizeof(s_rxBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_rx1Signals),
	},
	[TST_IPDU_TRIG] = {
		.ptr = s_trigBuf, .signals = s_trigSignals, .txConfig = &s_trigCfg,
		.GroupRefMask = 0x2u, .length = (Com_DataLengthType)sizeof(s_trigBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_trigSignals),
	},
	[TST_IPDU_GRP] = {
		.ptr = s_grpBuf, .signals = s_grpSignals, .rxConfig = &s_grpCfg,
		.GroupRefMask = 0x2u, .length = (Com_DataLengthType)sizeof(s_grpBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_grpSignals),
	},
	[TST_IPDU_TXUPD] = {
		.ptr = s_updBuf, .signals = s_txUpdSignals, .txConfig = &s_txUpdCfg,
		.GroupRefMask = 0x4u, .length = (Com_DataLengthType)sizeof(s_updBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_txUpdSignals),
	},
	[TST_IPDU_RXUPD] = {
		.ptr = s_rxUdBuf, .signals = s_rxUpdSignals, .rxConfig = &s_rxUdCfg,
		.GroupRefMask = 0x4u, .length = (Com_DataLengthType)sizeof(s_rxUdBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_rxUpdSignals),
	},
	[TST_IPDU_BE] = {
		.ptr = s_beBuf, .signals = s_beSignals, .txConfig = &s_beCfg,
		.GroupRefMask = 0x8u, .length = (Com_DataLengthType)sizeof(s_beBuf),
		.numOfSignals = (uint8_t)ARRAY_SIZE(s_beSignals),
	},
};

/* 全局运行上下文 */
static Com_GlobalContextType s_comContext;

/* 用强符号覆盖 Com_Cfg.c 的配置：本用例不编 Com_Cfg.c */
const Com_ConfigType Com_Config =
{
	.IPduConfigs  = s_ipdus,
	.SignalConfigs = s_signals,
	.context      = &s_comContext,
	.numOfIPdus   = (uint16_t)ARRAY_SIZE(s_ipdus),
	.numOfSignals = (uint16_t)TST_SIG_NUM,
	.numOfGroups  = 4u,
};

/* ============================ [ 用例辅助 ] ============================ */

/** @brief 清空帧缓冲与 stub 计数（不改配置/上下文） */
static void ResetFrames(void)
{
	(void)memset(s_txBuf, 0, sizeof(s_txBuf));
	(void)memset(s_rxBuf, 0, sizeof(s_rxBuf));
	(void)memset(s_trigBuf, 0, sizeof(s_trigBuf));
	(void)memset(s_grpBuf, 0, sizeof(s_grpBuf));
	(void)memset(s_updBuf, 0, sizeof(s_updBuf));
	(void)memset(s_rxUdBuf, 0, sizeof(s_rxUdBuf));
	(void)memset(s_beBuf, 0, sizeof(s_beBuf));
	s_pduCalls = 0;
	s_pduLastId = 0u;
	s_pduLastLen = 0u;
	(void)memset(s_pduLastData, 0, sizeof(s_pduLastData));
	s_pduRet = E_OK;
	s_detCount = 0;
	s_detModule = 0u;
	s_detApi = 0u;
	s_detError = 0u;
}

/**
 * @brief 注入一帧（PduR 收到的样子）
 * @param[in] ipdu  Com I-PDU 下标
 * @param[in] data  数据
 * @param[in] len   长度
 */
static void InjectRx(uint16_t ipdu, const uint8_t *data, PduLengthType len)
{
	PduInfoType info;

	info.SduDataPtr = (uint8_t *)data;
	info.SduLength = len;
	info.MetaDataPtr = NULL;

	Com_RxIndication((PduIdType)ipdu, &info);
}

/** @brief 第 1 阶段：基础返回码 / 版本 / 未用 API */
static void Phase_BasicApi(void)
{
	uint8_t  u8;
	uint16_t len = 0u;
	Std_VersionInfoType ver;

	(void)printf("-- A. 基础返回码 / 版本 / 未用 API --\n");

	CheckEq("Com_GetStatus() == COM_INIT", (uint32_t)COM_INIT, (uint32_t)Com_GetStatus());

	(void)memset(&ver, 0, sizeof(ver));
	Com_GetVersionInfo(&ver);
	Check("版本：moduleID = MODULE_ID_COM", ver.moduleID == MODULE_ID_COM);
	CheckEq2("版本：2.0.0", 2u, ver.sw_major_version, 0u, ver.sw_minor_version);

	s_detCount = 0;
	u8 = 0u;
	CheckEq("非法信号号 ReceiveSignal → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_NUM, &u8));
	Check("非法信号号上报 DET（api=0x0B err=COM_E_PARAM）",
	      (1 == s_detCount) && (0x0Bu == s_detApi) && (COM_E_PARAM == s_detError));

	CheckEq("非法信号号 SendSignal → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_SendSignal((Com_SignalIdType)TST_SIG_NUM, &u8));

	s_detCount = 0;
	CheckEq("ReceiveSignal(NULL) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_COUNTER, NULL));
	Check("ReceiveSignal(NULL) 上报 COM_E_PARAM_POINTER",
	      (1 == s_detCount) && (COM_E_PARAM_POINTER == s_detError));

	s_detCount = 0;
	CheckEq("SendSignal(NULL) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_COUNTER, NULL));
	Check("SendSignal(NULL) 上报 COM_E_PARAM_POINTER",
	      (1 == s_detCount) && (COM_E_PARAM_POINTER == s_detError));

	CheckEq("ReceiveDynSignal(非 DYN) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveDynSignal((Com_SignalIdType)TST_SIG_TX_COUNTER,
	                                       &u8, &len));
	CheckEq("SendDynSignal(非 DYN) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_SendDynSignal((Com_SignalIdType)TST_SIG_TX_COUNTER, &u8, 1u));
	CheckEq("InvalidateSignal → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_InvalidateSignal((Com_SignalIdType)TST_SIG_TX_COUNTER));
	CheckEq("InvalidateSignalGroup → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_InvalidateSignalGroup((Com_SignalGroupIdType)0u));
	CheckEq("SendSignalGroupArray → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_SendSignalGroupArray((Com_SignalGroupIdType)0u, &u8));
	CheckEq("ReceiveSignalGroupArray → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignalGroupArray((Com_SignalGroupIdType)0u, &u8));

	s_detCount = 0;
	CheckEq("SendSignalGroup(非 UINT8N) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_SendSignalGroup((Com_SignalGroupIdType)0u));
	Check("SendSignalGroup(非 UINT8N) 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));

	/* 组未启动：触发发送必须拒绝（GroupStatus 不匹配） */
	CheckEq("组未启动 TriggerIPDUSend → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_TX0));

	s_detCount = 0;
	CheckEq("非法 PDU TriggerIPDUSend → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_NUM));
	Check("非法 PDU 上报 COM_E_INVALID_TXPDUID",
	      (1 == s_detCount) && (COM_E_INVALID_TXPDUID == s_detError));

	s_detCount = 0;
	CheckEq("RX PDU TriggerIPDUSend → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_RX1));
	Check("RX PDU TriggerIPDUSend 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));

	Com_SwitchIpduTxMode((PduIdType)TST_IPDU_TX0, TRUE);
	Com_TpTxConfirmation((PduIdType)0u, E_OK);   /* 空实现，调用不崩 */
	Check("未用 API（SwitchIpduTxMode/TpTxConfirmation）可安全调用", 1);
}

/** @brief 第 2 阶段：组启动初值打包 */
static void Phase_GroupStartInit(void)
{
	(void)printf("-- B. I-PDU 组启动：初值打包 --\n");

	Com_IpduGroupStart((Com_IpduGroupIdType)0u, TRUE);

	/* 小端：m10 的三条已知值原样钉住 */
	CheckEq("初值 TX_COUNTER 8@0 → byte0", 0x00u, s_txBuf[0]);
	CheckEq("初值 TX_FLAG 1@9 → byte1 = 0x02（m10 实测）", 0x02u, s_txBuf[1]);
	CheckEq2("初值 TX_LEVEL 12@16=0xABC → byte2/byte3 低 4 位",
	         0xBCu, s_txBuf[2], 0x0Au, s_txBuf[3]);
	CheckEq("初值 TX_LEVEL 高位补 0（byte3 高 4 位为 0）", 0x0Au, s_txBuf[3] & 0x0Fu);
	CheckEq2("初值 LE16@4=0xABCD → byte4/5", 0xD0u, s_txBuf[4], 0xBCu, s_txBuf[5]);
	CheckEq("初值 LE16@4 剩余位 → byte6 低 4 位 = 0xA", 0x0Au, s_txBuf[6] & 0x0Fu);
	CheckEq2("初值 SINT16=-2 → byte7/8 = FE FF", 0xFEu, s_txBuf[7], 0xFFu, s_txBuf[8]);
	CheckEq("初值 LE32=0xDEADBEEF → byte9 = EF", 0xEFu, s_txBuf[9]);
	CheckEq("初值 LE32=0xDEADBEEF → byte12 = DE", 0xDEu, s_txBuf[12]);
	CheckEq("初值 SINT8=-10 → byte13 = F6", 0xF6u, s_txBuf[13]);
	CheckEq2("初值 BE16 16@119（16@23 同构）=0x1234 → byte14/15",
	         0x12u, s_txBuf[14], 0x34u, s_txBuf[15]);
	CheckEq("初值 SINT32=-4 → byte16..19 = FC FF FF FF",
	        (uint32_t)0xFFFFFFFCu, (uint32_t)(s_txBuf[16] | (s_txBuf[17] << 8) |
	                                          (s_txBuf[18] << 16) | ((uint32_t)s_txBuf[19] << 24)));
	CheckEq("初值 UINT8 8@168 → byte21", 0x5Au, s_txBuf[21]);
	CheckEq("初值 BE8 8@183 → byte22（大端字节对齐）", 0xA5u, s_txBuf[22]);
	CheckEq("初值 UINT8N → byte23（memcpy 路径）", 0x3Cu, s_txBuf[23]);
	Check("组启动初值打包也置 TX 更新位（byte20 bit0）",
	      (s_txBuf[20] & 0x01u) != 0u);

	/* RX 初值 */
	CheckEq2("RX 初值 LE12=0x0BAD → byte0/1", 0xD0u, s_rxBuf[0], 0xBAu, s_rxBuf[1]);
	CheckEq2("RX 初值 BE16=0x0123 → byte2/3", 0x01u, s_rxBuf[2], 0x23u, s_rxBuf[3]);
	CheckEq("RX 初值 SINT8=-1 → byte4 = FF", 0xFFu, s_rxBuf[4]);
	CheckEq2("RX 初值 SINT16=-2 → byte5/6", 0xFEu, s_rxBuf[5], 0xFFu, s_rxBuf[6]);
	CheckEq("RX 初值 U8 → byte7", 0xA5u, s_rxBuf[7]);

	/* 定时器：TX 用 FirstTime；RX IPDU 用 FirstTimeout；信号用各自 FirstTimeout/Timeout */
	CheckEq("组启动 TX timer = FirstTime(2)", 2u, s_tx0Ctx.timer);
	CheckEq("组启动 RX IPDU timer = FirstTimeout(3)", 3u, s_rx1Ctx.timer);
	CheckEq("组启动 RX_LE12 timer = FirstTimeout(2)", 2u, s_rxLe12Ctx.timer);
	CheckEq("FirstTimeout=0 的 RX_BE16 首次即用 Timeout(6)", 6u, s_rxBe16Ctx.timer);
}

/** @brief 第 3 阶段：小端/有符号/非对齐打包与解包 */
static void Phase_PackLittleEndian(void)
{
	uint8_t  u8;
	uint16_t u16;
	uint32_t u32;
	int8_t   s8;
	int16_t  s16;
	int32_t  s32;

	(void)printf("-- C. 小端/有符号打包与解包 --\n");

	u8 = 0x5Au;
	CheckEq("SendSignal TX_COUNTER → E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_COUNTER, &u8));
	CheckEq("TX_COUNTER 8@0 → byte0", 0x5Au, s_txBuf[0]);

	u8 = 1u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_FLAG, &u8);
	CheckEq("TX_FLAG=1 1@9 → byte1 = 0x02", 0x02u, s_txBuf[1]);
	u8 = 0u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_FLAG, &u8);
	CheckEq("TX_FLAG=0 1@9 → byte1 = 0x00", 0x00u, s_txBuf[1]);

	u16 = 0x5A3u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_LEVEL, &u16);
	CheckEq2("TX_LEVEL=0x5A3 12@16 → byte2/byte3", 0xA3u, s_txBuf[2], 0x05u, s_txBuf[3]);
	CheckEq("TX_LEVEL 高位补 0", 0x00u, s_txBuf[3] & 0xF0u);
	u16 = 0u;
	CheckEq("ReceiveSignal TX_LEVEL → E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_LEVEL, &u16));
	CheckEq("TX_LEVEL 读回值", 0x5A3u, u16);

	u16 = 0x1234u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_LE16_AT4, &u16);
	CheckEq2("LE16@4=0x1234 跨字节 → byte4/5", 0x40u, s_txBuf[4], 0x23u, s_txBuf[5]);
	CheckEq("LE16@4 剩余位 → byte6 低 4 位 = 0x1", 0x01u, s_txBuf[6] & 0x0Fu);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_LE16_AT4, &u16);
	CheckEq("LE16@4 读回 0x1234", 0x1234u, u16);

	s16 = -1234;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_SINT16, &s16);
	CheckEq2("SINT16=-1234 → byte7/8 = 2E FB", 0x2Eu, s_txBuf[7], 0xFBu, s_txBuf[8]);
	s16 = 0;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_SINT16, &s16);
	CheckEq("SINT16 负值读回（符号扩展）", (uint32_t)(uint16_t)(int16_t)-1234,
	        (uint32_t)(uint16_t)s16);

	s8 = -5;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_SINT8, &s8);
	CheckEq("SINT8=-5 → byte13 = FB", 0xFBu, s_txBuf[13]);
	s8 = 0;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_SINT8, &s8);
	CheckEq("SINT8 -5 读回", (uint32_t)(uint8_t)(int8_t)-5, (uint32_t)(uint8_t)s8);

	s32 = -123456;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_SINT32, &s32);
	s32 = 0;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_SINT32, &s32);
	CheckEq("SINT32 -123456 读回（符号扩展）", (uint32_t)-123456, (uint32_t)s32);

	u32 = 0x11223344u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_LE32, &u32);
	CheckEq("LE32 32@72 → byte9 = 44", 0x44u, s_txBuf[9]);
	CheckEq("LE32 32@72 → byte12 = 11", 0x11u, s_txBuf[12]);
	u32 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_LE32, &u32);
	CheckEq("LE32 读回 0x11223344", 0x11223344u, u32);

	u8 = 0x7Eu;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_U8_21, &u8);
	CheckEq("UINT8 8@168 → byte21", 0x7Eu, s_txBuf[21]);
	u8 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_U8_21, &u8);
	CheckEq("UINT8 8@168 读回", 0x7Eu, u8);

	u8 = 0x66u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_U8N, &u8);
	CheckEq("UINT8N → byte23（memcpy 路径）", 0x66u, s_txBuf[23]);
	u8 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_TX_U8N, &u8);
	CheckEq("UINT8N 读回", 0x66u, u8);
}

/** @brief 第 4 阶段：大端（m10 RX_TEMP 与跨字节边界） */
static void Phase_PackBigEndian(void)
{
	uint16_t u16;

	(void)printf("-- D. 大端 16@23 / 16@7 / 12@1 跨字节 --\n");

	/* m10 RX_TEMP：真配置 ptr=&frame[2]、BitPosition=7、16 位大端，
	 * byte2=0x01 byte3=0x23 → 291（历史验收记录实测值）。 */
	s_rxBuf[2] = 0x01u;
	s_rxBuf[3] = 0x23u;
	u16 = 0xFFFFu;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_BE16, &u16);
	CheckEq("大端 16@23：byte2=01 byte3=23 → 291（m10 RX_TEMP）", 291u, u16);

	u16 = 0x0123u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_BE16, &u16);
	CheckEq2("大端发送 0x0123 → byte14/15 = 01 23", 0x01u, s_txBuf[14],
	         0x23u, s_txBuf[15]);
	Check("发送大端信号只改自己的字节（byte13 保留）", 0xFBu == s_txBuf[13]);
	Check("大端发送后更新位置 1（byte20 bit0）", 0u != (s_txBuf[20] & 0x01u));

	u16 = 0x3C5Au;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TX_BE8, &u16);
	CheckEq("大端 8@183 字节对齐 → byte22", 0x5Au, s_txBuf[22]);

	/* 组 3：独立的 8 字节帧，专测大端跨字节 */
	Com_IpduGroupStart((Com_IpduGroupIdType)3u, TRUE);
	CheckEq2("大端初值 16@7=0x1111 → byte0/1", 0x11u, s_beBuf[0], 0x11u, s_beBuf[1]);

	u16 = 0x1234u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_BE16_AT7, &u16);
	CheckEq2("大端 16@7=0x1234 → byte0/1 = 12 34", 0x12u, s_beBuf[0], 0x34u, s_beBuf[1]);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_BE16_AT7, &u16);
	CheckEq("大端 16@7 读回 0x1234", 0x1234u, u16);

	u16 = 0xABCu;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_BE12_AT1, &u16);
	CheckEq2("大端 12@17=0xABC → byte2/3", 0x02u, s_beBuf[2], 0xAFu, s_beBuf[3]);
	CheckEq("大端 12@1 低位 → byte4 = 0x00", 0x00u, s_beBuf[4]);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_BE12_AT1, &u16);
	CheckEq("大端 12@1 读回 0xABC", 0xABCu, u16);

	u16 = 0xABCu;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_LE12_AT4, &u16);
	CheckEq2("小端 12@44=0xABC → byte5/6", 0xC0u, s_beBuf[5], 0xABu, s_beBuf[6]);
	/* 12@4 + 8 位对齐：12 位恰好填满 byte5/6 的 16 位窗口，不溢出到 byte7 */
	CheckEq("小端 12@4 不写第 3 字节", 0x00u, s_beBuf[7]);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_LE12_AT4, &u16);
	CheckEq("小端 12@4 读回 0xABC", 0xABCu, u16);
}

/** @brief 第 5 阶段：更新位一次性语义（RX） */
static void Phase_UpdateBitRx(void)
{
	uint8_t sdu[8] = { 0x5Au, 0x01u, 0u, 0u, 0u, 0u, 0u, 0u };
	uint8_t u8 = 0u;

	(void)printf("-- E. 更新位：RX 一次性语义 --\n");

	Com_IpduGroupStart((Com_IpduGroupIdType)2u, TRUE);   /* RXUPD 在组 2 */
	InjectRx((uint16_t)TST_IPDU_RXUPD, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("RxIndication 后更新位 = 1（byte1 bit0）", 0x01u, s_rxUdBuf[1] & 0x01u);
	CheckEq("更新位置位时 ReceiveSignal → E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RXUPD, &u8));
	CheckEq("更新位读取值 = 0x5A", 0x5Au, u8);
	CheckEq("读成功后更新位被清零", 0x00u, s_rxUdBuf[1] & 0x01u);
	CheckEq("更新位未置位再读 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RXUPD, &u8));

	(void)memset(sdu, 0, sizeof(sdu));
	sdu[0] = 0x11u;
	InjectRx((uint16_t)TST_IPDU_RXUPD, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("未带更新位的帧 → ReceiveSignal E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RXUPD, &u8));
}

/** @brief 第 6 阶段：更新位 + TX 成功清位 / 失败保留 + Fast 重试 */
static void Phase_UpdateBitTx(void)
{
	uint8_t u8 = 0x33u;
	int     i;

	(void)printf("-- F. 更新位：TX 发送成功清位 / 失败保留 + Fast 重试 --\n");

	/* 隔离：只留组 2（TXUPD/RXUPD） */
	Com_IpduGroupStop((Com_IpduGroupIdType)0u);
	Com_IpduGroupStop((Com_IpduGroupIdType)3u);
	Com_IpduGroupStart((Com_IpduGroupIdType)2u, TRUE);
	Check("组启动初值也置 TX 更新位（byte1 bit7）", 0u != (s_updBuf[1] & 0x80u));

	/* 清掉初值置的更新位，验证 SendSignal 会再置 */
	s_updBuf[1] = 0u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TXUPD, &u8);
	CheckEq("SendSignal 写帧数据 byte0", 0x33u, s_updBuf[0]);
	Check("SendSignal 置 TX 更新位", 0u != (s_updBuf[1] & 0x80u));

	s_pduRet = E_OK;
	s_pduCalls = 0;
	Com_MainFunctionTx();   /* FirstTime=1 → 到期 */
	CheckEq("TX 到期调 PduR 一次", 1, s_pduCalls);
	CheckEq("PduR 收到 TxPduId=0x14", 0x14u, s_pduLastId);
	CheckEq("PduR 收到 SduLength=8", 8u, s_pduLastLen);
	CheckEq("PduR 收到帧数据 byte0", 0x33u, s_pduLastData[0]);
	Check("发送成功 → 更新位被清", 0u == (s_updBuf[1] & 0x80u));
	CheckEq("发送成功 → timer 重装为 CycleTime(4)", 4u, s_txUpdCtx.timer);

	/* 发送失败：更新位保留，timer 重装 + bTxRetry，Fast 重试成功后清位 */
	u8 = 0x44u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_TXUPD, &u8);
	s_pduRet = E_NOT_OK;
	s_pduCalls = 0;
	for (i = 0; i < 4; i++)
	{
		Com_MainFunctionTx();
	}
	CheckEq("失败时 PduR 仍被调用一次", 1, s_pduCalls);
	Check("发送失败 → 更新位保留", 0u != (s_updBuf[1] & 0x80u));
	CheckEq("发送失败 → bTxRetry = TRUE", (uint32_t)TRUE, (uint32_t)s_txUpdCtx.bTxRetry);
	CheckEq("发送失败 → timer 重装为 CycleTime(4)", 4u, s_txUpdCtx.timer);

	s_pduRet = E_OK;
	s_pduCalls = 0;
	Com_MainFunction_Fast();
	CheckEq("Fast 重试调 PduR 一次", 1, s_pduCalls);
	Check("Fast 重试成功 → 更新位被清", 0u == (s_updBuf[1] & 0x80u));
	CheckEq("Fast 重试成功 → bTxRetry = FALSE", (uint32_t)FALSE,
	        (uint32_t)s_txUpdCtx.bTxRetry);
	CheckEq("Fast 重试成功 → timer 重装为 CycleTime(4)", 4u, s_txUpdCtx.timer);
	Com_MainFunction_Fast();
	CheckEq("无待重试时 Fast 不再调 PduR", 1, s_pduCalls);

	/* 触发发送：成功重装 CycleTime；失败吞成 E_OK 且 timer=1 */
	s_pduRet = E_OK;
	s_pduCalls = 0;
	CheckEq("TriggerIPDUSend 成功 → E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_TXUPD));
	CheckEq("TriggerIPDUSend 成功 → PduR 被调一次", 1, s_pduCalls);
	CheckEq("TriggerIPDUSend 成功 → timer=CycleTime(4)", 4u, s_txUpdCtx.timer);

	s_pduRet = E_NOT_OK;
	s_pduCalls = 0;
	CheckEq("TriggerIPDUSend 失败仍返回 E_OK（历史行为）", (uint32_t)E_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_TXUPD));
	CheckEq("TriggerIPDUSend 失败 → timer=1 待重试", 1u, s_txUpdCtx.timer);

	Com_IpduGroupStop((Com_IpduGroupIdType)2u);
	s_detCount = 0;
	CheckEq("组停止后 TriggerIPDUSend → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_TriggerIPDUSend((PduIdType)TST_IPDU_TXUPD));
	CheckEq("组停止后 TriggerIPDUSend 不报 DET", 0, s_detCount);
}

/** @brief 第 7 阶段：RX 首超时 / 超时动作 / RxIndication 重置 */
static void Phase_RxTimeout(void)
{
	static const uint8_t sdu[8] = { 0x12u, 0x34u, 0x01u, 0x23u,
	                                0xF6u, 0xFEu, 0xFFu, 0xEEu };
	uint16_t u16;
	int8_t   s8;
	int16_t  s16;
	int      i;

	(void)printf("-- G. RX 首超时 / REPLACE / SUBSTITUTE --\n");

	ResetFrames();
	Com_IpduGroupStart((Com_IpduGroupIdType)0u, TRUE);

	/* FirstTimeout：组启动用 FirstTimeout(2)，不是 Timeout(4) */
	CheckEq("组启动 RX_LE12 timer=FirstTimeout(2)", 2u, s_rxLe12Ctx.timer);
	u16 = 0x777u;
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_RX_LE12, &u16);
	CheckEq2("替换动作前帧被改成 0x777 → byte0/1", 0x70u, s_rxBuf[0], 0x77u, s_rxBuf[1]);
	Com_MainFunctionRx();
	CheckEq("过 1 拍（FirstTimeout=2）不触发 REPLACE", 0x70u, s_rxBuf[0]);
	Com_MainFunctionRx();
	CheckEq2("过 2 拍触发 REPLACE → 回到初值 0x0BAD", 0xD0u, s_rxBuf[0],
	         0xBAu, s_rxBuf[1]);
	CheckEq("REPLACE 后 timer 重装为 Timeout(4)", 4u, s_rxLe12Ctx.timer);

	/* RxIndication 把定时器重置为 Timeout（不是 FirstTimeout） */
	InjectRx((uint16_t)TST_IPDU_RX1, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("RxIndication 后 RX IPDU timer=Timeout(5)", 5u, s_rx1Ctx.timer);
	CheckEq("RxIndication 后 RX_LE12 timer=Timeout(4)", 4u, s_rxLe12Ctx.timer);
	CheckEq("RxIndication 后 RX_BE16 timer=Timeout(6)", 6u, s_rxBe16Ctx.timer);
	CheckEq2("RxIndication 拷贝帧 → RX_LE12 byte0/1", 0x12u, s_rxBuf[0],
	         0x34u, s_rxBuf[1]);
	CheckEq2("RxIndication 拷贝帧 → RX_BE16 byte2/3", 0x01u, s_rxBuf[2],
	         0x23u, s_rxBuf[3]);

	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_LE12, &u16);
	CheckEq("RX_LE12 解包 12@4 = 0x341", 0x341u, u16);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_BE16, &u16);
	CheckEq("RX_BE16 解包 16@23 = 291（m10 RX_TEMP）", 291u, u16);
	s8 = 0;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_SINT8, &s8);
	CheckEq("RX_SINT8 0xF6 解包 = -10", (uint32_t)(uint8_t)(int8_t)-10,
	        (uint32_t)(uint8_t)s8);
	s16 = 0;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_SINT16, &s16);
	CheckEq("RX_SINT16 0xFFFE 解包 = -2", (uint32_t)(uint16_t)(int16_t)-2,
	        (uint32_t)(uint16_t)s16);
	{
		uint8_t rxU8 = 0u;
		(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_U8, &rxU8);
		CheckEq("RX_U8 解包 = 0xEE", 0xEEu, rxU8);
	}

	/* 3 拍不动作、第 4 拍 REPLACE */
	for (i = 0; i < 3; i++)
	{
		Com_MainFunctionRx();
	}
	CheckEq2("3 拍后 RX_LE12 仍是新值（未到 Timeout=4）", 0x12u, s_rxBuf[0],
	         0x34u, s_rxBuf[1]);
	Com_MainFunctionRx();
	/* 低 4 位来自原始帧（0x12 的低 nibble = 2），REPLACE 是读-改-写：
	 * 只把信号位写回初值，低 4 位保留。 */
	CheckEq("第 4 拍 REPLACE → byte0 高 4 位回到初值 0x0BAD 的 0xD",
	        0x0Du, (s_rxBuf[0] >> 4) & 0x0Fu);
	CheckEq("第 4 拍 REPLACE → byte1 = 0xBA", 0xBAu, s_rxBuf[1]);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_LE12, &u16);
	CheckEq("REPLACE 后 Com_ReceiveSignal 读到初值 0x0BAD", 0x0BADu, u16);

	/* RX_BE16：Timeout=6，第 6 拍 SUBSTITUTE */
	CheckEq("第 4 拍时 RX_BE16 timer 仍 >0", 2u, s_rxBe16Ctx.timer);
	Com_MainFunctionRx();
	CheckEq("第 5 拍 RX_BE16 仍为接收值 0x0123", 0x01u, s_rxBuf[2]);
	Com_MainFunctionRx();
	CheckEq2("第 6 拍 SUBSTITUTE → 0x0EE0", 0x0Eu, s_rxBuf[2], 0xE0u, s_rxBuf[3]);
	u16 = 0u;
	(void)Com_ReceiveSignal((Com_SignalIdType)TST_SIG_RX_BE16, &u16);
	CheckEq("SUBSTITUTE 后读到替换值 0x0EE0", 0x0EE0u, u16);
	CheckEq("SUBSTITUTE 后 timer 重装为 Timeout(6)", 6u, s_rxBe16Ctx.timer);
}

/** @brief 第 8 阶段：I-PDU 组门控 / DM / 非法组号 */
static void Phase_GroupGating(void)
{
	uint8_t  sdu[8] = { 0x77u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
	uint16_t sigTimerBefore;

	(void)printf("-- H. I-PDU 组 Start/Stop 门控 --\n");

	/* 隔离组 0 的周期发送，只看组 1 */
	Com_IpduGroupStop((Com_IpduGroupIdType)0u);

	/* 组 1：停止时不发、不接 */
	Com_IpduGroupStart((Com_IpduGroupIdType)1u, TRUE);
	Com_IpduGroupStop((Com_IpduGroupIdType)1u);
	s_pduCalls = 0;
	Com_MainFunctionTx();
	Com_MainFunctionTx();
	Com_MainFunctionTx();
	CheckEq("组停止 → MainFunctionTx 不发送", 0, s_pduCalls);

	InjectRx((uint16_t)TST_IPDU_GRP, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("组停止 → RxIndication 不拷贝", 0x00u, s_grpBuf[0]);

	/* 重新启动：TRUE 重刷初值，FALSE 保留 */
	Com_IpduGroupStart((Com_IpduGroupIdType)1u, TRUE);
	CheckEq("Start(TRUE) 用初值重刷 TRIG 帧", 0x00u, s_trigBuf[0]);
	CheckEq("Start(TRUE) 重装 TX timer=FirstTime(1)", 1u, s_trigCtx.timer);
	CheckEq("Start(TRUE) 重装 RX timer=FirstTimeout/Timeout(2)", 2u, s_grpCtx.timer);

	sdu[0] = 0x77u;
	InjectRx((uint16_t)TST_IPDU_GRP, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("组启动后 RxIndication 正常拷贝", 0x77u, s_grpBuf[0]);

	Com_SendSignal((Com_SignalIdType)TST_SIG_TRIG, &sdu[0]);
	CheckEq("SendSignal 写 TRIG 帧", 0x77u, s_trigBuf[0]);
	Com_IpduGroupStart((Com_IpduGroupIdType)1u, FALSE);
	CheckEq("Start(FALSE) 不重刷帧数据", 0x77u, s_trigBuf[0]);

	Com_IpduGroupStart((Com_IpduGroupIdType)1u, TRUE);
	CheckEq("Start(TRUE) 再次用初值重刷", 0x00u, s_trigBuf[0]);

	/* 组 1 正常发送：timer=1，一次 MainFunctionTx 到期 */
	s_pduRet = E_OK;
	s_pduCalls = 0;
	Com_MainFunctionTx();
	CheckEq("组 1 到期 → PduR 一次", 1, s_pduCalls);
	CheckEq("组 1 发送 TxPduId=0x12", 0x12u, s_pduLastId);
	CheckEq("组 1 发送 SduLength=8", 8u, s_pduLastLen);

	/* DM 启停：Disable 只清 IPDU 级定时器；Enable 用 FirstTimeout/Timeout 恢复 */
	sigTimerBefore = s_rxLe12Ctx.timer;
	Com_DisableReceptionDM((Com_IpduGroupIdType)0u);
	CheckEq("DisableReceptionDM → RX IPDU timer 清零", 0u, s_rx1Ctx.timer);
	CheckEq("DisableReceptionDM 不改信号级 timer（仅 IPDU 级）",
	        (uint32_t)sigTimerBefore, (uint32_t)s_rxLe12Ctx.timer);
	Com_EnableReceptionDM((Com_IpduGroupIdType)0u);
	CheckEq("EnableReceptionDM → RX IPDU timer=FirstTimeout(3)", 3u, s_rx1Ctx.timer);
	CheckEq("EnableReceptionDM → 信号 timer 保持（只恢复 IPDU 级）",
	        (uint32_t)sigTimerBefore, (uint32_t)s_rxLe12Ctx.timer);

	/* 非法组号：DET + 不崩 */
	s_detCount = 0;
	Com_IpduGroupStart((Com_IpduGroupIdType)4u, TRUE);
	Check("非法组号 Start 上报 COM_E_PARAM", (1 == s_detCount) && (COM_E_PARAM == s_detError));
	s_detCount = 0;
	Com_IpduGroupStop((Com_IpduGroupIdType)4u);
	Check("非法组号 Stop 上报 COM_E_PARAM", (1 == s_detCount) && (COM_E_PARAM == s_detError));
	s_detCount = 0;
	Com_EnableReceptionDM((Com_IpduGroupIdType)4u);
	Check("非法组号 EnableReceptionDM 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));
	s_detCount = 0;
	Com_DisableReceptionDM((Com_IpduGroupIdType)4u);
	Check("非法组号 DisableReceptionDM 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));
}

/** @brief 第 9 阶段：RxIndication 校验 / PduR 回调 / 组门控发送 */
static void Phase_PduRCallbacks(void)
{
	uint8_t  sdu[8] = { 0x99u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
	uint8_t  sdu7[7] = { 0u };
	uint8_t  out[24];
	uint8_t  meta[sizeof(PduLengthType)];
	PduLengthType avail;
	PduLengthType bufSize;
	PduInfoType info;
	uint32_t  off32;

	(void)printf("-- I. RxIndication 校验 / PduR 回调 --\n");

	/* 隔离组 1，只留组 0 */
	Com_IpduGroupStop((Com_IpduGroupIdType)1u);
	Com_IpduGroupStart((Com_IpduGroupIdType)0u, TRUE);

	/* 组停止时 MainFunctionTx 不发（组 0 的 TX0） */
	Com_IpduGroupStop((Com_IpduGroupIdType)0u);
	s_pduCalls = 0;
	Com_MainFunctionTx();
	CheckEq("组 0 停止 → TX0 不发送", 0, s_pduCalls);

	/* 组停止时 RxIndication 不拷贝（但参数校验发生在门控之前） */
	(void)Com_SendSignal((Com_SignalIdType)TST_SIG_RX_U8, &sdu[0]);
	InjectRx((uint16_t)TST_IPDU_RX1, sdu, (PduLengthType)sizeof(sdu));
	CheckEq("组 0 停止 → RxIndication 不写缓冲", 0x99u, s_rxBuf[7]);

	s_detCount = 0;
	InjectRx((uint16_t)TST_IPDU_RX1, sdu7, (PduLengthType)sizeof(sdu7));
	Check("SduLength 小于 I-PDU 长度 → 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));
	CheckEq("短帧被拒后缓冲不变", 0x99u, s_rxBuf[7]);

	s_detCount = 0;
	InjectRx((uint16_t)TST_IPDU_NUM, sdu, (PduLengthType)sizeof(sdu));
	Check("非法 rxPduId → 上报 COM_E_INVALID_RXPDUID",
	      (1 == s_detCount) && (COM_E_INVALID_RXPDUID == s_detError));

	info.SduDataPtr = sdu;
	info.SduLength = (PduLengthType)sizeof(sdu);
	info.MetaDataPtr = NULL;
	s_detCount = 0;
	Com_RxIndication((PduIdType)TST_IPDU_RX1, NULL);
	Check("RxIndication(NULL) → 上报 COM_E_PARAM_POINTER",
	      (1 == s_detCount) && (COM_E_PARAM_POINTER == s_detError));
	s_detCount = 0;
	info.SduDataPtr = NULL;
	Com_RxIndication((PduIdType)TST_IPDU_RX1, &info);
	Check("RxIndication(SduDataPtr=NULL) → 上报 COM_E_PARAM_POINTER",
	      (1 == s_detCount) && (COM_E_PARAM_POINTER == s_detError));

	/* 组 0 正常：发送门控打开 */
	Com_IpduGroupStart((Com_IpduGroupIdType)0u, TRUE);
	s_pduRet = E_OK;
	s_pduCalls = 0;
	Com_MainFunctionTx();
	Com_MainFunctionTx();
	CheckEq("组 0 启动 → TX0 到期发送一次", 1, s_pduCalls);
	CheckEq("TX0 发送 TxPduId=0x10", 0x10u, s_pduLastId);
	CheckEq("TX0 发送 SduLength=24", 24u, s_pduLastLen);

	/* Com_TriggerTransmit：整帧拷贝 */
	(void)memset(out, 0, sizeof(out));
	info.SduDataPtr = out;
	info.SduLength = (PduLengthType)sizeof(out);
	info.MetaDataPtr = NULL;
	CheckEq("TriggerTransmit → E_OK", (uint32_t)E_OK,
	        (uint32_t)Com_TriggerTransmit((PduIdType)TST_IPDU_TX0, &info));
	Check("TriggerTransmit 拷贝整帧", 0 == memcmp(out, s_txBuf, sizeof(out)));
	CheckEq("TriggerTransmit 回填 SduLength=24", 24u, info.SduLength);

	s_detCount = 0;
	CheckEq("TriggerTransmit 非法 id → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Com_TriggerTransmit((PduIdType)TST_IPDU_NUM, &info));
	Check("TriggerTransmit 非法 id 上报 COM_E_INVALID_TXPDUID",
	      (1 == s_detCount) && (COM_E_INVALID_TXPDUID == s_detError));

	/* Com_CopyTxData：MetaDataPtr 当偏移量用 */
	off32 = 0u;
	(void)memcpy(meta, &off32, sizeof(meta));
	(void)memset(out, 0, sizeof(out));
	info.SduDataPtr = out;
	info.SduLength = 8u;
	info.MetaDataPtr = meta;
	CheckEq("CopyTxData(offset=0,len=8) → BUFREQ_OK", (uint32_t)BUFREQ_OK,
	        (uint32_t)Com_CopyTxData((PduIdType)TST_IPDU_TX0, &info, NULL, &avail));
	Check("CopyTxData 拷贝前 8 字节", 0 == memcmp(out, s_txBuf, 8u));
	CheckEq("CopyTxData 剩余可用 = 16", 16u, (uint32_t)avail);

	off32 = 20u;
	(void)memcpy(meta, &off32, sizeof(meta));
	CheckEq("CopyTxData(offset=20,len=8) 越界 → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)Com_CopyTxData((PduIdType)TST_IPDU_TX0, &info, NULL, &avail));

	s_detCount = 0;
	off32 = 0u;
	(void)memcpy(meta, &off32, sizeof(meta));
	CheckEq("CopyTxData 非法 id → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)Com_CopyTxData((PduIdType)TST_IPDU_NUM, &info, NULL, &avail));
	Check("CopyTxData 非法 id 上报 COM_E_INVALID_TXPDUID",
	      (1 == s_detCount) && (COM_E_INVALID_TXPDUID == s_detError));

	/* Com_StartOfReception / Com_CopyRxData */
	bufSize = 0u;
	CheckEq("StartOfReception(tpSduLength=8) → BUFREQ_OK", (uint32_t)BUFREQ_OK,
	        (uint32_t)Com_StartOfReception((PduIdType)TST_IPDU_RX1, NULL, 8u, &bufSize));
	CheckEq("StartOfReception 返回 bufferSize=8", 8u, (uint32_t)bufSize);
	bufSize = 0u;
	CheckEq("StartOfReception(tpSduLength=7) 不匹配 → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)Com_StartOfReception((PduIdType)TST_IPDU_RX1, NULL, 7u, &bufSize));
	s_detCount = 0;
	CheckEq("StartOfReception(TX IPDU) → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)Com_StartOfReception((PduIdType)TST_IPDU_TX0, NULL, 8u, &bufSize));
	Check("StartOfReception(TX IPDU) 上报 COM_E_PARAM",
	      (1 == s_detCount) && (COM_E_PARAM == s_detError));

	off32 = 0u;
	(void)memcpy(meta, &off32, sizeof(meta));
	(void)memset(s_rxBuf, 0, sizeof(s_rxBuf));
	info.SduDataPtr = sdu;
	info.SduLength = 8u;
	info.MetaDataPtr = meta;
	CheckEq("CopyRxData(offset=0,len=8) → BUFREQ_OK", (uint32_t)BUFREQ_OK,
	        (uint32_t)Com_CopyRxData((PduIdType)TST_IPDU_RX1, &info, &bufSize));
	CheckEq("CopyRxData 拷贝首字节", 0x99u, s_rxBuf[0]);
	CheckEq("CopyRxData 剩余 bufferSize=0", 0u, (uint32_t)bufSize);

	off32 = 4u;
	(void)memcpy(meta, &off32, sizeof(meta));
	info.SduLength = 8u;
	CheckEq("CopyRxData(offset=4,len=8) 越界 → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)Com_CopyRxData((PduIdType)TST_IPDU_RX1, &info, &bufSize));

	/* TpRxIndication：E_OK 用 Timeout 重置定时器 */
	s_rx1Ctx.timer = 0u;
	Com_TpRxIndication((PduIdType)TST_IPDU_RX1, E_OK);
	CheckEq("TpRxIndication(E_OK) → RX timer=Timeout(5)", 5u, s_rx1Ctx.timer);
	s_rx1Ctx.timer = 0u;
	Com_TpRxIndication((PduIdType)TST_IPDU_RX1, E_NOT_OK);
	CheckEq("TpRxIndication(E_NOT_OK) → 不重置定时器", 0u, s_rx1Ctx.timer);

	/* TxConfirmation：正常/非法 id 均不崩 */
	Com_TxConfirmation((PduIdType)TST_IPDU_TX0, E_OK);
	s_detCount = 0;
	Com_TxConfirmation((PduIdType)TST_IPDU_NUM, E_OK);
	Check("TxConfirmation 非法 id 上报 COM_E_INVALID_TXPDUID",
	      (1 == s_detCount) && (COM_E_INVALID_TXPDUID == s_detError));

	/* 组合主函数：Rx+Tx 都不能崩 */
	Com_MainFunction();
	Check("Com_MainFunction() 组合入口可安全调用", 1);
}

int main(void)
{
	(void)printf("== like_as host test: Com pack/timeout/group (real Com.c) ==\n");

	ResetFrames();
	Com_Init(NULL);

	Phase_BasicApi();
	Phase_GroupStartInit();
	Phase_PackLittleEndian();
	Phase_PackBigEndian();
	Phase_UpdateBitRx();
	Phase_UpdateBitTx();
	Phase_RxTimeout();
	Phase_GroupGating();
	Phase_PduRCallbacks();

	(void)printf("-- com_pack: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
