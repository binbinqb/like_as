/**
 * @file    Dcm.h
 * @brief   诊断通信管理公共接口（SWS_Dcm 子集）
 *
 * @details 对外只暴露：初始化、主函数、PduR 传输层回调、会话/安全查询。
 *          具体的服务实现、配置表结构在 `Dcm_Priv.h`（仅 Dcm 模块与
 *          `Dcm_Cfg.c` 可见）。
 *
 *          本工程启用的 UDS 服务子集见 `doc/设计评审/Dcm自研方案与评审.md`；
 *          0x28/0x2F/0x85 只提供**宏默认关闭的框架**（`DCM_USE_SERVICE_*`，
 *          由项目钩子接线），未启用的服务（0x23/0x24/0x29/0x2A/0x2C/0x35/0x3D
 *          等）不在实现范围内。两镜像配置均未启用可选框架，ABI 不变。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef DCM_H
#define DCM_H

#include "ComStack_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 返回值 / 状态 ] ============================ */

/* @SWS_Dcm_00976 */
#define DCM_E_OK                    ((Dcm_StatusType)0x00u)
#define DCM_E_ROE_NOT_ACCEPTED      ((Dcm_StatusType)0x06u)
#define DCM_E_PERIODICID_NOT_ACCEPTED ((Dcm_StatusType)0x07u)

/* @SWS_Dcm_00694：请求未被应用接受（不响应） */
#define E_REQUEST_NOT_ACCEPTED      ((Std_ReturnType)8u)

/* @SWS_Dcm_00769：服务挂起，稍后继续 */
#define DCM_E_PENDING               ((Std_ReturnType)10u)

/* SWS_Dcm_00690：请求已收到，响应挂起 */
#define DCM_E_FORCE_RCRRP           ((Std_ReturnType)12u)

/* @SWS_Dcm_91015：操作状态机 */
#define DCM_INITIAL                 (0x00u)
#define DCM_PENDING                 (0x01u)
#define DCM_CANCEL                  (0x02u)
#define DCM_FORCE_RCRRP_OK          (0x03u)
#define DCM_POS_RESPONSE_SENT       (0x04u)
#define DCM_POS_RESPONSE_FAILED     (0x04u)
#define DCM_NEG_RESPONSE_SENT       (0x06u)
#define DCM_NEG_RESPONSE_FAILED     (0x07u)

/* 内存读写回调的返回值 */
#define DCM_READ_OK                 ((Dcm_ReturnReadMemoryType)E_OK)
#define DCM_READ_PENDING            ((Dcm_ReturnReadMemoryType)0x01u)
#define DCM_READ_FAILED             ((Dcm_ReturnReadMemoryType)0x02u)
#define DCM_READ_FORCE_RCRRP        ((Dcm_ReturnReadMemoryType)0x03u)

#define DCM_WRITE_OK                ((Dcm_ReturnWriteMemoryType)E_OK)
#define DCM_WRITE_PENDING           ((Dcm_ReturnWriteMemoryType)0x01u)
#define DCM_WRITE_FAILED            ((Dcm_ReturnWriteMemoryType)0x02u)
#define DCM_WRITE_FORCE_RCRRP       ((Dcm_ReturnWriteMemoryType)0x03u)

#define DCM_ERASE_OK                ((Dcm_ReturnEraseMemoryType)E_OK)
#define DCM_ERASE_PENDING           ((Dcm_ReturnEraseMemoryType)0x01u)
#define DCM_ERASE_FAILED            ((Dcm_ReturnEraseMemoryType)0x02u)
#define DCM_ERASE_FORCE_RCRRP       ((Dcm_ReturnEraseMemoryType)0x03u)

/* ============================ [ 会话 / 安全等级 ] ============================ */

/* @SWS_Dcm_00978 */
#define DCM_DEFAULT_SESSION             (0x01u)
#define DCM_PROGRAMMING_SESSION         (0x02u)
#define DCM_EXTENDED_DIAGNOSTIC_SESSION (0x03u)
#define DCM_SAFETY_SYSTEM_DIAGNOSTIC_SESSION (0x04u)

/* @SWS_Dcm_00977 */
#define DCM_SEC_LEV_LOCKED              (0x00u)
#define DCM_SEC_LEVEL1                  (0x01u)
#define DCM_SEC_LEVEL2                  (0x02u)
#define DCM_SEC_LEVEL3                  (0x03u)
#define DCM_SEC_LEVEL4                  (0x04u)
#define DCM_SEC_LEVEL5                  (0x05u)
#define DCM_SEC_LEVEL6                  (0x06u)
#define DCM_SEC_LEVEL7                  (0x07u)

/* ============================ [ 否定响应码 ] ============================ */

/* @SWS_Dcm_00980 */
#define DCM_POS_RESP                                    ((Dcm_NegativeResponseCodeType)0x00u)
#define DCM_E_GENERAL_REJECT                            ((Dcm_NegativeResponseCodeType)0x10u)
#define DCM_E_SERVICE_NOT_SUPPORTED                     ((Dcm_NegativeResponseCodeType)0x11u)
#define DCM_E_SUB_FUNCTION_NOT_SUPPORTED                ((Dcm_NegativeResponseCodeType)0x12u)
#define DCM_E_INCORRECT_MESSAGE_LENGTH_OR_INVALID_FORMAT ((Dcm_NegativeResponseCodeType)0x13u)
#define DCM_E_RESPONSE_TOO_LONG                         ((Dcm_NegativeResponseCodeType)0x14u)
#define DCM_E_CONDITIONS_NOT_CORRECT                    ((Dcm_NegativeResponseCodeType)0x22u)
#define DCM_E_REQUEST_SEQUENCE_ERROR                    ((Dcm_NegativeResponseCodeType)0x24u)
#define DCM_E_REQUEST_OUT_OF_RANGE                      ((Dcm_NegativeResponseCodeType)0x31u)
#define DCM_E_SECUTITY_ACCESS_DENIED                    ((Dcm_NegativeResponseCodeType)0x33u)
#define DCM_E_INVALID_KEY                               ((Dcm_NegativeResponseCodeType)0x35u)
#define DCM_E_EXCEED_NUMBER_OF_ATTEMPTS                 ((Dcm_NegativeResponseCodeType)0x36u)
#define DCM_E_REQUIRED_TIME_DELAY_NOT_EXPIRED           ((Dcm_NegativeResponseCodeType)0x37u)
#define DCM_E_UPLOAD_DOWNLOAD_NOT_ACCEPTED              ((Dcm_NegativeResponseCodeType)0x70u)
#define DCM_E_TRANSFER_DATA_SUSPENDED                   ((Dcm_NegativeResponseCodeType)0x71u)
#define DCM_E_GENERAL_PROGRAMMING_FAILURE               ((Dcm_NegativeResponseCodeType)0x72u)
#define DCM_E_WRONG_BLOCK_SEQUENCE_COUNTER              ((Dcm_NegativeResponseCodeType)0x73u)
#define DCM_E_RESPONSE_PENDING                          ((Dcm_NegativeResponseCodeType)0x78u)
#define DCM_E_SUB_FUNCTION_NOT_SUPPORTED_IN_ACTIVE_SESSION ((Dcm_NegativeResponseCodeType)0x7Eu)
#define DCM_E_SERVICE_NOT_SUPPORTED_IN_ACTIVE_SESSION   ((Dcm_NegativeResponseCodeType)0x7Fu)
#define DCM_E_RPM_TOO_HIGH                              ((Dcm_NegativeResponseCodeType)0x81u)
#define DCM_E_RPM_TOO_LOW                               ((Dcm_NegativeResponseCodeType)0x82u)
#define DCM_E_ENGINE_IS_RUNNING                         ((Dcm_NegativeResponseCodeType)0x83u)
#define DCM_E_ENGINE_IS_NOT_RUNNING                     ((Dcm_NegativeResponseCodeType)0x84u)
#define DCM_E_ENGINE_RUNTIME_TOO_LOW                    ((Dcm_NegativeResponseCodeType)0x85u)
#define DCM_E_TEMPERATURE_TOO_HIGH                      ((Dcm_NegativeResponseCodeType)0x86u)
#define DCM_E_TEMPERATURE_TOO_LOW                       ((Dcm_NegativeResponseCodeType)0x87u)
#define DCM_E_VEHICLE_SPEED_TOO_HIGH                    ((Dcm_NegativeResponseCodeType)0x88u)
#define DCM_E_VEHICLE_SPEED_TOO_LOW                     ((Dcm_NegativeResponseCodeType)0x89u)
#define DCM_E_VOLTAGE_TOO_HIGH                          ((Dcm_NegativeResponseCodeType)0x92u)
#define DCM_E_VOLTAGE_TOO_LOW                           ((Dcm_NegativeResponseCodeType)0x93u)

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_Dcm_00040 */
#define DCM_E_INVALID_VALUE             (0x02u)
#define DCM_E_INTERFACE_RETURN_VALUE    (0x03u)
#define DCM_E_UNINIT                    (0x05u)
#define DCM_E_PARAM                     (0x06u)
#define DCM_E_PARAM_POINTER             (0x07u)
#define DCM_E_INIT_FAILED               (0x08u)
#define DCM_E_SET_PROG_CONDITIONS_FAIL  (0x09u)

#ifndef DCM_CONST
#define DCM_CONST
#endif

/* ============================ [ 类型 ] ============================ */

typedef uint8_t Dcm_StatusType;
typedef uint8_t Dcm_ExtendedOpStatusType;
typedef Dcm_ExtendedOpStatusType Dcm_OpStatusType;
typedef uint8_t Dcm_NegativeResponseCodeType;
typedef uint8_t Dcm_ReturnReadMemoryType;
typedef uint8_t Dcm_ReturnWriteMemoryType;
typedef uint8_t Dcm_ReturnEraseMemoryType;
typedef uint8_t *Dcm_RequestDataArrayType;
typedef uint8_t Dcm_EcuStartModeType;
typedef uint8_t Dcm_MsgItemType;
typedef Dcm_MsgItemType *Dcm_MsgType;
typedef uint32_t Dcm_MsgLenType;
typedef uint8_t Dcm_IdContextType;
typedef uint8_t Dcm_SecLevelType;
typedef uint8_t Dcm_SesCtrlType;

/** @brief 请求附加信息：物理/功能、是否抑制正响应 */
typedef struct
{
	uint8_t reqType : 1;             /**< 0=物理请求，1=功能请求 */
	uint8_t suppressPosResponse : 1; /**< 1=不发送正响应 */
} Dcm_MsgAddInfoType;

/** @brief 一次诊断请求/响应的上下文 */
typedef struct
{
	Dcm_MsgType         reqData;        /**< 请求数据（不含 SID） */
	Dcm_MsgLenType      reqDataLen;
	Dcm_MsgType         resData;        /**< 响应数据（不含响应 SID） */
	Dcm_MsgLenType      resDataLen;
	Dcm_MsgAddInfoType  msgAddInfo;
	Dcm_MsgLenType      resMaxDataLen;  /**< 响应数据区最大长度 */
	PduIdType           dcmRxPduId;
} Dcm_MsgContextType;

/** @brief 编程条件（Boot 跳转/升级用） */
typedef struct
{
	uint16_t ConnectionId;
	uint16_t TesterAddress;
	uint8_t  Sid;
	uint8_t  SubFncId;
	boolean  Reprograming;
	boolean  ApplUpdated;
	boolean  ResponseRequired;
} Dcm_ProgConditionsType;

typedef struct Dcm_Config_s Dcm_ConfigType;

/** @brief 安全访问失败计数（AUTOSAR 要求跨上电保持） */
typedef struct
{
	uint8_t AttemptCounter;
} Dcm_Nvm_SecurityAccessType;

/* ============================ [ 对外数据 ] ============================ */

/** @brief 安全访问失败计数 RAM 映像（由配置侧定义/绑定 NvM） */
extern Dcm_Nvm_SecurityAccessType Dcm_NvmSecurityAccess_Ram;

/* ============================ [ 接口 ] ============================ */

/* @SWS_Dcm_00037 */
void Dcm_Init(P2CONST(Dcm_ConfigType, AUTOMATIC, DCM_CONST) configPtr);

/* @SWS_Dcm_00053 */
void Dcm_MainFunction(void);

/* PduR 传输层回调：接收 */
/* @SWS_Dcm_00094 */
BufReq_ReturnType Dcm_StartOfReception(PduIdType id, const PduInfoType *info,
                                       PduLengthType TpSduLength,
                                       PduLengthType *bufferSizePtr);
/* @SWS_Dcm_00556 */
BufReq_ReturnType Dcm_CopyRxData(PduIdType id, const PduInfoType *info,
                                 PduLengthType *bufferSizePtr);
/* @SWS_Dcm_00093 */
void Dcm_TpRxIndication(PduIdType id, Std_ReturnType result);

/* PduR 传输层回调：发送 */
/* @SWS_Dcm_00092 */
BufReq_ReturnType Dcm_CopyTxData(PduIdType id, const PduInfoType *info,
                                 const RetryInfoType *retry,
                                 PduLengthType *availableDataPtr);
/* @SWS_Dcm_00351 */
void Dcm_TpTxConfirmation(PduIdType id, Std_ReturnType result);

/* 会话/安全查询与设置 */
/* @SWS_Dcm_00338 */
Std_ReturnType Dcm_GetSecurityLevel(Dcm_SecLevelType *secLevel);
Std_ReturnType Dcm_SetSecurityLevel(Dcm_SecLevelType secLevel);
/* @SWS_Dcm_00339 */
Std_ReturnType Dcm_GetSesCtrlType(Dcm_SesCtrlType *sesCtrlType);
Std_ReturnType Dcm_SetSesCtrlType(Dcm_SesCtrlType sesCtrlType);
/* @SWS_Dcm_00520 */
Std_ReturnType Dcm_ResetToDefaultSession(void);

/** @brief 会话切换通知（配置/应用可覆盖） */
void Dcm_SessionChangeIndication(Dcm_SesCtrlType sesCtrlTypeActive,
                                 Dcm_SesCtrlType sesCtrlTypeNew, boolean timeout);

/** @brief 执行 ECU 复位（配置侧提供） */
void Dcm_PerformReset(uint8_t resetType);

/** @brief 当前请求的接收 PDU 号 */
Std_ReturnType Dcm_GetRxPduId(PduIdType *pduId);

/* @SWS_Dcm_00065 */
void Dcm_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* DCM_H */
