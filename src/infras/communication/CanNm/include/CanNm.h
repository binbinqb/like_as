/**
 * @file    CanNm.h
 * @brief   CAN Network Management 公共接口（SWS_CanNm 子集）
 *
 * @details 本工程启用：单通道、标准 NM 状态机、CBV/NID、节点检测、
 *          立即发送次数、MsgReducedTime 延迟发送。
 *          未启用（代码不编译对应分支）：PN、CarWakeUp、协调者同步、
 *          Com 用户数据、远程睡眠指示。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANNM_H
#define CANNM_H

#include "ComStack_Types.h"
#include "NmStack_Types.h"

/* ============================ [ DET 错误码 ] ============================ */

#define CANNM_E_UNINIT              (0x01u)
#define CANNM_E_INVALID_CHANNEL     (0x02u)
#define CANNM_E_INVALID_PDUID       (0x03u)
#define CANNM_E_INIT_FAILED         (0x05u)
#define CANNM_E_PARAM_POINTER       (0x12u)
#define CANNM_E_NOT_IN_BUS_SLEEP    (0x13u)

/* ============================ [ 类型 ] ============================ */

/** @brief 配置表（结构见 CanNm_Priv.h） */
typedef struct CanNm_Config_s CanNm_ConfigType;

/* ============================ [ 接口 ] ============================ */

void CanNm_Init(const CanNm_ConfigType *configPtr);
void CanNm_DeInit(void);

Std_ReturnType CanNm_PassiveStartUp(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_NetworkRequest(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_NetworkRelease(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_RepeatMessageRequest(NetworkHandleType nmChannelHandle);

Std_ReturnType CanNm_DisableCommunication(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_EnableCommunication(NetworkHandleType nmChannelHandle);

Std_ReturnType CanNm_SetUserData(NetworkHandleType nmChannelHandle,
                                 const uint8_t *nmUserDataPtr);
Std_ReturnType CanNm_GetUserData(NetworkHandleType nmChannelHandle,
                                 uint8_t *nmUserDataPtr);
Std_ReturnType CanNm_GetPduData(NetworkHandleType nmChannelHandle,
                                uint8_t *nmPduDataPtr);

Std_ReturnType CanNm_GetNodeIdentifier(NetworkHandleType nmChannelHandle,
                                       uint8_t *nmNodeIdPtr);
Std_ReturnType CanNm_GetLocalNodeIdentifier(NetworkHandleType nmChannelHandle,
                                            uint8_t *nmNodeIdPtr);
Std_ReturnType CanNm_GetState(NetworkHandleType nmChannelHandle,
                              Nm_StateType *nmStatePtr, Nm_ModeType *nmModePtr);

Std_ReturnType CanNm_TriggerTransmit(PduIdType TxPduId, PduInfoType *PduInfoPtr);

void CanNm_RxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr);
void CanNm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);

void CanNm_MainFunction(void);
void CanNm_GetVersionInfo(Std_VersionInfoType *versionInfo);

#endif /* CANNM_H */
