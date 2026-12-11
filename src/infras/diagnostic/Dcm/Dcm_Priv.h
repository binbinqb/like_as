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
#include "Std_Critical.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_DCM
#endif

#define DCM_INVALID_PDU_ID          ((PduIdType)-1)

/* ============================ [ 并发临界区 ] ============================ */

/**
 * @brief 短临界区：保护 ISR 回调与主函数共享的状态/缓冲
 *
 * @details PduR 的传输层回调（`StartOfReception/CopyRxData/TpRxIndication/
 *          CopyTxData/TpTxConfirmation`）可能在 CAN 中断上下文触发，与
 *          `Dcm_MainFunction()` 共享 rx/tx 缓冲状态、`curPduId`、
 *          `responsePending` 与 S3 计时。这里用平台 `EnterCritical()/
 *          ExitCritical()` 包住这些状态的读改写；接收/发送的整包拷贝、PduR
 *          发送与服务回调都放在临界区外，避免关中断期间跑长路径。
 *          Host 用 `CriticalAc.c` 的空实现（单线程模型），见 host_build.py。
 * @note `EnterCritical/ExitCritical` 必须成对且**中间不能 return**；平台的
 *       宏用 `imask_t` 保存/恢复中断屏蔽字。
 */
#define DCM_CRITICAL_ENTER()  EnterCritical()
#define DCM_CRITICAL_EXIT()   ExitCritical()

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
#define SID_COMMUNICATION_CONTROL               0x28u
#define SID_WRITE_DATA_BY_IDENTIFIER            0x2Eu
#define SID_INPUT_OUTPUT_CONTROL                0x2Fu
#define SID_ROUTINE_CONTROL                     0x31u
#define SID_REQUEST_DOWNLOAD                    0x34u
#define SID_REQUEST_UPLOAD                      0x35u
#define SID_TRANSFER_DATA                       0x36u
#define SID_REQUEST_TRANSFER_EXIT               0x37u
#define SID_TESTER_PRESENT                      0x3Eu
#define SID_CONTROL_DTC_SETTING                 0x85u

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
	/* 兼容保留：AS 兼容的缓冲区状态值，本实现只用 IDLE/PROVIDED/FULL 三态。 */
	DCM_BUFFER_DEAD
};

#define DCM_NO_RESPONSE_PENDING         0u
#define DCM_RESPONSE_PENDING            1u
#define DCM_RESPONSE_PENDING_PROVIDED   2u
#define DCM_RESPONSE_PENDING_TXING      3u

/**
 * @brief 响应/0x78 被 PduR 暂时拒绝后的重试上限（主函数拍数）
 *
 * @details CanTp 忙时 `CanTp_Transmit()` 返回 `E_NOT_OK`（不是 `E_BUSY`），
 *          所以 `PduR_DcmTransmit()` 的失败既可能是"暂时忙"也可能是硬失败，
 *          Dcm 无法区分。处理策略：保留响应/0x78 逐拍重试，上限
 *          `DCM_TX_RETRY_MAX`（5 拍 = 50 ms，与 P2ServerMax 同量级），
 *          仍失败则放弃本次发送并释放状态 —— 既避免死循环，也不会因为
 *          一次瞬时忙就把响应丢掉。
 */
#define DCM_TX_RETRY_MAX                (5u)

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

/* ============================ [ 类型：可选服务钩子（默认关闭） ] ============================ */

/*
 * 0x28/0x2F/0x85 由 `DCM_USE_SERVICE_*` 宏控制编译，**默认不定义**，
 * 因此两份 `Dcm_Cfg.h` 与 `Dcm_ConfigType` 都不受影响。宏启用时项目必须
 * 提供对应的钩子符号（Host 用例提供 stub），Dcm 内不直连 Com/IoHwAb/Dem。
 */

#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL

/**
 * @brief 0x28 通信控制模式
 * @details `controlType` 是子功能（0x00 enableRxAndTx / 0x01 enableRxAndDisableTx /
 *          0x02 disableRxAndEnableTx / 0x03 disableRxAndTx）；
 *          `communicationType` 是请求第 2 字节（0x01 normal / 0x02 NM /
 *          0x03 normal+NM）。
 */
typedef struct
{
	uint8_t controlType;
	uint8_t communicationType;
} Dcm_ComCtrlModeType;

/**
 * @brief 0x28 CommunicationControl 项目钩子
 * @param[in] mode 已通过协议校验的控制模式
 * @note 宏启用时必须由项目提供（例如落到 ComM/BswM）；Dcm 只做协议校验、
 *       模式记录与响应。默认配置不启用该服务，符号不会被引用。
 */
void Dcm_ComControlHook(Dcm_ComCtrlModeType mode);

#endif /* DCM_USE_SERVICE_COMMUNICATION_CONTROL */

#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL

/** @brief 0x2F 支持的 IO 控制类型（本框架只做这两种，CVA 参考） */
typedef enum
{
	DCM_IO_CONTROL_RETURN_TO_ECU = 0x00,
	DCM_IO_CONTROL_SHORT_ADJUSTMENT = 0x03
} Dcm_IoControlType;

/**
 * @brief 0x2F InputOutputControlByIdentifier 项目钩子
 * @param[in] opStatus 操作状态（挂起时 Dcm 会用 DCM_PENDING 再次调用）
 * @param[in] controlType 控制类型（0x00/0x03）
 * @param[in] did 数据标识符
 * @param[in] controlState shortAdjustment 的控制状态；returnControlToECU 为 NULL
 * @param[in] stateLength controlState 字节数（returnControlToECU 为 0）
 * @param[out] nrc 失败时的否定响应码
 * @return E_OK 成功；E_NOT_OK 失败；DCM_E_PENDING/DCM_E_FORCE_RCRRP 挂起
 * @note 宏启用时必须由项目提供；Dcm 不直接访问 IoHwAb。
 */
Std_ReturnType Dcm_IoControlHook(Dcm_OpStatusType opStatus, Dcm_IoControlType controlType,
                                 uint16_t did, const uint8_t *controlState,
                                 uint16_t stateLength, Dcm_NegativeResponseCodeType *nrc);

#endif /* DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL */

#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING

/**
 * @brief 0x85 ControlDTCSetting 项目钩子
 * @param[in] on TRUE = 子功能 0x01 恢复 DTC 记录；FALSE = 0x02 暂停记录
 * @note 宏启用时必须由项目提供（落到 Dem 的 DTC 记录开关）；Dcm 只做协议校验、
 *       状态记录与响应。
 */
void Dcm_DtcSettingHook(boolean on);

#endif /* DCM_USE_SERVICE_CONTROL_DTC_SETTING */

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

#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL

/**
 * @brief 0x2F 单个 DID 配置（单 DID、无 control enable mask，CVA 参考）
 * @note `stateSize` 是 shortAdjustment 请求/响应里控制状态（controlOptionRecord）
 *       的字节数；Dcm 用它在请求长度校验和响应回显里。
 */
typedef struct
{
	uint16_t             did;
	uint8_t              stateSize;
	Dcm_SesSecAccessType SesSecAccess;
} Dcm_IoControlDidType;

/**
 * @brief 0x2F 框架内置单 DID 的默认值
 * @note 宏启用时项目按实际 IO 控制 DID 改这张表（`Dcm_Dsp.c` 的
 *       `s_ioControlDids`）或覆盖这两个宏；默认不参与编译。
 */
#ifndef DCM_IO_CONTROL_DID
#define DCM_IO_CONTROL_DID          (0xF092u)
#endif
#ifndef DCM_IO_CONTROL_STATE_SIZE
#define DCM_IO_CONTROL_STATE_SIZE   (1u)
#endif

#endif /* DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL */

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
	/* 配置 ABI 保留：动态长度特性未实现，运行时不读取此字段。 */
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
	/* 配置 ABI 保留：0x35 上传方向未实现，运行时不读取此字段。 */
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
	uint8_t txRetry;        /* 正/负响应被 PduR 拒绝后的重试计数 */
	uint8_t respPendRetry;  /* 0x78 被 PduR 拒绝后的重试计数 */
#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
	Dcm_ComCtrlModeType comControlMode;
	boolean             comControlActive;
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
	boolean dtcSettingDisabled;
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
	/* 配置 ABI 保留：当前只取 serviceTables[0]，运行时不读取此字段。 */
	uint8_t numOfServiceTables;
	P2CONST(Dcm_TimingConfigType, AUTOMATIC, DCM_CONST) timing;
	P2CONST(Dcm_DslDiagRespConfigType, AUTOMATIC, DCM_CONST) dslDisgResp;
	/* 配置 ABI 保留：DID 表由服务项的 config 提供，运行时不读取这两项。 */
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
#ifdef DCM_USE_SERVICE_COMMUNICATION_CONTROL
Std_ReturnType Dcm_DspCommunicationControl(Dcm_MsgContextType *msgContext,
                                           Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL
Std_ReturnType Dcm_DspInputOutputControl(Dcm_MsgContextType *msgContext,
                                         Dcm_NegativeResponseCodeType *nrc);
#endif
#ifdef DCM_USE_SERVICE_CONTROL_DTC_SETTING
Std_ReturnType Dcm_DspControlDTCSetting(Dcm_MsgContextType *msgContext,
                                        Dcm_NegativeResponseCodeType *nrc);
#endif

/* 主函数分段（Dcm.c 的 Dcm_MainFunction 与 Host 用例引用） */
void Dcm_MainFunction_Request(void);
void Dcm_MainFunction_Response(void);

/* 会话切换通知（弱符号，配置可选覆盖） */
void Dcm_SessionChangeIndication(Dcm_SesCtrlType sesCtrlTypeActive,
                                 Dcm_SesCtrlType sesCtrlTypeNew, boolean timeout);

#endif /* DCM_PRIV_H */
