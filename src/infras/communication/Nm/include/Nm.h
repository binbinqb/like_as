/**
 * @file    Nm.h
 * @brief   网络管理接口层公共接口（SWS_Nm 子集）
 *
 * @details Nm 是"总线无关"的分发层：ComM 和用户数据只认 Nm 通道，
 *          Nm 再按 `busType` 转给 CanNm 等具体总线 NM。本工程只有 CAN NM。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef NM_H
#define NM_H

#include "ComStack_Types.h"
#include "NmStack_Types.h"

/* ============================ [ DET 错误码 ] ============================ */

#define NM_E_UNINIT             (0x00u)
#define NM_E_INVALID_CHANNEL    (0x01u)
#define NM_E_PARAM_POINTER      (0x02u)

/* ============================ [ 类型 ] ============================ */

typedef struct Nm_Config_s Nm_ConfigType;

/* ============================ [ 接口 ] ============================ */

void Nm_Init(const Nm_ConfigType *configPtr);

Std_ReturnType Nm_PassiveStartUp(NetworkHandleType networkHandle);
Std_ReturnType Nm_NetworkRequest(NetworkHandleType networkHandle);
Std_ReturnType Nm_NetworkRelease(NetworkHandleType networkHandle);
Std_ReturnType Nm_DisableCommunication(NetworkHandleType networkHandle);
Std_ReturnType Nm_EnableCommunication(NetworkHandleType networkHandle);
Std_ReturnType Nm_GetState(NetworkHandleType nmNetworkHandle, Nm_StateType *nmStatePtr,
                           Nm_ModeType *nmModePtr);

void Nm_MainFunction(void);

/* 具体总线 NM → ComM 的上报 */
void Nm_NetworkStartIndication(NetworkHandleType nmNetworkHandle);
void Nm_NetworkMode(NetworkHandleType nmNetworkHandle);
void Nm_BusSleepMode(NetworkHandleType nmNetworkHandle);
void Nm_PrepareBusSleepMode(NetworkHandleType nmNetworkHandle);

/* 可选通知（本工程无消费者，保留接口） */
void Nm_TxTimeoutException(NetworkHandleType nmNetworkHandle);
void Nm_RepeatMessageIndication(NetworkHandleType nmNetworkHandle);
void Nm_RemoteSleepIndication(NetworkHandleType nmNetworkHandle);
void Nm_RemoteSleepCancellation(NetworkHandleType nmNetworkHandle);
void Nm_CoordReadyToSleepIndication(NetworkHandleType nmChannelHandle);
void Nm_CoordReadyToSleepCancellation(NetworkHandleType nmChannelHandle);
void Nm_StateChangeNotification(NetworkHandleType nmNetworkHandle,
                                Nm_StateType nmPreviousState, Nm_StateType nmCurrentState);
void Nm_CarWakeUpIndication(NetworkHandleType nmChannelHandle);

void Nm_GetVersionInfo(Std_VersionInfoType *versionInfo);

#endif /* NM_H */
