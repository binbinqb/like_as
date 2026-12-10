/**
 * @file    Dcm_Priv.h
 * @brief   Dcm 内部契约：配置表、运行上下文、内部接口
 *
 * @details 本文件只给 Dcm 模块与 `Dcm_Cfg.c` 使用。配置表的字段名/顺序
 *          与现有两镜像配置**保持兼容**（P2 冻结配置契约，P4 配置工具
 *          接管时再统一重构）；运行上下文是本实现私有，可自由演进。
 *
 *          @section DCM_PRIV_BUFFER 缓冲区约定
 *          - `rxBuffer[0]` = 请求 SID，`reqData = &rxBuffer[1]`；
 *          - `txBuffer[0]` = 响应 SID，`resData = &txBuffer[1]`；
 *          - 响应最大数据长度 = `txBufferSize - 1`。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef DCM_PRIV_H
#define DCM_PRIV_H

#include "Dcm.h"
#include "NvM.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_DCM
#endif

#define DCM_INVALID_PDU_ID          ((PduIdType)-1)

/* ============================ [ 会话/安全掩码 ] ============================ */

/* @SWS_Dcm_00978 */
#define DCM_DFTS_MASK               (0x01u)
#define DCM_PRGS_MASK               (0x02u)
#define DCM_EXTDS_MASK              (0x04u)
#define DCM_SSDS_MASK               (0x08u)
#define DCM_ANY_SESSION_MASK        (0xFFu)

/* @SWS_Dcm_00977 */
#define DCM_SEC_LOCKED_MASK         (0x01u)
#define DCM_SEC_LEVEL1_MASK         (0x02u)
#define DCM_SEC_LEVEL2_MASK         (0x04u)
#define DCM_SEC_LEVEL3_MASK         (0x08u)
#define DCM_SEC_LEVEL4_MASK         (0x10u)
#define DCM_SEC_LEVEL5_MASK         (0x20u)
#define DCM_SEC_LEVEL6_MASK         (0x40u)
#define DCM_SEC_LEVEL7_MASK         (0x80u)
#define DCM_ANY_SECURITY_MASK       (0xFFu)

/* ============================ [ SID ] ============================ */

#define SID_DIAGNOSTIC_SESSION_CONTROL          0x10u
#define SID_ECU_RESET                           0x11u
#define SID_CLEAR_DIAGNOSTIC_INFORMATION        0x14u
#define SID_READ_DTC_INFORMATION                0x19u
#define SID_READ_DATA_BY_IDENTIFIER             0x22u
#define SID_SECURITY_ACCESS                     0x27u
#define SID_WRITE_DATA_BY_IDENTIFIER            0x2Eu
#define SID_ROUTINE_CONTROL                     0x31u
#define SID_REQUEST_DOWNLOAD                    0x34u
#define SID_REQUEST_UPLOAD                      0x35u
#define SID_TRANSFER_DATA                       0x36u
#define SID_REQUEST_TRANSFER_EXIT               0x37u
#define SID_TESTER_PRESENT                      0x3Eu

#define SID_NEGATIVE_RESPONSE                   0x7Fu
#define SUPPRESS_POS_RESP_BIT                   0x80u
#define SID_RESPONSE_BIT                        0x40u

/* 请求寻址类型：物理/功能 */
#define DCM_PHYSICAL_REQUEST            (0u)
#define DCM_FUNCTIONAL_REQUEST          (1u)

/* 正响应抑制标志 */
#define DCM_NOT_SUPRESS_POSITIVE_RESPONCE  (0u)
#define DCM_SUPRESS_POSITIVE_RESPONCE      (1u)

/* 请求类型掩码（SesSecAccess.miscMask 的位） */
#define DCM_MISC_PHYSICAL                       0x01u
#define DCM_MISC_FUNCTIONAL                     0x02u
#define DCM_MISC_SUB_FUNCTION                   0x04u

/* ============================ [ 缓冲区/响应状态 ] ============================ */

enum
{
	DCM_BUFFER_IDLE = 0,
	DCM_BUFFER_PROVIDED,
	DCM_BUFFER_FULL,
	DCM_BUFFER_DEAD
};

#define DCM_NO_RESPONSE_PENDING         0u
#define DCM_RESPONSE_PENDING            1u
#define DCM_RESPONSE_PENDING_PROVIDED   2u
#define DCM_RESPONSE_PENDING_TXING      3u

/* ============================ [ 类型：服务回调 ] ============================ */

typedef struct Dcm_Service_s Dcm_ServiceType;

/** @brief 服务实现函数：返回 E_OK/挂起/失败，NRC 由服务填写 */
typedef Std_ReturnType (*Dcm_DspServiceFncType)(Dcm_MsgContextType *msgContext,
                                                Dcm_NegativeResponseCodeType *nrc);

/** @brief 会话切换许可回调 */
typedef Std_ReturnType (*Dcm_CallbackGetSesChgPermissionFncType)(
	Dcm_SesCtrlType sesCtrlTypeActive, Dcm_SesCtrlType sesCtrlTypeNew,
	Dcm_NegativeResponseCodeType *nrc);

/** @brief 请求种子回调（@SWS_Dcm_91003） */
typedef Std_ReturnType (*Dcm_CallbackGetSeedFncType)(uint8_t *seed,
                                                     Dcm_NegativeResponseCodeType *errorCode);

/** @brief 校验密钥回调（@SWS_Dcm_91004） */
typedef Std_ReturnType (*Dcm_CallbackCompareKeyFncType)(
	const uint8_t *key, Dcm_NegativeResponseCodeType *errorCode);

/** @brief DID 读回调 */
typedef Std_ReturnType (*Dcm_CallbackReadDidFncType)(Dcm_OpStatusType opStatus, uint8_t *data,
                                                     uint16_t length,
                                                     Dcm_NegativeResponseCodeType *errorCode);

/** @brief DID 写回调 */
typedef Std_ReturnType (*Dcm_CallbackWriteDidFncType)(Dcm_OpStatusType opStatus, uint8_t *data,
                                                      uint16_t length,
                                                      Dcm_NegativeResponseCodeType *errorCode);

/** @brief 例程控制回调（Start/Stop/RequestResult 共用形状） */
typedef Std_ReturnType (*Dcm_RoutineFncType)(const uint8_t *dataIn, Dcm_OpStatusType opStatus,
                                             uint8_t *dataOut, uint16_t *currentDataLength,
                                             Dcm_NegativeResponseCodeType *errorCode);

/** @brief 0x34 请求下载回调（@SWS_Dcm_00754） */
typedef Std_ReturnType (*Dcm_ProcessRequestDownloadFncType)(
	Dcm_OpStatusType opStatus, uint8_t dataFormatIdentifier, uint8_t memoryIdentifier,
	uint32_t memoryAddress, uint32_t memorySize, uint32_t *blockLength,
	Dcm_NegativeResponseCodeType *errorCode);

/** @brief 0x36 写数据回调（@SWS_Dcm_91071） */
typedef Dcm_ReturnWriteMemoryType (*Dcm_ProcessTransferDataWriteFncType)(
	Dcm_OpStatusType opStatus, uint8_t memoryIdentifier, uint32_t memoryAddress,
	uint32_t memorySize, const Dcm_RequestDataArrayType memoryData,
	Dcm_NegativeResponseCodeType *errorCode);

/** @brief 0x36 读数据回调（本工程不用上传方向） */
typedef Dcm_ReturnReadMemoryType (*Dcm_ProcessTransferDataReadFncType)(
	Dcm_OpStatusType opStatus, uint8_t memoryIdentifier, uint32_t memoryAddress,
	uint32_t memorySize, Dcm_RequestDataArrayType memoryData,
	Dcm_NegativeResponseCodeType *errorCode);

/** @brief 0x37 退出传输回调（@SWS_Dcm_00755） */
typedef Std_ReturnType (*Dcm_ProcessRequestTransferExitFncType)(
	Dcm_OpStatusType opStatus, Dcm_NegativeResponseCodeType *errorCode);

/** @brief 0x11 复位许可回调 */
typedef Std_ReturnType (*Dcm_GetEcuResetPermissionFncType)(
	Dcm_OpStatusType opStatus, Dcm_NegativeResponseCodeType *errorCode);

/** @brief 服务接入前置校验（可选，配置为 NULL 表示不校验） */
typedef Std_ReturnType (*Dcm_ServiceVerificationFncType)(
	PduIdType rxPduId, uint8_t *payload, PduLengthType length,
	Dcm_NegativeResponseCodeType *nrc);

/* ============================ [ 类型：配置表 ] ============================ */

/** @brief 会话/安全/请求类型访问掩码 */
typedef struct
{
	uint8_t sessionMask;
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	uint8_t securityMask;
#endif
	uint8_t miscMask;
} Dcm_SesSecAccessType;

/** @brief 服务表项 */
struct Dcm_Service_s
{
	uint8_t                SID;
	Dcm_SesSecAccessType   SesSecAccess;
	Dcm_DspServiceFncType  dspServiceFnc;
	P2CONST(void, AUTOMATIC, DCM_CONST) config;
};

/** @brief 服务表 */
typedef struct
{
	P2CONST(Dcm_ServiceType, AUTOMATIC, DCM_CONST) services;
	uint8_t numOfServices;
} Dcm_ServiceTableType;

/** @brief 0x10 配置 */
typedef struct
{
	Dcm_CallbackGetSesChgPermissionFncType GetSesChgPermissionFnc;
	P2CONST(Dcm_SesCtrlType, AUTOMATIC, DCM_CONST) sesCtrls;
	uint8_t numOfSesCtrls;
} Dcm_SessionControlConfigType;

/** @brief 0x27 单个安全等级配置 */
typedef struct
{
	Dcm_CallbackGetSeedFncType    GetSeedFnc;
	Dcm_CallbackCompareKeyFncType CompareKeyFnc;
	Dcm_SecLevelType              secLevel;
	uint8_t                       seedSize;
	uint8_t                       keySize;
	uint8_t                       sessionMask;
} Dcm_SecLevelConfigType;

/** @brief 0x27 配置 */
typedef struct
{
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) secLevelConfig;
	uint8_t numOfSesLevels;
} Dcm_SecurityAccessConfigType;

/** @brief 0x22 单个 DID 配置 */
typedef struct
{
	uint16_t                     id;
	uint16_t                     length;
	Dcm_CallbackReadDidFncType   readDIdFnc;
	Dcm_SesSecAccessType         SesSecAccess;
#ifdef DCM_USE_READ_DID_WITH_DYNAMIC_LENGTH
	uint8_t                      bDynamicLength;
#endif
} Dcm_rDIDConfigType;

/** @brief 0x22 单个 DID 上下文 */
typedef struct
{
	Dcm_OpStatusType opStatus;
} Dcm_ReadDIDContextType;

/** @brief 0x22 DID 索引项 */
typedef struct
{
	Dcm_ReadDIDContextType *context;
	P2CONST(Dcm_rDIDConfigType, AUTOMATIC, DCM_CONST) rDID;
} Dcm_ReadDIDType;

/** @brief 0x22 配置 */
typedef struct
{
	P2CONST(Dcm_ReadDIDType, AUTOMATIC, DCM_CONST) DIDs;
	uint8_t numOfDIDs;
} Dcm_ReadDIDConfigType;

/** @brief 0x2E 单个 DID 配置 */
typedef struct
{
	uint16_t                    id;
	uint16_t                    length;
	Dcm_CallbackWriteDidFncType writeDIdFnc;
	Dcm_SesSecAccessType        SesSecAccess;
} Dcm_WriteDIDType;

/** @brief 0x2E 配置 */
typedef struct
{
	P2CONST(Dcm_WriteDIDType, AUTOMATIC, DCM_CONST) DIDs;
	uint8_t numOfDIDs;
} Dcm_WriteDIDConfigType;

/** @brief 0x19 单个子功能配置 */
typedef struct
{
	Dcm_DspServiceFncType subFnc;
	Dcm_SesSecAccessType  SesSecAccess;
	uint8_t               type;
} Dcm_ReadDTCSubFunctionConfigType;

/** @brief 0x19 配置 */
typedef struct
{
	P2CONST(Dcm_ReadDTCSubFunctionConfigType, AUTOMATIC, DCM_CONST) subFunctions;
	uint8_t numOfSubFunctions;
} Dcm_ReadDTCInfoConfigType;

/* 例程运行状态 */
#define DCM_ROUTINE_STATE_IDLE      (0u)
#define DCM_ROUTINE_STATE_STARTED   (1u)

/** @brief 例程运行上下文 */
typedef struct
{
	uint8_t state;
} Dcm_RoutineControlContextType;

/** @brief 0x31 单个例程配置 */
typedef struct
{
	Dcm_RoutineControlContextType *context;
	Dcm_RoutineFncType             StartRoutineFnc;
	Dcm_RoutineFncType             StopRoutineFnc;
	Dcm_RoutineFncType             RequestResultRoutineFnc;
	uint16_t                       id;
	Dcm_SesSecAccessType           SesSecAccess;
} Dcm_RoutineControlType;

/** @brief 0x31 配置 */
typedef struct
{
	P2CONST(Dcm_RoutineControlType, AUTOMATIC, DCM_CONST) rtCtrls;
	uint8_t numOfRtCtrls;
} Dcm_RoutineControlConfigType;

/** @brief 0x34 配置 */
typedef struct
{
	Dcm_ProcessRequestDownloadFncType ProcessRequestDownloadFnc;
} Dcm_RequestDownloadConfigType;

/** @brief 0x36 配置 */
typedef struct
{
	Dcm_ProcessTransferDataWriteFncType WriteFnc;
	Dcm_ProcessTransferDataReadFncType  ReadFnc;
} Dcm_TransferDataConfigType;

/** @brief 0x37 配置 */
typedef struct
{
	Dcm_ProcessRequestTransferExitFncType TransferExitFnc;
} Dcm_TransferExitConfigType;

/** @brief 0x11 配置 */
typedef struct
{
	Dcm_GetEcuResetPermissionFncType GetEcuResetPermissionFnc;
	uint16_t delay;
} Dcm_EcuResetConfigType;

/** @brief 诊断通道 */
typedef struct
{
	PduIdType TxPduId;
	uint8_t   reqType;
} Dcm_ChannelType;

/** @brief 诊断计时（单位：主函数周期数） */
typedef struct
{
	uint16_t S3Server;
	uint16_t P2ServerAdjust;
	uint16_t P2StarServerAdjust;
	uint16_t P2ServerMax;
	uint16_t P2StarServerMax;
} Dcm_TimingConfigType;

/** @brief 响应挂起次数上限（@ECUC_Dcm_00693） */
typedef struct
{
	uint8_t MaxNumRespPend;
} Dcm_DslDiagRespConfigType;

/* ============================ [ 类型：运行上下文（本实现私有） ] ============================ */

/** @brief 刷写传输状态 */
typedef enum
{
	DCM_UDT_IDLE_STATE = 0,
	DCM_UDT_UPLOAD_STATE,
	DCM_UDT_DOWNLOAD_STATE
} Dcm_UDTStateType;

/** @brief 刷写传输上下文 */
typedef struct
{
	Dcm_UDTStateType state;
	uint32_t         memoryAddress;
	uint32_t         memorySize;
	uint32_t         offset;
	uint8_t          blockSequenceCounter;
} Dcm_UDTType;

/** @brief Dcm 运行上下文 */
typedef struct
{
	PduIdType    curPduId;
	PduLengthType RxTpSduLength;
	PduLengthType RxIndex;
	PduLengthType TxTpSduLength;
	PduLengthType TxIndex;
	uint16_t     timerS3Server;
	uint16_t     timerP2Server;
	uint8_t      respPendCnt;
	uint8_t      currentSID;
	Dcm_SesCtrlType currentSession;
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	Dcm_SecLevelType currentLevel;
	Dcm_SecLevelType requestLevel;
	uint16_t         securityDelayTimer;
#endif
	uint8_t rxBufferState;
	uint8_t txBufferState;
	Dcm_OpStatusType opStatus;
	P2CONST(Dcm_ServiceType, AUTOMATIC, DCM_CONST) curService;
	Dcm_MsgContextType msgContext;
	uint8_t responsePending;
	Dcm_UDTType UDTData;
#ifdef DCM_USE_SERVICE_ECU_RESET
	uint8_t  resetType;
	uint16_t timer2Reset;
#endif
} Dcm_ContextType;

/** @brief Dcm 配置总表（字段顺序与现有 Dcm_Cfg.c 兼容，勿改） */
struct Dcm_Config_s
{
	Dcm_ServiceVerificationFncType ServiceVerificationFnc;
	uint8_t *rxBuffer;
	uint8_t *txBuffer;
	PduLengthType rxBufferSize;
	PduLengthType txBufferSize;
	P2CONST(Dcm_ChannelType, AUTOMATIC, DCM_CONST) channles;
	uint8_t numOfChls;
	P2CONST(Dcm_ServiceTableType *const, AUTOMATIC, DCM_CONST) serviceTables;
	uint8_t numOfServiceTables;
	P2CONST(Dcm_TimingConfigType, AUTOMATIC, DCM_CONST) timing;
	P2CONST(Dcm_DslDiagRespConfigType, AUTOMATIC, DCM_CONST) dslDisgResp;
	P2CONST(Dcm_rDIDConfigType, AUTOMATIC, DCM_CONST) rDIDs;
	uint8_t numOfrDIDs;
#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL
	P2CONST(Dcm_RoutineControlConfigType, AUTOMATIC, DCM_CONST) rtCtrlConfig;
#endif
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
	uint8_t SecurityNumAttDelay;
	uint16_t SecurityDelayTime;
#ifdef USE_NVM
	NvM_BlockIdType SecurityNvMBlkId;
#endif
#endif
};

/* ============================ [ 内部接口 ] ============================ */

Dcm_ContextType *Dcm_GetContext(void);
P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) Dcm_GetConfig(void);

/* 会话/安全检查 */
void Dcm_DslInit(void);
void Dcm_DspInit(void);
void Dcm_DslMainFunction(void);
Std_ReturnType Dcm_DslIsSessionSupported(Dcm_SesCtrlType sesCtrl, uint8_t sesMask);
Std_ReturnType Dcm_DslServiceSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) sesSecAccess,
	Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dcm_DslServiceSubFuncSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) sesSecAccess,
	Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dcm_DslServiceDIDSesSecPhyFuncCheck(
	Dcm_ContextType *context, P2CONST(Dcm_SesSecAccessType, AUTOMATIC, DCM_CONST) sesSecAccess,
	Dcm_NegativeResponseCodeType *nrc);

/* 响应收尾 */
void Dcm_DslProcessingDone(Dcm_ContextType *context,
                           P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config,
                           Dcm_NegativeResponseCodeType nrc);

/* 0x27 安全访问子流程 */
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
Std_ReturnType Dcm_DslSecurityAccessRequestSeed(
	Dcm_MsgContextType *msgContext,
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) secLevelConfig,
	Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dcm_DslSecurityAccessCompareKey(
	Dcm_MsgContextType *msgContext,
	P2CONST(Dcm_SecLevelConfigType, AUTOMATIC, DCM_CONST) secLevelConfig,
	Dcm_NegativeResponseCodeType *nrc);
#endif

/* 服务分发 */
P2CONST(Dcm_ServiceTableType, AUTOMATIC, DCM_CONST)
Dcm_GetActiveServiceTable(Dcm_ContextType *context,
                          P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) config);

/* 服务实现（配置表引用的符号） */
Std_ReturnType Dcm_DspSessionControl(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc);
#ifdef DCM_USE_SERVICE_SECURITY_ACCESS
Std_ReturnType Dcm_DspSecurityAccess(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_ROUTINE_CONTROL
Std_ReturnType Dcm_DspRoutineControl(Dcm_MsgContextType *msgContext,
                                     Dcm_NegativeResponseCodeType *nrc);
#endif
Std_ReturnType Dcm_DspRequestDownload(Dcm_MsgContextType *msgContext,
                                      Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dcm_DspTransferData(Dcm_MsgContextType *msgContext,
                                   Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dcm_DspRequestTransferExit(Dcm_MsgContextType *msgContext,
                                          Dcm_NegativeResponseCodeType *nrc);
#ifdef DCM_USE_SERVICE_ECU_RESET
Std_ReturnType Dcm_DspEcuReset(Dcm_MsgContextType *msgContext,
                               Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_READ_DATA_BY_IDENTIFIER
Std_ReturnType Dcm_DspReadDataByIdentifier(Dcm_MsgContextType *msgContext,
                                           Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_WRITE_DATA_BY_IDENTIFIER
Std_ReturnType Dcm_DspWriteDataByIdentifier(Dcm_MsgContextType *msgContext,
                                            Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_TESTER_PRESENT
Std_ReturnType Dcm_DspTesterPresent(Dcm_MsgContextType *msgContext,
                                    Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_CLEAR_DIAGNOSTIC_INFORMATION
Std_ReturnType Dcm_DspClearDTC(Dcm_MsgContextType *msgContext,
                               Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_READ_DTC_INFORMATION
Std_ReturnType Dcm_DspReadDTCInformation(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dem_DspReportNumberOfDTCByStatusMask(Dcm_MsgContextType *msgContext,
                                                    Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dem_DspReportDTCByStatusMask(Dcm_MsgContextType *msgContext,
                                            Dcm_NegativeResponseCodeType *nrc);
Std_ReturnType Dem_DspReportSupportedDTC(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc);
#endif

/* 会话切换通知（弱符号，配置可选覆盖） */
void Dcm_SessionChangeIndication(Dcm_SesCtrlType sesCtrlTypeActive,
                                 Dcm_SesCtrlType sesCtrlTypeNew, boolean timeout);

#endif /* DCM_PRIV_H */
