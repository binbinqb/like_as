/**
 * @file    ComM.h
 * @brief   通信管理公共接口（SWS_ComM 子集）
 *
 * @details 用户请求通信模式，ComM 汇总到通道并按通道状态机驱动
 *          CanSM（总线）与 Nm（网络管理）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef COMM_H
#define COMM_H

#include "ComStack_Types.h"
#include "Rte_ComM_Type.h"

/* ============================ [ 通道状态 ] ============================ */

#define COMM_NO_COM_NO_PENDING_REQUEST    ((ComM_StateType)0u)
#define COMM_NO_COM_REQUEST_PENDING       ((ComM_StateType)1u)
#define COMM_FULL_COM_NETWORK_REQUESTED   ((ComM_StateType)2u)
#define COMM_FULL_COM_READY_SLEEP         ((ComM_StateType)3u)
#define COMM_SILENT_COM                   ((ComM_StateType)4u)

/* ============================ [ 抑制状态 ] ============================ */

#define COMM_WAKEUP_INHIBITION_ACTIVE     ((ComM_InhibitionStatusType)0x01u)
#define COMM_LIMITED_TO_NO_COM            ((ComM_InhibitionStatusType)0x02u)

/* ============================ [ DET 错误码 ] ============================ */

#define COMM_E_UNINIT                     (0x01u)
#define COMM_E_WRONG_PARAMETERS           (0x02u)
#define COMM_E_PARAM_POINTER              (0x03u)
#define COMM_E_INIT_FAILED                (0x04u)

/* ============================ [ 类型 ] ============================ */

typedef struct ComM_Config_s ComM_ConfigType;
typedef uint8_t ComM_StateType;
typedef uint8_t ComM_InhibitionStatusType;
typedef uint8_t ComM_UserHandleType;

/* ============================ [ 接口 ] ============================ */

void ComM_Init(const ComM_ConfigType *configPtr);
void ComM_DeInit(void);

Std_ReturnType ComM_GetState(NetworkHandleType channel, ComM_StateType *state);
Std_ReturnType ComM_RequestComMode(ComM_UserHandleType user, ComM_ModeType mode);
Std_ReturnType ComM_GetRequestedComMode(ComM_UserHandleType user, ComM_ModeType *mode);
Std_ReturnType ComM_GetCurrentComMode(ComM_UserHandleType user, ComM_ModeType *mode);

/* Nm → ComM 回调 */
void ComM_Nm_NetworkStartIndication(NetworkHandleType channel);
void ComM_Nm_NetworkMode(NetworkHandleType channel);
void ComM_Nm_PrepareBusSleepMode(NetworkHandleType channel);
void ComM_Nm_BusSleepMode(NetworkHandleType channel);
void ComM_Nm_RestartIndication(NetworkHandleType channel);

/* CanSM → ComM 回调 */
void ComM_BusSM_ModeIndication(NetworkHandleType channel, ComM_ModeType mode);

/* EcuM/BswM 接口 */
void ComM_EcuM_WakeUpIndication(NetworkHandleType channel);
void ComM_CommunicationAllowed(NetworkHandleType channel, boolean allowed);

/* 抑制/限制（本工程未使用，保留接口） */
Std_ReturnType ComM_GetInhibitionStatus(NetworkHandleType channel,
                                        ComM_InhibitionStatusType *status);
Std_ReturnType ComM_PreventWakeUp(NetworkHandleType channel, boolean status);
Std_ReturnType ComM_LimitChannelToNoComMode(NetworkHandleType channel, boolean status);
Std_ReturnType ComM_LimitECUToNoComMode(boolean status);
Std_ReturnType ComM_ReadInhibitCounter(uint16 *counter);
Std_ReturnType ComM_ResetInhibitCounter(void);
Std_ReturnType ComM_SetECUGroupClassification(ComM_InhibitionStatusType status);

/* 诊断活动（本工程未使用，保留接口） */
void ComM_DCM_ActiveDiagnostic(NetworkHandleType channel);
void ComM_DCM_InactiveDiagnostic(NetworkHandleType channel);

void ComM_MainFunction(void);
void ComM_GetVersionInfo(Std_VersionInfoType *versionInfo);

#endif /* COMM_H */
