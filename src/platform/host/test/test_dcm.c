/**
 * @file    test_dcm.c
 * @brief   Host 用例：真编译 Dcm 四个 .c，用测试内最小配置与 PduR/CanTp 替身驱动
 *
 * @details @section DCMTEST_WHY 为什么 Dcm 能脱离 CanTp/项目配置单测
 *          Dcm 对下只通过 PduR 回调收发（`Dcm_StartOfReception` /
 *          `Dcm_CopyRxData` / `Dcm_TpRxIndication` / `Dcm_CopyTxData` /
 *          `Dcm_TpTxConfirmation`），对上层只调配置表里的回调与
 *          `PduR_DcmTransmit()`；两者都是**函数接口**。Host 用测试内的
 *          最小 `Dcm_Config` + PduR stub 接住，就能在受控输入下钉住：
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | Init/版本/会话与安全查询/传输层参数 DET |
 *          | B | 0x10 会话控制：正响应、0x12、0x13、P2/P2* 编码 |
 *          | C | 0x3E：00 正响应、0x80 抑制位只续 S3、子功能/长度 NRC |
 *          | D | 0x22：F190/F187 单/多 DID、未知 DID 0x31、长度 0x13、多帧请求 |
 *          | E | 响应挂起：读回调返 DCM_E_PENDING → P2 到期发 0x78 → 续做正响应 |
 *          | F | 0x27：默认会话 0x7E、扩展会话种子/任意 Key、0x24/0x12/0x13 |
 *          | G | 未知 SID 0x11/0xAA → NRC 0x11 |
 *          | H | S3 = 500 拍超时回默认会话（含请求续 S3） |
 *          | I | 响应发送重试（PduR 未受理）/确认后状态释放 |
 *          | J | R2 并发交错：CanTp 同步取数+确认、迟到确认、DM-5 非 owner 回调 |
 *          | K | R2 E_BUSY/E_NOT_OK 忙重试、5 拍预算上限、0x78 重试 |
 *          | L | R2 例程复位：0x31 运行中 10 xx / SetSesCtrlType 停止例程 |
 *          | M | R2 空指针 DET（GetSesCtrlType/GetSecurityLevel） |
 *          | N | R2 0x28/0x2F/0x85 框架（仅 dcm_services 第二套编译） |
 *
 *          @section DCMTEST_CFG 配置表的等价性
 *          不编 `project/cvm0146_evb/{app,boot}/config/Dcm_Cfg.c`（依赖
 *          NvM/Dem/FlashLoader），本文件按 `Dcm_Priv.h` 的字段顺序写最小表；
 *          开关语义与 app 的"最小可诊断集"一致（0x10/0x22/0x27/0x31/0x3E），
 *          见测试目录内 `Dcm_Cfg.h` 的说明。app 的 0x2E/0x14/0x19/0x34/0x36/
 *          0x37 依赖的后端（Dem/NvM/FlashLoader）刻意不链接，因此不需要这些
 *          stub；链接只需要 `Dcm_Config`、`PduR_DcmTransmit`、
 *          `Dcm_SessionChangeIndication`、`Dcm_NvmSecurityAccess_Ram`、
 *          `Dcm_PerformReset`、`Std_EnterCritical/Std_ExitCritical`
 *          （CriticalAc.c）和 `-DUSE_DET` 下的 `Det_ReportError`。
 *
 *          @note 本用例不改运行时；发现与 AUTOSAR/ISO 语义不一致的现状，
 *          用"R2 待改："前缀断言并登记（见各 Phase 注释）。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-11 | binbina | 首版：P7 R0 Dcm 服务/会话/安全/S3/0x78 Host 用例 |
 * | V1.1.0 | 2026-12-11 | binbina | P7 R2：并发交错/DM-5/忙重试/例程复位/空指针 DET/可选服务框架 |
 */

#include <stdio.h>
#include <string.h>

#include "Dcm_Cfg.h"     /* 测试目录内的等价最小开关（先于 Dcm_Priv.h） */
#include "Dcm.h"
#include "Dcm_Priv.h"
#include "PduR_Dcm.h"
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

/** @brief 断言一次 DET 上报（模块固定 DCM） */
static void CheckDet(const char *name, uint8_t api, uint8_t error)
{
	int ok = (1 == s_detCount) && ((uint16_t)MODULE_ID_DCM == s_detModule) &&
	         (api == s_detApi) && (error == s_detError);

	if (!ok)
	{
		(void)printf("  (det 实际: count=%d module=%u api=0x%02X err=0x%02X)\n",
		             s_detCount, (unsigned)s_detModule, (unsigned)s_detApi,
		             (unsigned)s_detError);
	}
	Check(name, ok);
}

/* ============================ [ PduR / 配置侧 stub ] ============================ */

#define TST_CH        (0u)
#define TST_CH2       (1u)
#define TST_TX_PDU_ID ((PduIdType)0x44u)
#define TST_TX_PDU_ID2 ((PduIdType)0x45u)

static int           s_pduRTransmitCalls;
static PduIdType     s_pduRLastId;
static PduLengthType s_pduRLastLen;
static Std_ReturnType s_pduRRet;

/**
 * @brief 可重入发送替身：模拟 CanTp 在 PduR_DcmTransmit 内同步取数 + 回确认
 *
 * @details 真 CanTp 的 `CanTp_Transmit()` 会同步调 `PduR_CanTpCopyTxData()`
 *          →`Dcm_CopyTxData()`；本开关让 Host 也能构造"主函数发送路径内重入
 *          Dcm 回调"的交错。`s_pduRReentrant`=1 时响应在 stub 内取走并确认，
 *          `Tst_Tick()` 不再二次取数。
 */
static int      s_pduRReentrant;
static uint8_t  s_pduRData[128];
static PduLengthType s_pduRDataLen;

static PduIdType Tst_ChOfTxPdu(PduIdType txPduId)
{
	return (TST_TX_PDU_ID2 == txPduId) ? (PduIdType)TST_CH2 : (PduIdType)TST_CH;
}

/** @brief 模拟 CanTp 把当前响应取走并回确认（在 PduR_DcmTransmit 内重入） */
static void Tst_ReentrantDrain(PduIdType rxCh)
{
	PduInfoType info;
	PduLengthType available = 0u;
	PduLengthType offset = 0u;
	PduLengthType want;
	BufReq_ReturnType ret;

	want = (s_pduRLastLen <= 7u) ? s_pduRLastLen : 6u;
	while (want > 0u)
	{
		info.SduDataPtr = &s_pduRData[offset];
		info.SduLength = want;
		info.MetaDataPtr = NULL;
		ret = Dcm_CopyTxData(rxCh, &info, NULL, &available);
		if (BUFREQ_OK != ret)
		{
			break;
		}
		offset += want;
		if (0u == available)
		{
			break;
		}
		want = (available > 7u) ? 7u : available;
	}
	s_pduRDataLen = offset;
	Dcm_TpTxConfirmation(rxCh, E_OK);
}

/** @brief Dcm 响应入口 stub：记录整包响应与 PduR 返回值（可重入模式见上） */
Std_ReturnType PduR_DcmTransmit(PduIdType txPduId, const PduInfoType *pduInfoPtr)
{
	s_pduRTransmitCalls++;
	s_pduRLastId = txPduId;
	s_pduRLastLen = pduInfoPtr->SduLength;
	if ((0 != s_pduRReentrant) && (E_OK == s_pduRRet))
	{
		Tst_ReentrantDrain(Tst_ChOfTxPdu(txPduId));
	}
	return s_pduRRet;
}

Std_ReturnType PduR_DcmCancelTransmit(PduIdType txPduId)
{
	(void)txPduId;
	return E_OK;
}

Std_ReturnType PduR_DcmCancelReceive(PduIdType rxPduId)
{
	(void)rxPduId;
	return E_OK;
}

static int             s_sesChgCalls;
static Dcm_SesCtrlType s_sesChgFrom;
static Dcm_SesCtrlType s_sesChgTo;
static boolean         s_sesChgTimeout;

/** @brief 会话切换通知 stub：记录切换事件（Dcm 配置侧通常会覆盖它） */
void Dcm_SessionChangeIndication(Dcm_SesCtrlType sesCtrlTypeActive,
                                 Dcm_SesCtrlType sesCtrlTypeNew, boolean timeout)
{
	s_sesChgCalls++;
	s_sesChgFrom = sesCtrlTypeActive;
	s_sesChgTo = sesCtrlTypeNew;
	s_sesChgTimeout = timeout;
}

/** @brief 复位执行 stub（本用例未开 0x11，仅保留链接符号） */
void Dcm_PerformReset(uint8_t resetType)
{
	(void)resetType;
}

/** @brief 安全访问失败计数 RAM 映像（`Dcm_Dsl.c` 在 SECURITY 开关下引用） */
Dcm_Nvm_SecurityAccessType Dcm_NvmSecurityAccess_Ram;

/* ============================ [ 缓冲 ] ============================ */

static uint8_t s_rxBuf[DCM_RX_BUF_SIZE];
static uint8_t s_txBuf[DCM_TX_BUF_SIZE];

/* ============================ [ 配置表回调 ] ============================ */

static int s_sesChgPermCalls;

static Std_ReturnType Tst_GetSesChgPermission(Dcm_SesCtrlType sesCtrlTypeActive,
                                              Dcm_SesCtrlType sesCtrlTypeNew,
                                              Dcm_NegativeResponseCodeType *nrc)
{
	(void)sesCtrlTypeActive;
	(void)sesCtrlTypeNew;
	(void)nrc;
	s_sesChgPermCalls++;
	return E_OK;
}

static const Dcm_SesCtrlType s_sesCtrls[] = {
	DCM_DEFAULT_SESSION,
	DCM_PROGRAMMING_SESSION,
	DCM_EXTENDED_DIAGNOSTIC_SESSION,
};

static const Dcm_SessionControlConfigType s_sesCtrlConfig = {
	Tst_GetSesChgPermission,
	s_sesCtrls,
	(uint8_t)ARRAY_SIZE(s_sesCtrls),
};

/* ---------------------------- 0x27 回调 ---------------------------- */

static const uint8_t s_seed[4] = { 0x11u, 0x22u, 0x33u, 0x44u };
static int s_getSeedCalls;
static int s_compareKeyCalls;
static uint8_t s_lastKey[4];

static Std_ReturnType Tst_GetSeed(uint8_t *seed, Dcm_NegativeResponseCodeType *errorCode)
{
	(void)errorCode;
	s_getSeedCalls++;
	if (NULL == seed)
	{
		return E_NOT_OK;
	}
	(void)memcpy(seed, s_seed, sizeof(s_seed));
	return E_OK;
}

/** @brief 与 app 配置一致：任意 4 字节 Key 都通过（协议链路验证期） */
static Std_ReturnType Tst_CompareKey(const uint8_t *key, Dcm_NegativeResponseCodeType *errorCode)
{
	(void)errorCode;
	s_compareKeyCalls++;
	(void)memcpy(s_lastKey, key, sizeof(s_lastKey));
	return E_OK;
}

static const Dcm_SecLevelConfigType s_secLevels[] = {
	{
		Tst_GetSeed,             /* GetSeedFnc */
		Tst_CompareKey,          /* CompareKeyFnc */
		DCM_SEC_LEVEL1,          /* secLevel：子功能 0x01/0x02 */
		4u,                      /* seedSize */
		4u,                      /* keySize */
		DCM_EXTENDED_MASK,       /* sessionMask：仅扩展会话可访问 */
	},
};

static const Dcm_SecurityAccessConfigType s_secConfig = {
	s_secLevels,
	(uint8_t)ARRAY_SIZE(s_secLevels),
};

/* ---------------------------- 0x22 回调 ---------------------------- */

static const uint8_t s_vin[17] = {
	'C', 'V', 'M', '0', '1', '4', '6', 'M', '3', 'T', 'E', 'S', 'T', '0', '0', '0', '1',
};

static const uint8_t s_partNumber[11] = {
	'A', 'S', '-', 'C', 'V', 'M', '0', '1', '4', '6', 'A',
};

static int             s_vinPendRemaining;   /**< >0：下一次读 VIN 返回 DCM_E_PENDING */
static int             s_vinReadCalls;
static Dcm_OpStatusType s_lastReadOpStatus;
static int             s_partReadCalls;

static Std_ReturnType Tst_ReadVin(Dcm_OpStatusType opStatus, uint8_t *data,
                                  uint16_t length, Dcm_NegativeResponseCodeType *errorCode)
{
	s_vinReadCalls++;
	s_lastReadOpStatus = opStatus;
	if (0 != s_vinPendRemaining)
	{
		s_vinPendRemaining--;
		(void)errorCode;
		return DCM_E_PENDING;
	}
	(void)memcpy(data, s_vin, (length < 17u) ? (size_t)length : sizeof(s_vin));
	(void)errorCode;
	return E_OK;
}

static Std_ReturnType Tst_ReadPartNumber(Dcm_OpStatusType opStatus, uint8_t *data,
                                         uint16_t length, Dcm_NegativeResponseCodeType *errorCode)
{
	(void)opStatus;
	(void)errorCode;
	s_partReadCalls++;
	(void)memcpy(data, s_partNumber,
	             (length < 11u) ? (size_t)length : sizeof(s_partNumber));
	return E_OK;
}

static const Dcm_rDIDConfigType s_rDidCfgs[] = {
	{
		0xF190u,                                        /* id：VIN */
		17u,                                            /* length */
		Tst_ReadVin,                                    /* readDIdFnc */
		{ DCM_ANY_SESSION_MASK,                         /* sessionMask */
		  0x03u,                                        /* securityMask：locked/level1 均可 */
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL },    /* miscMask */
	},
	{
		0xF187u,                                        /* id：零件号 */
		11u,                                            /* length */
		Tst_ReadPartNumber,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL },
	},
};

static Dcm_ReadDIDContextType s_rDidCtx[ARRAY_SIZE(s_rDidCfgs)];

static const Dcm_ReadDIDType s_readDids[] = {
	{ &s_rDidCtx[0], &s_rDidCfgs[0] },
	{ &s_rDidCtx[1], &s_rDidCfgs[1] },
};

static const Dcm_ReadDIDConfigType s_readDidConfig = {
	s_readDids,
	(uint8_t)ARRAY_SIZE(s_readDids),
};

/* ---------------------------- 0x31 例程（测会话切换停止运行中例程） ---------------------------- */

#define TST_ROUTINE_ID   (0xFF00u)

static int                           s_routineStartCalls;
static int                           s_routineStopCalls;
static int                           s_routineResultCalls;
static Dcm_RoutineControlContextType s_routineCtx;

static Std_ReturnType Tst_RoutineStart(const uint8_t *dataIn, Dcm_OpStatusType opStatus,
                                       uint8_t *dataOut, uint16_t *currentDataLength,
                                       Dcm_NegativeResponseCodeType *errorCode)
{
	(void)dataIn;
	(void)opStatus;
	(void)dataOut;
	(void)currentDataLength;
	(void)errorCode;
	s_routineStartCalls++;
	return E_OK;
}

/** @brief 停止回调：Dcm 在会话复位时会传 NULL 指针，必须容忍 */
static Std_ReturnType Tst_RoutineStop(const uint8_t *dataIn, Dcm_OpStatusType opStatus,
                                      uint8_t *dataOut, uint16_t *currentDataLength,
                                      Dcm_NegativeResponseCodeType *errorCode)
{
	(void)dataIn;
	(void)opStatus;
	(void)dataOut;
	(void)currentDataLength;
	(void)errorCode;
	s_routineStopCalls++;
	return E_OK;
}

static Std_ReturnType Tst_RoutineResult(const uint8_t *dataIn, Dcm_OpStatusType opStatus,
                                        uint8_t *dataOut, uint16_t *currentDataLength,
                                        Dcm_NegativeResponseCodeType *errorCode)
{
	(void)dataIn;
	(void)opStatus;
	(void)dataOut;
	(void)currentDataLength;
	(void)errorCode;
	s_routineResultCalls++;
	return E_OK;
}

static const Dcm_RoutineControlType s_rtCtrls[] = {
	{
		&s_routineCtx,                                   /* context */
		Tst_RoutineStart,                                /* StartRoutineFnc */
		Tst_RoutineStop,                                 /* StopRoutineFnc */
		Tst_RoutineResult,                               /* RequestResultRoutineFnc */
		TST_ROUTINE_ID,                                  /* id */
		{ DCM_EXTENDED_MASK,                             /* sessionMask：仅扩展会话 */
		  0x03u,                                         /* securityMask：locked/level1 均可 */
		  DCM_MISC_PHYSICAL | DCM_MISC_SUB_FUNCTION },   /* miscMask */
	},
};

static const Dcm_RoutineControlConfigType s_rtCtrlConfig = {
	s_rtCtrls,
	(uint8_t)ARRAY_SIZE(s_rtCtrls),
};

/* ---------------------------- 0x28/0x2F/0x85 项目钩子（第二套编译） ---------------------------- */

#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
static int                 s_comControlCalls;
static Dcm_ComCtrlModeType s_lastComCtrlMode;

void Dcm_ComControlHook(Dcm_ComCtrlModeType mode)
{
	s_comControlCalls++;
	s_lastComCtrlMode = mode;
}
#endif

#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
static int               s_ioControlCalls;
static Dcm_IoControlType s_lastIoControlType;
static uint16_t          s_lastIoControlDid;
static uint16_t          s_lastIoControlStateLen;
static uint8_t           s_lastIoControlState[8];

Std_ReturnType Dcm_IoControlHook(Dcm_OpStatusType opStatus, Dcm_IoControlType controlType,
                                 uint16_t did, const uint8_t *controlState,
                                 uint16_t stateLength, Dcm_NegativeResponseCodeType *nrc)
{
	uint16_t index;

	(void)opStatus;
	(void)nrc;
	s_ioControlCalls++;
	s_lastIoControlType = controlType;
	s_lastIoControlDid = did;
	s_lastIoControlStateLen = stateLength;
	(void)memset(s_lastIoControlState, 0, sizeof(s_lastIoControlState));
	for (index = 0u; (index < stateLength) && (index < sizeof(s_lastIoControlState)); index++)
	{
		s_lastIoControlState[index] = controlState[index];
	}
	return E_OK;
}
#endif

#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
static int     s_dtcSettingCalls;
static boolean s_lastDtcSettingOn;

void Dcm_DtcSettingHook(boolean on)
{
	s_dtcSettingCalls++;
	s_lastDtcSettingOn = on;
}
#endif

/* ============================ [ 服务表 / 总配置 ] ============================ */

static const Dcm_ServiceType s_services[] = {
	{
		SID_DIAGNOSTIC_SESSION_CONTROL,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspSessionControl,
		(const void *)&s_sesCtrlConfig,
	},
	{
		SID_READ_DATA_BY_IDENTIFIER,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL },
		Dcm_DspReadDataByIdentifier,
		(const void *)&s_readDidConfig,
	},
	{
		SID_SECURITY_ACCESS,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,                                        /* 0x27 必须 locked 可用 */
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspSecurityAccess,
		(const void *)&s_secConfig,
	},
	{
		SID_ROUTINE_CONTROL,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspRoutineControl,
		(const void *)&s_rtCtrlConfig,
	},
	{
		SID_TESTER_PRESENT,
		{ DCM_ANY_SESSION_MASK,
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspTesterPresent,
		NULL,
	},
#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
	{
		SID_COMMUNICATION_CONTROL,
		{ DCM_ANY_SESSION_MASK,                          /* 会话校验在服务内做，默认会话回 0x22 */
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspCommunicationControl,
		NULL,
	},
#endif
#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
	{
		SID_INPUT_OUTPUT_CONTROL,
		{ DCM_ANY_SESSION_MASK,                          /* DID 表决定会话/安全掩码 */
		  0x03u,
		  DCM_MISC_PHYSICAL },
		Dcm_DspInputOutputControl,
		NULL,
	},
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
	{
		SID_CONTROL_DTC_SETTING,
		{ DCM_ANY_SESSION_MASK,                          /* 会话校验在服务内做，默认会话回 0x22 */
		  0x03u,
		  DCM_MISC_PHYSICAL | DCM_MISC_FUNCTIONAL | DCM_MISC_SUB_FUNCTION },
		Dcm_DspControlDTCSetting,
		NULL,
	},
#endif
};

static const Dcm_ServiceTableType s_serviceTable = {
	s_services,
	(uint8_t)ARRAY_SIZE(s_services),
};

static const Dcm_ServiceTableType *const s_serviceTables[] = {
	&s_serviceTable,
};

/** @brief 计时（单位：主函数周期数；与 app 配置同量级，S3 取 500 拍便于断言） */
static const Dcm_TimingConfigType s_timing = {
	500u,    /* S3Server：500 拍 = 5 s（本用例按拍断言） */
	2u,      /* P2ServerAdjust */
	2u,      /* P2StarServerAdjust */
	5u,      /* P2ServerMax：50 ms */
	500u,    /* P2StarServerMax：5000 ms */
};

static const Dcm_DslDiagRespConfigType s_dslResp = {
	8u,      /* MaxNumRespPend */
};

static const Dcm_ChannelType s_channels[] = {
	{
		TST_TX_PDU_ID,
		DCM_PHYSICAL_REQUEST,
	},
	{
		/* 第二个逻辑诊断通道：只用于 DM-5 非 owner/交错回调用例，
		 * 项目实际拓扑只有一条通道（PduR path0=0）。 */
		TST_TX_PDU_ID2,
		DCM_PHYSICAL_REQUEST,
	},
};

/**
 * @brief 最小 Dcm 配置（字段顺序 = `Dcm_Priv.h` 的 `Dcm_Config_s`）
 * @note  只保留本用例开关组合下的字段；未开 ECU_RESET/USE_NVM，
 *        所以没有 reset 字段 / SecurityNvMBlkId。
 */
const Dcm_ConfigType Dcm_Config = {
	NULL,                                   /* ServiceVerificationFnc：不额外校验 */
	s_rxBuf,
	s_txBuf,
	(PduLengthType)sizeof(s_rxBuf),
	(PduLengthType)sizeof(s_txBuf),
	s_channels,
	(uint8_t)ARRAY_SIZE(s_channels),
	s_serviceTables,
	(uint8_t)ARRAY_SIZE(s_serviceTables),
	&s_timing,
	&s_dslResp,
	s_rDidCfgs,
	(uint8_t)ARRAY_SIZE(s_rDidCfgs),
#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL
	&s_rtCtrlConfig,                        /* rtCtrlConfig：一个测试例程 */
#endif
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	0u,                                     /* SecurityNumAttDelay */
	0u,                                     /* SecurityDelayTime */
#ifdef USE_NVM
	(NvM_BlockIdType)0xFFu,                 /* SecurityNvMBlkId（本用例未开 USE_NVM） */
#endif
#endif
};

/* ============================ [ 用例辅助 ] ============================ */

static void Tst_Reset(void)
{
	s_pduRTransmitCalls = 0;
	s_pduRLastId = 0u;
	s_pduRLastLen = 0u;
	s_pduRRet = E_OK;
	s_pduRReentrant = 0;
	s_pduRDataLen = 0u;
	(void)memset(s_pduRData, 0, sizeof(s_pduRData));

	s_detCount = 0;
	s_detModule = 0u;
	s_detApi = 0u;
	s_detError = 0u;

	s_sesChgCalls = 0;
	s_sesChgFrom = 0xFFu;
	s_sesChgTo = 0xFFu;
	s_sesChgTimeout = 0xFFu;
	s_sesChgPermCalls = 0;

	s_getSeedCalls = 0;
	s_compareKeyCalls = 0;
	(void)memset(s_lastKey, 0, sizeof(s_lastKey));

	s_vinPendRemaining = 0;
	s_vinReadCalls = 0;
	s_lastReadOpStatus = 0xFFu;
	s_partReadCalls = 0;

	s_routineStartCalls = 0;
	s_routineStopCalls = 0;
	s_routineResultCalls = 0;

#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
	s_comControlCalls = 0;
	s_lastComCtrlMode.controlType = 0xFFu;
	s_lastComCtrlMode.communicationType = 0xFFu;
#endif
#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
	s_ioControlCalls = 0;
	s_lastIoControlType = (Dcm_IoControlType)0xFFu;
	s_lastIoControlDid = 0u;
	s_lastIoControlStateLen = 0u;
	(void)memset(s_lastIoControlState, 0, sizeof(s_lastIoControlState));
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
	s_dtcSettingCalls = 0;
	s_lastDtcSettingOn = 0xFFu;
#endif

	Dcm_NvmSecurityAccess_Ram.AttemptCounter = 0u;
	Dcm_Init(NULL);
}

/**
 * @brief 模拟 CanTp 把一条完整请求交给 Dcm（SF 或多帧 FF/CF）
 * @return 1 = 已交给 Dcm；0 = 被 Dcm 拒绝
 */
static int Tst_FeedRequest(const uint8_t *data, PduLengthType len)
{
	PduInfoType info;
	PduLengthType bufferSize = 0u;
	PduLengthType offset;
	PduLengthType chunk;
	BufReq_ReturnType ret;

	info.SduDataPtr = (uint8_t *)data;
	info.MetaDataPtr = NULL;

	if (len <= 7u)
	{
		/* 单帧：CanTp 一次 StartOfReception + CopyRxData */
		info.SduLength = len;
		ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, len, &bufferSize);
		if (BUFREQ_OK != ret)
		{
			return 0;
		}
		ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
		if (BUFREQ_OK != ret)
		{
			Dcm_TpRxIndication((PduIdType)TST_CH, E_NOT_OK);
			return 0;
		}
		Dcm_TpRxIndication((PduIdType)TST_CH, E_OK);
		return 1;
	}

	/* 多帧：FF 载 6 字节，CF 每帧载 7 字节（LL_DL=8） */
	info.SduLength = 6u;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, len, &bufferSize);
	if (BUFREQ_OK != ret)
	{
		return 0;
	}
	ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
	if (BUFREQ_OK != ret)
	{
		Dcm_TpRxIndication((PduIdType)TST_CH, E_NOT_OK);
		return 0;
	}
	offset = 6u;
	while (offset < len)
	{
		chunk = len - offset;
		if (chunk > 7u)
		{
			chunk = 7u;
		}
		info.SduDataPtr = (uint8_t *)&data[offset];
		info.SduLength = chunk;
		ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
		if (BUFREQ_OK != ret)
		{
			Dcm_TpRxIndication((PduIdType)TST_CH, E_NOT_OK);
			return 0;
		}
		offset += chunk;
	}
	Dcm_TpRxIndication((PduIdType)TST_CH, E_OK);
	return 1;
}

static uint8_t      s_resp[128];
static PduLengthType s_respLen;

/**
 * @brief 模拟 CanTp 把 Dcm 响应取走并回发送确认
 * @note  单帧一次取完；多帧按 FF 6 字节 / CF 7 字节取，直到 available == 0。
 */
static void Tst_DrainResponse(void)
{
	PduInfoType info;
	PduLengthType available = 0u;
	PduLengthType offset = 0u;
	PduLengthType want;
	BufReq_ReturnType ret;

	s_respLen = 0u;
	(void)memset(s_resp, 0, sizeof(s_resp));

	if (0u == s_pduRLastLen)
	{
		return;
	}

	want = (s_pduRLastLen <= 7u) ? s_pduRLastLen : 6u;
	while (want > 0u)
	{
		info.SduDataPtr = &s_resp[offset];
		info.SduLength = want;
		info.MetaDataPtr = NULL;
		ret = Dcm_CopyTxData((PduIdType)TST_CH, &info, NULL, &available);
		if (BUFREQ_OK != ret)
		{
			break;
		}
		offset += want;
		if (0u == available)
		{
			break;
		}
		want = (available > 7u) ? 7u : available;
	}

	s_respLen = offset;
	Dcm_TpTxConfirmation((PduIdType)TST_CH, E_OK);
}

/** @brief 跑一拍 Dcm 主函数；若本拍有响应被 PduR 接受，立即模拟 CanTp 取走 */
static void Tst_Tick(void)
{
	int before = s_pduRTransmitCalls;

	s_respLen = 0u;
	(void)memset(s_resp, 0, sizeof(s_resp));
	Dcm_MainFunction();
	if (s_pduRTransmitCalls > before)
	{
		if (0 != s_pduRReentrant)
		{
			/* 响应已在 PduR_DcmTransmit 内被同步取走并确认 */
			s_respLen = s_pduRDataLen;
			(void)memcpy(s_resp, s_pduRData, sizeof(s_resp));
		}
		else if (E_OK == s_pduRRet)
		{
			Tst_DrainResponse();
		}
		else
		{
			/* 未受理：响应保持待重试，本拍不取数 */
		}
	}
}

/**
 * @brief 只跑主函数、不模拟 CanTp 取数（用于构造"发送进行中"的交错）
 * @note  下一拍再调 `Tst_Tick()`（s_pduRRet=E_OK）即可把响应取走/确认。
 */
static void Tst_TickNoDrain(void)
{
	s_respLen = 0u;
	(void)memset(s_resp, 0, sizeof(s_resp));
	Dcm_MainFunction();
}

static void Tst_TickN(int times)
{
	int i;

	for (i = 0; i < times; i++)
	{
		Tst_Tick();
	}
}

/** @brief 断言完整响应字节 */
static void CheckResp(const char *name, const uint8_t *expect, PduLengthType expectLen)
{
	int ok = (expectLen == s_respLen);
	PduLengthType index;

	if (ok)
	{
		ok = (0 == memcmp(s_resp, expect, (size_t)expectLen));
	}
	if (!ok)
	{
		(void)printf("  (响应实际: len=%u", (unsigned)s_respLen);
		for (index = 0u; (index < s_respLen) && (index < 24u); index++)
		{
			(void)printf(" %02X", (unsigned)s_resp[index]);
		}
		(void)printf(")\n");
	}
	Check(name, ok);
}

/* ============================ [ 用例 ] ============================ */

/** @brief A. 初始化 / 版本 / 会话与安全查询 / 传输层参数 DET */
static void Phase_InitAndApi(void)
{
	Std_VersionInfoType ver;
	Dcm_SesCtrlType ses;
	Dcm_SecLevelType level;
	PduIdType pduId;
	PduInfoType info;
	uint8_t req[2] = { 0x3Eu, 0x00u };
	PduLengthType bufferSize = 0u;
	BufReq_ReturnType ret;

	(void)printf("-- A. 初始化 / 版本 / 查询 API / 传输层 DET --\n");

	Tst_Reset();
	(void)memset(&ver, 0, sizeof(ver));
	Dcm_GetVersionInfo(&ver);
	CheckEq("版本 moduleID = MODULE_ID_DCM", (uint32_t)MODULE_ID_DCM,
	        (uint32_t)ver.moduleID);
	CheckEq("版本 2.0.0", 2u, (uint32_t)ver.sw_major_version);
	CheckEq("版本 minor = 0", 0u, (uint32_t)ver.sw_minor_version);
	CheckEq("版本 patch = 0", 0u, (uint32_t)ver.sw_patch_version);

	s_detCount = 0;
	Dcm_GetVersionInfo(NULL);
	CheckDet("GetVersionInfo(NULL) 上报 DCM_E_PARAM_POINTER（api=0x24）", 0x24u,
	         DCM_E_PARAM_POINTER);

	CheckEq("Init 后会话 = Default", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)(Dcm_GetContext()->currentSession));
	CheckEq("Init 后安全等级 = Locked", (uint32_t)DCM_SEC_LEV_LOCKED,
	        (uint32_t)(Dcm_GetContext()->currentLevel));

	Dcm_GetSesCtrlType(&ses);
	CheckEq("GetSesCtrlType 返回 Default", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)ses);
	Dcm_GetSecurityLevel(&level);
	CheckEq("GetSecurityLevel 返回 Locked", (uint32_t)DCM_SEC_LEV_LOCKED,
	        (uint32_t)level);

	CheckEq("SetSesCtrlType(0x00) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Dcm_SetSesCtrlType(0u));
	CheckEq("SetSesCtrlType(扩展) → E_OK", (uint32_t)E_OK,
	        (uint32_t)Dcm_SetSesCtrlType(DCM_EXTENDED_DIAGNOSTIC_SESSION));
	Dcm_GetSesCtrlType(&ses);
	CheckEq("SetSesCtrlType 后会话 = 扩展", (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION,
	        (uint32_t)ses);
	CheckEq("SetSesCtrlType 后 S3 = 500", 500u,
	        (uint32_t)(Dcm_GetContext()->timerS3Server));
	CheckEq("ResetToDefaultSession → E_OK", (uint32_t)E_OK,
	        (uint32_t)Dcm_ResetToDefaultSession());
	Dcm_GetSesCtrlType(&ses);
	CheckEq("ResetToDefaultSession 后会话 = Default", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)ses);

	CheckEq("SetSecurityLevel(Level1) → E_OK", (uint32_t)E_OK,
	        (uint32_t)Dcm_SetSecurityLevel(DCM_SEC_LEVEL1));
	Dcm_GetSecurityLevel(&level);
	CheckEq("SetSecurityLevel 后等级 = Level1", (uint32_t)DCM_SEC_LEVEL1,
	        (uint32_t)level);

	CheckEq("GetRxPduId(NULL) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Dcm_GetRxPduId(NULL));
	s_detCount = 0;
	(void)Dcm_GetRxPduId(NULL);
	CheckDet("GetRxPduId(NULL) 上报 DCM_E_PARAM_POINTER（api=0xF1）", 0xF1u,
	         DCM_E_PARAM_POINTER);
	CheckEq("GetRxPduId(有效) → E_OK", (uint32_t)E_OK,
	        (uint32_t)Dcm_GetRxPduId(&pduId));

	/* 传输层参数校验（USE_DET 打开时生效） */
	Tst_Reset();
	info.SduDataPtr = req;
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;

	s_detCount = 0;
	ret = Dcm_StartOfReception(2u, &info, 2u, &bufferSize);
	CheckEq("StartOfReception 非法通道 → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);
	CheckDet("StartOfReception 非法通道上报 DCM_E_PARAM（api=0x46）", 0x46u,
	         DCM_E_PARAM);

	s_detCount = 0;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, NULL, 2u, &bufferSize);
	CheckEq("StartOfReception 空 info → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);
	CheckDet("StartOfReception 空 info 上报 DCM_E_PARAM_POINTER（api=0x46）", 0x46u,
	         DCM_E_PARAM_POINTER);

	s_detCount = 0;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, 2u, NULL);
	CheckEq("StartOfReception 空 bufferSizePtr → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK, (uint32_t)ret);
	CheckDet("StartOfReception 空 bufferSizePtr 上报 DCM_E_PARAM_POINTER（api=0x46）",
	         0x46u, DCM_E_PARAM_POINTER);

	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info,
	                           (PduLengthType)(DCM_RX_BUF_SIZE + 1u), &bufferSize);
	CheckEq("StartOfReception 请求超缓冲 → BUFREQ_E_OVFL", (uint32_t)BUFREQ_E_OVFL,
	        (uint32_t)ret);
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, 0u, &bufferSize);
	CheckEq("StartOfReception 请求长度 0 → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK, (uint32_t)ret);

	ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
	CheckEq("CopyRxData 未开始接收 → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);

	s_detCount = 0;
	ret = Dcm_CopyTxData(2u, &info, NULL, &bufferSize);
	CheckEq("CopyTxData 非法通道 → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);
	CheckDet("CopyTxData 非法通道上报 DCM_E_PARAM（api=0x43）", 0x43u, DCM_E_PARAM);

	s_detCount = 0;
	ret = Dcm_CopyTxData((PduIdType)TST_CH, &info, NULL, NULL);
	CheckEq("CopyTxData 空 availableDataPtr → BUFREQ_E_NOT_OK",
	        (uint32_t)BUFREQ_E_NOT_OK, (uint32_t)ret);
	CheckDet("CopyTxData 空 availableDataPtr 上报 DCM_E_PARAM_POINTER（api=0x43）",
	         0x43u, DCM_E_PARAM_POINTER);

	ret = Dcm_CopyTxData((PduIdType)TST_CH, &info, NULL, &bufferSize);
	CheckEq("CopyTxData 无待发数据 → BUFREQ_E_NOT_OK", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);

	s_detCount = 0;
	Dcm_TpRxIndication(2u, E_OK);
	CheckDet("TpRxIndication 非法通道上报 DCM_E_PARAM（api=0x45）", 0x45u, DCM_E_PARAM);

	s_detCount = 0;
	Dcm_TpTxConfirmation(2u, E_OK);
	CheckDet("TpTxConfirmation 非法通道上报 DCM_E_PARAM（api=0x48）", 0x48u,
	         DCM_E_PARAM);
}

/** @brief B. 0x10 会话控制 */
static void Phase_SessionControl(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t reqProg[2] = { 0x10u, 0x02u };
	static const uint8_t reqDef[2] = { 0x10u, 0x01u };
	static const uint8_t reqBadSes[2] = { 0x10u, 0x12u };
	static const uint8_t reqBadLen[3] = { 0x10u, 0x03u, 0x00u };
	static const uint8_t expExt[6] = { 0x50u, 0x03u, 0x00u, 0x32u, 0x01u, 0xF4u };
	static const uint8_t expProg[6] = { 0x50u, 0x02u, 0x00u, 0x32u, 0x01u, 0xF4u };
	static const uint8_t expDef[6] = { 0x50u, 0x01u, 0x00u, 0x32u, 0x01u, 0xF4u };
	static const uint8_t expNrc12[3] = { 0x7Fu, 0x10u, 0x12u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x10u, 0x13u };
	Dcm_SesCtrlType ses;

	(void)printf("-- B. 0x10 会话控制 --\n");

	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	CheckResp("10 03 正响应 50 03 00 32 01 F4", expExt, 6u);
	CheckEq("10 03 会话切换通知 1 次", 1, s_sesChgCalls);
	CheckEq("10 03 切换 from Default", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)s_sesChgFrom);
	CheckEq("10 03 切换 to Extended", (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION,
	        (uint32_t)s_sesChgTo);
	CheckEq("10 03 切换不是超时", (uint32_t)FALSE, (uint32_t)s_sesChgTimeout);
	CheckEq("10 03 会话切换许可回调 1 次", 1, s_sesChgPermCalls);
	Dcm_GetSesCtrlType(&ses);
	CheckEq("10 03 后当前会话 = 扩展", (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION,
	        (uint32_t)ses);
	CheckEq("10 03 响应确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	CheckEq("响应走通道 0 的 PduR TxPduId", (uint32_t)TST_TX_PDU_ID,
	        (uint32_t)s_pduRLastId);
	CheckEq("10 03 后 S3 计时 = 499（500 装入本拍递减）", 499u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);

	Tst_FeedRequest(reqProg, 2u);
	Tst_Tick();
	CheckResp("10 02 编程会话正响应", expProg, 6u);
	Dcm_GetSesCtrlType(&ses);
	CheckEq("10 02 后当前会话 = 编程", (uint32_t)DCM_PROGRAMMING_SESSION,
	        (uint32_t)ses);

	Tst_Reset();
	(void)Tst_FeedRequest(reqDef, 2u);
	Tst_Tick();
	CheckResp("10 01 默认会话正响应", expDef, 6u);

	Tst_Reset();
	(void)Tst_FeedRequest(reqBadSes, 2u);
	Tst_Tick();
	CheckResp("10 12（会话不支持）→ 7F 10 12", expNrc12, 3u);

	Tst_Reset();
	(void)Tst_FeedRequest(reqBadLen, 3u);
	Tst_Tick();
	CheckResp("10 03 00（长度错）→ 7F 10 13", expNrc13, 3u);
	CheckEq("长度错请求不切换会话", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)Dcm_GetContext()->currentSession);
}

/** @brief C. 0x3E TesterPresent / 抑制正响应 / 3E 80 续 S3 */
static void Phase_TesterPresent(void)
{
	static const uint8_t req00[2] = { 0x3Eu, 0x00u };
	static const uint8_t req01[2] = { 0x3Eu, 0x01u };
	static const uint8_t reqLen[3] = { 0x3Eu, 0x00u, 0x00u };
	static const uint8_t reqExtSuppress[2] = { 0x10u, 0x83u };  /* 10 03 + 抑制位 */
	static const uint8_t req3e80[2] = { 0x3Eu, 0x80u };
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t exp7e00[2] = { 0x7Eu, 0x00u };
	static const uint8_t expNrc12[3] = { 0x7Fu, 0x3Eu, 0x12u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x3Eu, 0x13u };
	PduInfoType info;
	PduLengthType bufferSize = 0u;
	BufReq_ReturnType ret;

	(void)printf("-- C. 0x3E TesterPresent / 抑制位 / 3E 80 --\n");

	Tst_Reset();
	(void)Tst_FeedRequest(req00, 2u);
	Tst_Tick();
	CheckResp("3E 00 正响应 7E 00", exp7e00, 2u);
	CheckEq("3E 00 后 S3 = 499", 499u, (uint32_t)Dcm_GetContext()->timerS3Server);

	Tst_Reset();
	(void)Tst_FeedRequest(req01, 2u);
	Tst_Tick();
	CheckResp("3E 01（子功能不支持）→ 7F 3E 12", expNrc12, 3u);

	Tst_Reset();
	(void)Tst_FeedRequest(reqLen, 3u);
	Tst_Tick();
	CheckResp("3E 00 00（长度错）→ 7F 3E 13", expNrc13, 3u);

	/* 抑制正响应位：10 83 = 10 03 + 0x80，只切会话不应答 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExtSuppress, 2u);
	Tst_Tick();
	CheckEq("抑制正响应：10 83 不调用 PduR 发送", 0, s_pduRTransmitCalls);
	CheckEq("抑制正响应：会话仍切到扩展", (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION,
	        (uint32_t)Dcm_GetContext()->currentSession);
	CheckEq("抑制正响应：S3 仍装载 499", 499u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);

	/* 3E 80：默认会话只回 BUFREQ_E_BUSY，不启动 S3 */
	Tst_Reset();
	info.SduDataPtr = (uint8_t *)req3e80;
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, 2u, &bufferSize);
	CheckEq("默认会话 3E 80 → BUFREQ_E_BUSY", (uint32_t)BUFREQ_E_BUSY, (uint32_t)ret);
	CheckEq("默认会话 3E 80 不启动 S3", 0u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);
	CheckEq("3E 80 后接收状态仍 IDLE", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->rxBufferState);

	/* 扩展会话 3E 80：只续 S3，不上交请求 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	Tst_TickN(100);
	CheckEq("S3 从 499 递减 100 拍 = 399", 399u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);
	info.SduDataPtr = (uint8_t *)req3e80;
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, 2u, &bufferSize);
	CheckEq("扩展会话 3E 80 → BUFREQ_E_BUSY", (uint32_t)BUFREQ_E_BUSY, (uint32_t)ret);
	CheckEq("扩展会话 3E 80 续 S3 回 500", 500u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);
	{
		int txBefore = s_pduRTransmitCalls;

		Tst_Tick();
		CheckEq("3E 80 不产生请求/响应（本拍无新发送）", (uint32_t)txBefore,
		        (uint32_t)s_pduRTransmitCalls);
	}
}

/** @brief D. 0x22 读 DID（单/多 DID、未知 DID、长度错、多帧请求） */
static void Phase_ReadDID(void)
{
	static const uint8_t reqF190[3] = { 0x22u, 0xF1u, 0x90u };
	static const uint8_t reqF187[3] = { 0x22u, 0xF1u, 0x87u };
	static const uint8_t reqMultiDid[5] = { 0x22u, 0xF1u, 0x90u, 0xF1u, 0x87u };
	static const uint8_t reqUnknown[3] = { 0x22u, 0x31u, 0x01u };
	static const uint8_t reqNoDid[1] = { 0x22u };
	static const uint8_t reqOdd[2] = { 0x22u, 0xF1u };
	static const uint8_t reqBig[9] = { 0x22u, 0xF1u, 0x90u, 0xF1u, 0x87u,
	                                  0xF1u, 0x90u, 0xF1u, 0x87u };
	static const uint8_t expUnknown[3] = { 0x7Fu, 0x22u, 0x31u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x22u, 0x13u };
	uint8_t expect[65];
	uint8_t *pos;
	uint16_t dids[4];
	uint16_t index;
	uint16_t did;

	(void)printf("-- D. 0x22 读 DID --\n");

	/* F190 VIN：响应 20 字节，走多帧发送 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqF190, 3u);
	Tst_Tick();
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	CheckResp("22 F1 90 → 62 F1 90 + VIN（20 字节多帧）", expect, 20u);
	CheckEq("F190 读回调调用 1 次", 1, s_vinReadCalls);
	CheckEq("F190 首读 opStatus = DCM_INITIAL", (uint32_t)DCM_INITIAL,
	        (uint32_t)s_lastReadOpStatus);
	CheckEq("响应确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);

	/* F187 零件号：响应 14 字节 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqF187, 3u);
	Tst_Tick();
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x87u;
	(void)memcpy(&expect[3], s_partNumber, sizeof(s_partNumber));
	CheckResp("22 F1 87 → 62 F1 87 + 零件号（14 字节）", expect, 14u);
	CheckEq("F187 读回调调用 1 次", 1, s_partReadCalls);

	/* 多 DID：两个 DID 一次读，响应 33 字节 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqMultiDid, 5u);
	Tst_Tick();
	pos = expect;
	*pos++ = 0x62u;
	*pos++ = 0xF1u;
	*pos++ = 0x90u;
	(void)memcpy(pos, s_vin, sizeof(s_vin));
	pos += sizeof(s_vin);
	*pos++ = 0xF1u;
	*pos++ = 0x87u;
	(void)memcpy(pos, s_partNumber, sizeof(s_partNumber));
	pos += sizeof(s_partNumber);
	CheckResp("22 F1 90 F1 87 → 两个 DID 顺序拼接（33 字节）", expect,
	          (PduLengthType)(pos - expect));
	CheckEq("多 DID：F190 读 1 次", 1, s_vinReadCalls);
	CheckEq("多 DID：F187 读 1 次", 1, s_partReadCalls);

	/* 未知 DID → NRC 0x31 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqUnknown, 3u);
	Tst_Tick();
	CheckResp("22 31 01（未知 DID）→ 7F 22 31", expUnknown, 3u);

	/* 长度错：DID 列表为空 / 半截 DID */
	Tst_Reset();
	(void)Tst_FeedRequest(reqNoDid, 1u);
	Tst_Tick();
	CheckResp("22（无 DID）→ 7F 22 13", expNrc13, 3u);

	Tst_Reset();
	(void)Tst_FeedRequest(reqOdd, 2u);
	Tst_Tick();
	CheckResp("22 F1（半截 DID）→ 7F 22 13", expNrc13, 3u);

	/* 9 字节请求走 FF/CF 接收，4 个 DID 响应 65 字节 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqBig, 9u);
	Tst_Tick();
	dids[0] = 0xF190u;
	dids[1] = 0xF187u;
	dids[2] = 0xF190u;
	dids[3] = 0xF187u;
	pos = expect;
	*pos++ = 0x62u;
	for (index = 0u; index < 4u; index++)
	{
		did = dids[index];
		*pos++ = (uint8_t)(did >> 8u);
		*pos++ = (uint8_t)(did & 0xFFu);
		if (0xF190u == did)
		{
			(void)memcpy(pos, s_vin, sizeof(s_vin));
			pos += sizeof(s_vin);
		}
		else
		{
			(void)memcpy(pos, s_partNumber, sizeof(s_partNumber));
			pos += sizeof(s_partNumber);
		}
	}
	CheckResp("多帧请求（9 字节 FF/CF）→ 4 DID 响应 65 字节", expect,
	          (PduLengthType)(pos - expect));
	CheckEq("多帧请求：F190 读 2 次", 2, s_vinReadCalls);
	CheckEq("多帧请求：F187 读 2 次", 2, s_partReadCalls);
}

/** @brief E. 响应挂起：P2 到期发 0x78，续做后返回正响应 */
static void Phase_Pending0x78(void)
{
	static const uint8_t req[3] = { 0x22u, 0xF1u, 0x90u };
	static const uint8_t exp78[3] = { 0x7Fu, 0x22u, 0x78u };
	uint8_t expect[20];

	(void)printf("-- E. 响应挂起（P2 到期发 0x78）--\n");

	Tst_Reset();
	s_vinPendRemaining = 3;   /* 连续 3 拍报 pending：跨过 P2(3 拍) 后才完成 */
	(void)Tst_FeedRequest(req, 3u);

	Tst_Tick();
	CheckEq("Pending 首拍：无响应", 0, s_pduRTransmitCalls);
	CheckEq("Pending 首拍：P2 剩余 2 拍", 2u,
	        (uint32_t)Dcm_GetContext()->timerP2Server);
	Tst_Tick();
	CheckEq("Pending 第 2 拍：无响应", 0, s_pduRTransmitCalls);
	CheckEq("Pending 第 2 拍：P2 剩余 1 拍", 1u,
	        (uint32_t)Dcm_GetContext()->timerP2Server);
	Tst_Tick();
	CheckEq("Pending 第 3 拍：P2 到期调用 PduR 发送", 1, s_pduRTransmitCalls);
	CheckResp("Pending 第 3 拍：0x78 否定响应 7F 22 78", exp78, 3u);
	CheckEq("Pending：respPendCnt = 1", 1u,
	        (uint32_t)Dcm_GetContext()->respPendCnt);
	CheckEq("Pending：0x78 确认后 responsePending 清零",
	        (uint32_t)DCM_NO_RESPONSE_PENDING,
	        (uint32_t)Dcm_GetContext()->responsePending);

	/* 0x78 发出后下一拍续做服务 */
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	Tst_Tick();
	CheckResp("Pending：续做后返回正响应 62 F1 90 + VIN", expect, 20u);
	CheckEq("Pending：读回调共调用 4 次", 4, s_vinReadCalls);
	CheckEq("Pending：续做时 opStatus = DCM_PENDING", (uint32_t)DCM_PENDING,
	        (uint32_t)s_lastReadOpStatus);
	CheckEq("Pending：正响应确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);

	/* R2 回归：长挂起（Boot 擦除/写 Flash）可远超 S3=500 拍。挂起期间 S3
	 * 必须暂停，不能被 0x78 续命、也不能自己走完把会话打回默认（否则 Boot
	 * 会在刷写中途退出刷写模式）。最终响应后 S3 重新装载。 */
	{
		static const uint8_t ext[2] = { 0x10u, 0x03u };
		uint32_t s3Hold;
		uint32_t tick;

		Tst_Reset();
		(void)Tst_FeedRequest(ext, 2u);
		Tst_Tick();
		s_vinPendRemaining = 600;
		(void)Tst_FeedRequest(req, 3u);
		Tst_Tick();
		s3Hold = (uint32_t)Dcm_GetContext()->timerS3Server;
		for (tick = 0u; tick < 520u; tick++)
		{
			Tst_Tick();
		}
		CheckEq("长挂起 520 拍：S3 暂停（值不变）", s3Hold,
		        (uint32_t)Dcm_GetContext()->timerS3Server);
		CheckEq("长挂起 520 拍：会话仍为扩展", (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION,
		        (uint32_t)Dcm_GetContext()->currentSession);

		s_vinPendRemaining = 0;
		Tst_Tick();
		expect[0] = 0x62u;
		expect[1] = 0xF1u;
		expect[2] = 0x90u;
		(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
		CheckResp("长挂起结束：返回正响应", expect, 20u);
		CheckEq("长挂起结束：S3 重新装载并递减到 499", 499u,
		        (uint32_t)Dcm_GetContext()->timerS3Server);

		for (tick = 0u; tick < 500u; tick++)
		{
			Tst_Tick();
		}
		CheckEq("长挂起结束：S3 到期回默认会话", (uint32_t)DCM_DEFAULT_SESSION,
		        (uint32_t)Dcm_GetContext()->currentSession);
	}
}

/** @brief F. 0x27 安全访问 */
static void Phase_SecurityAccess(void)
{
	static const uint8_t reqSeed[2] = { 0x27u, 0x01u };
	static const uint8_t reqKeyBad[6] = { 0x27u, 0x02u, 0x11u, 0x22u, 0x33u, 0x44u };
	static const uint8_t reqKeyOk[6] = { 0x27u, 0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu };
	static const uint8_t reqLevel2[2] = { 0x27u, 0x03u };
	static const uint8_t reqSeedLen[3] = { 0x27u, 0x01u, 0x00u };
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t expSeed[6] = { 0x67u, 0x01u, 0x11u, 0x22u, 0x33u, 0x44u };
	static const uint8_t expKey[2] = { 0x67u, 0x02u };
	static const uint8_t expNrc7e[3] = { 0x7Fu, 0x27u, 0x7Eu };
	static const uint8_t expNrc12[3] = { 0x7Fu, 0x27u, 0x12u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x27u, 0x13u };
	static const uint8_t expNrc24[3] = { 0x7Fu, 0x27u, 0x24u };
	Dcm_SecLevelType level;

	(void)printf("-- F. 0x27 安全访问 --\n");

	/* 默认会话请求种子 → 0x7E（子功能在当前会话不支持） */
	Tst_Reset();
	(void)Tst_FeedRequest(reqSeed, 2u);
	Tst_Tick();
	CheckResp("默认会话 27 01 → 7F 27 7E", expNrc7e, 3u);
	CheckEq("默认会话被拒时不调用取种子回调", 0, s_getSeedCalls);

	/* 扩展会话种子 → 固定种子 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqSeed, 2u);
	Tst_Tick();
	CheckResp("扩展会话 27 01 → 67 01 11 22 33 44", expSeed, 6u);
	CheckEq("取种子回调调用 1 次", 1, s_getSeedCalls);
	CheckEq("请求种子后安全等级仍 Locked", (uint32_t)DCM_SEC_LEV_LOCKED,
	        (uint32_t)Dcm_GetContext()->currentLevel);

	/* sendKey：任意 4 字节通过 */
	(void)Tst_FeedRequest(reqKeyOk, 6u);
	Tst_Tick();
	CheckResp("扩展会话 27 02 + 任意 Key → 67 02", expKey, 2u);
	CheckEq("校验 Key 回调调用 1 次", 1, s_compareKeyCalls);
	Check("Key 原样交给回调", (0xAAu == s_lastKey[0]) && (0xDDu == s_lastKey[3]));
	Dcm_GetSecurityLevel(&level);
	CheckEq("Key 通过后安全等级 = Level1", (uint32_t)DCM_SEC_LEVEL1,
	        (uint32_t)level);

	/* 未先请求种子直接 sendKey → 0x24 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqKeyBad, 6u);
	Tst_Tick();
	CheckResp("未请求种子直接 27 02 → 7F 27 24", expNrc24, 3u);

	/* 未知安全等级子功能 27 03 → 0x12 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqLevel2, 2u);
	Tst_Tick();
	CheckResp("27 03（未知等级）→ 7F 27 12", expNrc12, 3u);

	/* requestSeed 长度错 27 01 00 → 0x13 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqSeedLen, 3u);
	Tst_Tick();
	CheckResp("27 01 00（长度错）→ 7F 27 13", expNrc13, 3u);
}

/** @brief G. 未知 SID */
static void Phase_UnknownSid(void)
{
	static const uint8_t req11[2] = { 0x11u, 0x01u };   /* 本用例未开 ECUReset */
	static const uint8_t reqAA[1] = { 0xAAu };
	static const uint8_t expNrc11[3] = { 0x7Fu, 0x11u, 0x11u };
	static const uint8_t expNrcAA[3] = { 0x7Fu, 0xAAu, 0x11u };

	(void)printf("-- G. 未知 SID --\n");

	Tst_Reset();
	(void)Tst_FeedRequest(req11, 2u);
	Tst_Tick();
	CheckResp("0x11 未配置 → 7F 11 11", expNrc11, 3u);

	Tst_Reset();
	(void)Tst_FeedRequest(reqAA, 1u);
	Tst_Tick();
	CheckResp("0xAA 未知服务 → 7F AA 11", expNrcAA, 3u);

	CheckEq("未知 SID 响应确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
}

/** @brief H. S3 = 500 拍超时回默认会话 */
static void Phase_S3Timeout(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t req3e[2] = { 0x3Eu, 0x00u };
	Dcm_SesCtrlType ses;

	(void)printf("-- H. S3 超时回默认会话 --\n");

	/* 10 03 后保持 498 拍仍在扩展，第 499 拍超时 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	CheckEq("S3 起始 = 499", 499u, (uint32_t)Dcm_GetContext()->timerS3Server);
	Tst_TickN(498);
	Dcm_GetSesCtrlType(&ses);
	CheckEq("S3 未到期（498 拍）仍在扩展会话",
	        (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION, (uint32_t)ses);
	CheckEq("S3 未到期时无切换通知", 1, s_sesChgCalls);   /* 只有 10 03 那次 */
	Tst_Tick();
	Dcm_GetSesCtrlType(&ses);
	CheckEq("S3 到期回默认会话", (uint32_t)DCM_DEFAULT_SESSION, (uint32_t)ses);
	CheckEq("S3 到期触发会话切换通知 2 次", 2, s_sesChgCalls);
	CheckEq("S3 超时切换 from 扩展",
	        (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION, (uint32_t)s_sesChgFrom);
	CheckEq("S3 超时切换 to 默认", (uint32_t)DCM_DEFAULT_SESSION,
	        (uint32_t)s_sesChgTo);
	CheckEq("S3 超时切换标记 timeout=TRUE", (uint32_t)TRUE,
	        (uint32_t)s_sesChgTimeout);

	/* 请求会重开 S3：先跑 100 拍再发 3E 00，再跑 398 拍仍不超时 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	Tst_TickN(100);
	(void)Tst_FeedRequest(req3e, 2u);
	Tst_Tick();
	CheckEq("请求续 S3：3E 00 后 S3 = 499", 499u,
	        (uint32_t)Dcm_GetContext()->timerS3Server);
	Tst_TickN(398);
	Dcm_GetSesCtrlType(&ses);
	CheckEq("请求续 S3：再跑 398 拍仍在扩展（合计已超 500）",
	        (uint32_t)DCM_EXTENDED_DIAGNOSTIC_SESSION, (uint32_t)ses);
}

/** @brief I. 响应发送重试 / 拒发 / 确认后状态释放 */
static void Phase_ResponseRetry(void)
{
	static const uint8_t req[2] = { 0x3Eu, 0x00u };
	static const uint8_t exp[2] = { 0x7Eu, 0x00u };

	(void)printf("-- I. 响应发送忙重试 / 状态释放 --\n");

	/* PduR 忙：E_BUSY 与 CanTp 实际返回的 E_NOT_OK 都按"未受理"逐拍重试 */
	Tst_Reset();
	s_pduRRet = E_BUSY;
	(void)Tst_FeedRequest(req, 2u);
	Tst_Tick();
	CheckEq("PduR 忙：本拍调用发送 1 次", 1, s_pduRTransmitCalls);
	CheckEq("PduR 忙：响应未被取走", 0u, (uint32_t)s_respLen);
	CheckEq("PduR 忙：txBuffer 保持 FULL 待重试", (uint32_t)DCM_BUFFER_FULL,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	s_pduRRet = E_NOT_OK;   /* CanTp 忙实际返回 E_NOT_OK（不是 E_BUSY） */
	Tst_Tick();
	CheckEq("PduR 忙(E_NOT_OK)：第 2 拍仍保持待重试", (uint32_t)DCM_BUFFER_FULL,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	CheckEq("PduR 忙：累计调用发送 2 次", 2, s_pduRTransmitCalls);
	s_pduRRet = E_OK;
	Tst_Tick();
	CheckEq("PduR 忙：下一拍重发 1 次", 3, s_pduRTransmitCalls);
	CheckResp("PduR 忙恢复后正响应 7E 00", exp, 2u);
	CheckEq("重发确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	CheckEq("重发确认后 rxBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->rxBufferState);

	/* 状态释放后同一会话可继续收请求 */
	(void)Tst_FeedRequest(req, 2u);
	Tst_Tick();
	CheckResp("状态释放后再发 3E 00 正常响应", exp, 2u);

	/* PduR 持续拒发（E_NOT_OK）：重试到 DCM_TX_RETRY_MAX 后放弃，避免死循环 */
	Tst_Reset();
	s_pduRRet = E_NOT_OK;
	(void)Tst_FeedRequest(req, 2u);
	Tst_Tick();
	CheckEq("PduR 拒发：第 1 拍调用发送 1 次", 1, s_pduRTransmitCalls);
	CheckEq("PduR 拒发：响应保持待重试（不立即丢）", (uint32_t)DCM_BUFFER_FULL,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	Tst_TickN(4);   /* 第 2..5 拍：到预算上限 */
	CheckEq("PduR 拒发：5 拍后放弃并释放 txBuffer", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	CheckEq("PduR 拒发：共调用发送 5 次（预算上限）", 5, s_pduRTransmitCalls);
	s_pduRRet = E_OK;
	(void)Tst_FeedRequest(req, 2u);
	Tst_Tick();
	CheckResp("PduR 拒发后下一条请求正常响应", exp, 2u);
}

/** @brief J. R2 并发交错：同步取数+确认、迟到确认、DM-5 非 owner 回调 */
static void Phase_Interleave(void)
{
	static const uint8_t req3e[2] = { 0x3Eu, 0x00u };
	static const uint8_t reqVin[3] = { 0x22u, 0xF1u, 0x90u };
	static const uint8_t reqBig[9] = { 0x22u, 0xF1u, 0x90u, 0xF1u, 0x87u,
	                                   0xF1u, 0x90u, 0xF1u, 0x87u };
	static const uint8_t exp3e[2] = { 0x7Eu, 0x00u };
	uint8_t expect[20];
	PduInfoType info;
	PduLengthType bufferSize = 0u;
	PduLengthType foreignBufferSize = 0u;
	BufReq_ReturnType ret;

	(void)printf("-- J. 并发交错 / DM-5 非 owner 回调 --\n");

	/* 1) CanTp 在 PduR_DcmTransmit 内同步取数并确认（真 CanTp 的重入路径） */
	Tst_Reset();
	s_pduRReentrant = 1;
	(void)Tst_FeedRequest(reqVin, 3u);
	Tst_Tick();
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	CheckResp("重入：PduR 内同步取数+确认仍得到完整 VIN 响应", expect, 20u);
	CheckEq("重入：发送确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	CheckEq("重入：请求处理完后 rxBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->rxBufferState);

	/* 2) 响应发送中又收到新请求：新请求先入 rxBuffer，不能污染已组好的响应 */
	Tst_Reset();
	(void)Tst_FeedRequest(req3e, 2u);
	Tst_TickNoDrain();   /* 响应已交给 PduR（txBuffer=PROVIDED），CanTp 还没取走 */
	CheckEq("交错：响应发送中 txBuffer=PROVIDED", (uint32_t)DCM_BUFFER_PROVIDED,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	(void)Tst_FeedRequest(reqVin, 3u);   /* 同通道新请求可以先进 rxBuffer */
	CheckEq("交错：新请求已进 rxBuffer", (uint32_t)DCM_BUFFER_FULL,
	        (uint32_t)Dcm_GetContext()->rxBufferState);
	Tst_DrainResponse();                 /* 老响应 7E 00 先发完 */
	CheckResp("交错：先发完的是老响应 7E 00", exp3e, 2u);
	Tst_Tick();                          /* 下一拍处理新请求 */
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	CheckResp("交错：后续新请求响应 SID 正确（62 F1 90 + VIN）", expect, 20u);

	/* 3) DM-5 接收方向：非 owner（另一通道）的 CopyRxData/TpRxIndication 不能
	 *    清掉 owner 正在进行的接收会话。 */
	Tst_Reset();
	info.SduDataPtr = (uint8_t *)reqBig;
	info.SduLength = 6u;
	info.MetaDataPtr = NULL;
	ret = Dcm_StartOfReception((PduIdType)TST_CH, &info, 9u, &bufferSize);
	CheckEq("DM-5 RX：owner StartOfReception 受理", (uint32_t)BUFREQ_OK, (uint32_t)ret);
	ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
	CheckEq("DM-5 RX：owner 首帧拷贝", (uint32_t)BUFREQ_OK, (uint32_t)ret);
	CheckEq("DM-5 RX：owner 首帧后 RxIndex=6", 6u,
	        (uint32_t)Dcm_GetContext()->RxIndex);

	info.SduDataPtr = (uint8_t *)&reqBig[6];
	info.SduLength = 3u;
	ret = Dcm_CopyRxData((PduIdType)TST_CH2, &info, &foreignBufferSize);
	CheckEq("DM-5 RX：非 owner CopyRxData 被拒", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);
	CheckEq("DM-5 RX：非 owner 回调后 owner 状态仍 PROVIDED",
	        (uint32_t)DCM_BUFFER_PROVIDED, (uint32_t)Dcm_GetContext()->rxBufferState);
	CheckEq("DM-5 RX：非 owner 回调后 RxIndex 不变", 6u,
	        (uint32_t)Dcm_GetContext()->RxIndex);

	Dcm_TpRxIndication((PduIdType)TST_CH2, E_OK);
	CheckEq("DM-5 RX：非 owner TpRxIndication 不清 owner 会话",
	        (uint32_t)DCM_BUFFER_PROVIDED, (uint32_t)Dcm_GetContext()->rxBufferState);

	ret = Dcm_CopyRxData((PduIdType)TST_CH, &info, &bufferSize);
	CheckEq("DM-5 RX：owner 收尾 CF", (uint32_t)BUFREQ_OK, (uint32_t)ret);
	Dcm_TpRxIndication((PduIdType)TST_CH, E_OK);
	Tst_Tick();
	CheckEq("DM-5 RX：owner 完整结束后得到 65 字节响应", 65u, (uint32_t)s_respLen);
	CheckEq("DM-5 RX：响应确认后 rxBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->rxBufferState);

	/* 4) DM-5 发送方向：非 owner 的 CopyTxData/TpTxConfirmation 不能释放
	 *    owner 正在发送的响应。 */
	Tst_Reset();
	(void)Tst_FeedRequest(req3e, 2u);
	Tst_TickNoDrain();
	CheckEq("DM-5 TX：响应发送中 txBuffer=PROVIDED", (uint32_t)DCM_BUFFER_PROVIDED,
	        (uint32_t)Dcm_GetContext()->txBufferState);
	info.SduDataPtr = &s_resp[0];
	info.SduLength = 2u;
	info.MetaDataPtr = NULL;
	foreignBufferSize = 0u;
	ret = Dcm_CopyTxData((PduIdType)TST_CH2, &info, NULL, &foreignBufferSize);
	CheckEq("DM-5 TX：非 owner CopyTxData 被拒", (uint32_t)BUFREQ_E_NOT_OK,
	        (uint32_t)ret);
	CheckEq("DM-5 TX：非 owner 取数后 owner 状态仍 PROVIDED",
	        (uint32_t)DCM_BUFFER_PROVIDED, (uint32_t)Dcm_GetContext()->txBufferState);
	Dcm_TpTxConfirmation((PduIdType)TST_CH2, E_OK);
	CheckEq("DM-5 TX：非 owner 确认不释放 owner 响应",
	        (uint32_t)DCM_BUFFER_PROVIDED, (uint32_t)Dcm_GetContext()->txBufferState);
	Tst_DrainResponse();
	CheckResp("DM-5 TX：owner 响应完整 7E 00", exp3e, 2u);
	CheckEq("DM-5 TX：owner 确认后 txBuffer 释放", (uint32_t)DCM_BUFFER_IDLE,
	        (uint32_t)Dcm_GetContext()->txBufferState);
}

/** @brief K. R2 0x78 发送忙重试 / 预算耗尽后继续服务 */
static void Phase_PendingBusyRetry(void)
{
	static const uint8_t req[3] = { 0x22u, 0xF1u, 0x90u };
	static const uint8_t exp78[3] = { 0x7Fu, 0x22u, 0x78u };
	uint8_t expect[20];

	(void)printf("-- K. R2 0x78 忙重试 / 预算耗尽 --\n");

	/* 1) 0x78 第一次发送遇到 E_NOT_OK（CanTp 忙）：保持 PENDING 并在下一拍重试 */
	Tst_Reset();
	s_vinPendRemaining = 3;
	(void)Tst_FeedRequest(req, 3u);
	Tst_Tick();
	CheckEq("0x78 忙：首拍服务挂起、P2=2", 2u,
	        (uint32_t)Dcm_GetContext()->timerP2Server);
	Tst_Tick();
	s_pduRRet = E_NOT_OK;
	Tst_Tick();   /* P2 到期，0x78 发送失败 */
	CheckEq("0x78 忙：第 1 次发送尝试", 1, s_pduRTransmitCalls);
	CheckEq("0x78 忙：失败后回到 PENDING 待重试",
	        (uint32_t)DCM_RESPONSE_PENDING,
	        (uint32_t)Dcm_GetContext()->responsePending);
	Tst_Tick();   /* 重试仍失败 */
	CheckEq("0x78 忙：第 2 次尝试", 2, s_pduRTransmitCalls);
	s_pduRRet = E_OK;
	Tst_Tick();   /* 重试成功，0x78 被取走 */
	CheckResp("0x78 忙：重试成功后发出 7F 22 78", exp78, 3u);
	Tst_Tick();   /* 继续服务 */
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	CheckResp("0x78 忙恢复后最终正响应不丢", expect, 20u);

	/* 2) 0x78 持续发不出去：到 DCM_TX_RETRY_MAX 后放弃 0x78，服务继续推进 */
	Tst_Reset();
	s_vinPendRemaining = 3;
	(void)Tst_FeedRequest(req, 3u);
	Tst_Tick();   /* 服务挂起，P2=2 */
	Tst_Tick();   /* P2=1 */
	s_pduRRet = E_NOT_OK;
	Tst_TickN(5); /* 5 拍：0x78 重试到预算上限 */
	CheckEq("0x78 预算：5 次尝试后放弃", 5, s_pduRTransmitCalls);
	CheckEq("0x78 预算：responsePending 清零",
	        (uint32_t)DCM_NO_RESPONSE_PENDING,
	        (uint32_t)Dcm_GetContext()->responsePending);
	s_pduRRet = E_OK;
	Tst_Tick();   /* 服务继续并返回正响应 */
	expect[0] = 0x62u;
	expect[1] = 0xF1u;
	expect[2] = 0x90u;
	(void)memcpy(&expect[3], s_vin, sizeof(s_vin));
	CheckResp("0x78 预算耗尽后服务仍能返回正响应", expect, 20u);
}

/** @brief L. R2 例程复位：10 xx / SetSesCtrlType 停止运行中的例程 */
static void Phase_RoutineSessionReset(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t reqDef[2] = { 0x10u, 0x01u };
	static const uint8_t reqStart[4] = { 0x31u, 0x01u, 0xFFu, 0x00u };
	static const uint8_t reqStop[4] = { 0x31u, 0x02u, 0xFFu, 0x00u };
	static const uint8_t reqUnknown[4] = { 0x31u, 0x01u, 0x12u, 0x34u };
	static const uint8_t expStart[4] = { 0x71u, 0x01u, 0xFFu, 0x00u };
	static const uint8_t expStop[4] = { 0x71u, 0x02u, 0xFFu, 0x00u };
	static const uint8_t expNrc31[3] = { 0x7Fu, 0x31u, 0x31u };

	(void)printf("-- L. R2 例程会话复位 --\n");

	/* 扩展会话启动例程 → 10 01 切回默认会话时必须停止例程 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqStart, 4u);
	Tst_Tick();
	CheckResp("31 01 FF00 正响应 71 01 FF 00", expStart, 4u);
	CheckEq("31 01：Start 回调 1 次", 1, s_routineStartCalls);
	CheckEq("31 01：例程状态 STARTED", (uint32_t)DCM_ROUTINE_STATE_STARTED,
	        (uint32_t)s_routineCtx.state);

	(void)Tst_FeedRequest(reqStop, 4u);
	Tst_Tick();
	CheckResp("31 02 FF00 正响应 71 02 FF 00", expStop, 4u);
	CheckEq("31 02：Stop 回调 1 次", 1, s_routineStopCalls);
	CheckEq("31 02：例程状态 IDLE", (uint32_t)DCM_ROUTINE_STATE_IDLE,
	        (uint32_t)s_routineCtx.state);

	/* 再启动，然后 10 01 会话切换 → DspInit 停止例程 */
	(void)Tst_FeedRequest(reqStart, 4u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqDef, 2u);
	Tst_Tick();
	CheckEq("10 01 会话切换：Stop 回调被调用（2 次）", 2, s_routineStopCalls);
	CheckEq("10 01 会话切换：例程状态 IDLE", (uint32_t)DCM_ROUTINE_STATE_IDLE,
	        (uint32_t)s_routineCtx.state);

	/* SetSesCtrlType（App 主动切会话）同样停止例程 */
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqStart, 4u);
	Tst_Tick();
	CheckEq("SetSesCtrlType 前例程 STARTED", (uint32_t)DCM_ROUTINE_STATE_STARTED,
	        (uint32_t)s_routineCtx.state);
	(void)Dcm_SetSesCtrlType(DCM_DEFAULT_SESSION);
	CheckEq("SetSesCtrlType 切默认会话：Stop 回调 3 次", 3, s_routineStopCalls);
	CheckEq("SetSesCtrlType 后例程状态 IDLE", (uint32_t)DCM_ROUTINE_STATE_IDLE,
	        (uint32_t)s_routineCtx.state);

	/* 未配置例程 → 0x31 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqUnknown, 4u);
	Tst_Tick();
	CheckResp("31 01 12 34（未配置例程）→ 7F 31 31", expNrc31, 3u);
}

/** @brief M. R2 空指针 DET 校验（与 Dcm_GetRxPduId 一致） */
static void Phase_ApiNullDet(void)
{
	(void)printf("-- M. R2 空指针 DET --\n");

	Tst_Reset();
	CheckEq("GetSesCtrlType(NULL) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Dcm_GetSesCtrlType(NULL));
	CheckDet("GetSesCtrlType(NULL) 上报 DCM_E_PARAM_POINTER（api=0x06）", 0x06u,
	         DCM_E_PARAM_POINTER);

	s_detCount = 0;
	CheckEq("GetSecurityLevel(NULL) → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)Dcm_GetSecurityLevel(NULL));
	CheckDet("GetSecurityLevel(NULL) 上报 DCM_E_PARAM_POINTER（api=0x0D）", 0x0Du,
	         DCM_E_PARAM_POINTER);
}

#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
/** @brief N1. 0x28 CommunicationControl 框架 */
static void Phase_CommunicationControl(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t reqDefault[3] = { 0x28u, 0x00u, 0x01u };
	static const uint8_t reqEnable[3] = { 0x28u, 0x00u, 0x01u };
	static const uint8_t reqDisableTx[3] = { 0x28u, 0x01u, 0x02u };
	static const uint8_t reqDisable[3] = { 0x28u, 0x02u, 0x01u };
	static const uint8_t reqBadSub[3] = { 0x28u, 0x04u, 0x01u };
	static const uint8_t reqBadType[3] = { 0x28u, 0x00u, 0x04u };
	static const uint8_t reqShort[2] = { 0x28u, 0x00u };
	static const uint8_t reqSuppress[3] = { 0x28u, 0x80u, 0x01u };
	static const uint8_t expDefault[3] = { 0x7Fu, 0x28u, 0x22u };
	static const uint8_t expEnable[2] = { 0x68u, 0x00u };
	static const uint8_t expDisableTx[2] = { 0x68u, 0x01u };
	static const uint8_t expDisable[2] = { 0x68u, 0x02u };
	static const uint8_t expNrc12[3] = { 0x7Fu, 0x28u, 0x12u };
	static const uint8_t expNrc31[3] = { 0x7Fu, 0x28u, 0x31u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x28u, 0x13u };

	(void)printf("-- N1. 0x28 CommunicationControl --\n");

	/* 默认会话 → NRC 0x22（CVA 行为），钩子不调用 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqDefault, 3u);
	Tst_Tick();
	CheckResp("0x28 默认会话 → 7F 28 22", expDefault, 3u);
	CheckEq("0x28 默认会话被拒：不调用项目钩子", 0, s_comControlCalls);

	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqEnable, 3u);
	Tst_Tick();
	CheckResp("0x28 00 01（扩展会话）→ 68 00", expEnable, 2u);
	CheckEq("0x28：钩子调用 1 次", 1, s_comControlCalls);
	CheckEq("0x28：记录 controlType=0x00", 0x00u,
	        (uint32_t)s_lastComCtrlMode.controlType);
	CheckEq("0x28：记录 communicationType=0x01", 0x01u,
	        (uint32_t)s_lastComCtrlMode.communicationType);

	(void)Tst_FeedRequest(reqDisableTx, 3u);
	Tst_Tick();
	CheckResp("0x28 01 02 → 68 01", expDisableTx, 2u);
	CheckEq("0x28：钩子记录 controlType=0x01", 0x01u,
	        (uint32_t)s_lastComCtrlMode.controlType);

	Tst_Reset();
	s_lastComCtrlMode.controlType = 0xFFu;
	(void)Tst_FeedRequest(reqEnable, 3u);   /* 默认会话 */
	Tst_Tick();
	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqDisable, 3u);
	Tst_Tick();
	CheckResp("0x28 02 01 → 68 02", expDisable, 2u);
	CheckEq("0x28：模式已记录为激活", (uint32_t)TRUE,
	        (uint32_t)Dcm_GetContext()->comControlActive);

	(void)Tst_FeedRequest(reqBadSub, 3u);
	Tst_Tick();
	CheckResp("0x28 04 01（非法子功能）→ 7F 28 12", expNrc12, 3u);

	(void)Tst_FeedRequest(reqBadType, 3u);
	Tst_Tick();
	CheckResp("0x28 00 04（非法 communicationType）→ 7F 28 31", expNrc31, 3u);

	(void)Tst_FeedRequest(reqShort, 2u);
	Tst_Tick();
	CheckResp("0x28 00（长度错）→ 7F 28 13", expNrc13, 3u);

	/* 抑制正响应位：28 80 01 → 等价 28 00 01，只调钩子不应答 */
	{
		int txBefore = s_pduRTransmitCalls;
		int hookBefore = s_comControlCalls;

		(void)Tst_FeedRequest(reqSuppress, 3u);
		Tst_Tick();
		CheckEq("0x28 抑制正响应：不调用 PduR 发送", txBefore, s_pduRTransmitCalls);
		CheckEq("0x28 抑制正响应：钩子仍被调用 1 次", hookBefore + 1,
		        s_comControlCalls);
	}

	/* 会话切回默认：DspInit 恢复通信控制（controlType=0x00） */
	(void)Dcm_SetSesCtrlType(DCM_DEFAULT_SESSION);
	CheckEq("0x28 会话切默认：恢复通信控制钩子被调用", (uint32_t)FALSE,
	        (uint32_t)Dcm_GetContext()->comControlActive);
	CheckEq("0x28 会话切默认：恢复模式 controlType=0x00", 0x00u,
	        (uint32_t)s_lastComCtrlMode.controlType);
}
#endif /* DCM_USE_SERVICE_COMMUNICATION_CONTROL */

#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
/** @brief N2. 0x2F InputOutputControlByIdentifier 框架 */
static void Phase_InputOutputControl(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t reqReturn[4] = { 0x2Fu, 0xF0u, 0x92u, 0x00u };
	static const uint8_t reqShort[5] = { 0x2Fu, 0xF0u, 0x92u, 0x03u, 0x05u };
	static const uint8_t reqShortLen[4] = { 0x2Fu, 0xF0u, 0x92u, 0x03u };
	static const uint8_t reqUnknownDid[4] = { 0x2Fu, 0x12u, 0x34u, 0x00u };
	static const uint8_t reqBadCtrl[4] = { 0x2Fu, 0xF0u, 0x92u, 0x01u };
	static const uint8_t expDefault[3] = { 0x7Fu, 0x2Fu, 0x31u };
	static const uint8_t expReturn[4] = { 0x6Fu, 0xF0u, 0x92u, 0x00u };
	static const uint8_t expShort[5] = { 0x6Fu, 0xF0u, 0x92u, 0x03u, 0x05u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x2Fu, 0x13u };
	static const uint8_t expNrc31[3] = { 0x7Fu, 0x2Fu, 0x31u };

	(void)printf("-- N2. 0x2F InputOutputControl --\n");

	/* 默认会话 → DID 会话掩码不允许 → 0x31 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqReturn, 4u);
	Tst_Tick();
	CheckResp("0x2F 默认会话（DID 仅扩展会话）→ 7F 2F 31", expDefault, 3u);

	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqReturn, 4u);
	Tst_Tick();
	CheckResp("0x2F F092 00 returnControlToECU → 6F F0 92 00", expReturn, 4u);
	CheckEq("0x2F：钩子调用 1 次", 1, s_ioControlCalls);
	CheckEq("0x2F：钩子 controlType=0x00", 0x00u, (uint32_t)s_lastIoControlType);
	CheckEq("0x2F：钩子 controlState 长度 0", 0u,
	        (uint32_t)s_lastIoControlStateLen);

	(void)Tst_FeedRequest(reqShort, 5u);
	Tst_Tick();
	CheckResp("0x2F F092 03 05 shortAdjustment → 6F F0 92 03 05", expShort, 5u);
	CheckEq("0x2F：钩子 controlType=0x03", 0x03u, (uint32_t)s_lastIoControlType);
	CheckEq("0x2F：钩子收到控制状态 0x05", 0x05u,
	        (uint32_t)s_lastIoControlState[0]);
	CheckEq("0x2F：钩子收到 DID F092", 0xF092u, (uint32_t)s_lastIoControlDid);

	(void)Tst_FeedRequest(reqShortLen, 4u);
	Tst_Tick();
	CheckResp("0x2F 03 缺控制状态（长度错）→ 7F 2F 13", expNrc13, 3u);

	(void)Tst_FeedRequest(reqUnknownDid, 4u);
	Tst_Tick();
	CheckResp("0x2F 未知 DID → 7F 2F 31", expNrc31, 3u);

	(void)Tst_FeedRequest(reqBadCtrl, 4u);
	Tst_Tick();
	CheckResp("0x2F 01 resetToDefault（未支持）→ 7F 2F 31", expNrc31, 3u);
}
#endif /* DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL */

#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
/** @brief N3. 0x85 ControlDTCSetting 框架 */
static void Phase_ControlDtcSetting(void)
{
	static const uint8_t reqExt[2] = { 0x10u, 0x03u };
	static const uint8_t reqDef[2] = { 0x10u, 0x01u };
	static const uint8_t reqDefault[2] = { 0x85u, 0x01u };
	static const uint8_t reqOn[2] = { 0x85u, 0x01u };
	static const uint8_t reqOff[2] = { 0x85u, 0x02u };
	static const uint8_t reqBad[2] = { 0x85u, 0x03u };
	static const uint8_t reqShort[1] = { 0x85u };
	static const uint8_t expDefault[3] = { 0x7Fu, 0x85u, 0x22u };
	static const uint8_t expOn[2] = { 0xC5u, 0x01u };
	static const uint8_t expOff[2] = { 0xC5u, 0x02u };
	static const uint8_t expNrc12[3] = { 0x7Fu, 0x85u, 0x12u };
	static const uint8_t expNrc13[3] = { 0x7Fu, 0x85u, 0x13u };

	(void)printf("-- N3. 0x85 ControlDTCSetting --\n");

	/* 默认会话 → 0x22，钩子不调用 */
	Tst_Reset();
	(void)Tst_FeedRequest(reqDefault, 2u);
	Tst_Tick();
	CheckResp("0x85 默认会话 → 7F 85 22", expDefault, 3u);
	CheckEq("0x85 默认会话被拒：不调用项目钩子", 0, s_dtcSettingCalls);

	(void)Tst_FeedRequest(reqExt, 2u);
	Tst_Tick();
	(void)Tst_FeedRequest(reqOff, 2u);
	Tst_Tick();
	CheckResp("0x85 02（暂停记录）→ C5 02", expOff, 2u);
	CheckEq("0x85 02：钩子调用 1 次", 1, s_dtcSettingCalls);
	CheckEq("0x85 02：钩子参数 FALSE", (uint32_t)FALSE, (uint32_t)s_lastDtcSettingOn);
	CheckEq("0x85 02：记录 DTC 记录已暂停", (uint32_t)TRUE,
	        (uint32_t)Dcm_GetContext()->dtcSettingDisabled);

	(void)Tst_FeedRequest(reqOn, 2u);
	Tst_Tick();
	CheckResp("0x85 01（恢复记录）→ C5 01", expOn, 2u);
	CheckEq("0x85 01：钩子参数 TRUE", (uint32_t)TRUE, (uint32_t)s_lastDtcSettingOn);
	CheckEq("0x85 01：记录 DTC 记录已恢复", (uint32_t)FALSE,
	        (uint32_t)Dcm_GetContext()->dtcSettingDisabled);

	(void)Tst_FeedRequest(reqBad, 2u);
	Tst_Tick();
	CheckResp("0x85 03（非法子功能）→ 7F 85 12", expNrc12, 3u);

	(void)Tst_FeedRequest(reqShort, 1u);
	Tst_Tick();
	CheckResp("0x85（长度错）→ 7F 85 13", expNrc13, 3u);

	/* 暂停记录后切回默认会话：DspInit 恢复 DTC 记录 */
	(void)Tst_FeedRequest(reqOff, 2u);
	Tst_Tick();
	CheckEq("0x85 会话切换前已暂停", (uint32_t)TRUE,
	        (uint32_t)Dcm_GetContext()->dtcSettingDisabled);
	(void)Tst_FeedRequest(reqDef, 2u);
	Tst_Tick();
	CheckEq("0x85 会话切默认：恢复 DTC 记录", (uint32_t)FALSE,
	        (uint32_t)Dcm_GetContext()->dtcSettingDisabled);
	CheckEq("0x85 会话切默认：钩子收到 TRUE", (uint32_t)TRUE,
	        (uint32_t)s_lastDtcSettingOn);
}
#endif /* DCM_USE_SERVICE_CONTROL_DTC_SETTING */

int main(void)
{
	(void)printf("== like_as host test: Dcm (real Dcm*.c, minimal config + PduR stub) ==\n");

	Phase_InitAndApi();
	Phase_SessionControl();
	Phase_TesterPresent();
	Phase_ReadDID();
	Phase_Pending0x78();
	Phase_SecurityAccess();
	Phase_UnknownSid();
	Phase_S3Timeout();
	Phase_ResponseRetry();
	Phase_Interleave();
	Phase_PendingBusyRetry();
	Phase_RoutineSessionReset();
	Phase_ApiNullDet();
#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
	Phase_CommunicationControl();
#endif
#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
	Phase_InputOutputControl();
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
	Phase_ControlDtcSetting();
#endif

	(void)printf("-- dcm: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
