/**
 * @file    CanSM.h
 * @brief   CAN State Manager 公共接口（SWS_CanSM 子集）
 *
 * @details 负责一个 CAN 网络的"通信状态"：
 *
 *          | 状态 | 含义 | 谁触发进入 |
 *          |------|------|-----------|
 *          | NO_COM | 控制器睡眠、收发器待机 | ComM 请求 NO_COMMUNICATION |
 *          | FULL_COM | 控制器运行、收发在线 | ComM 请求 FULL_COMMUNICATION |
 *          | SILENT_COM | 只收不发（TX_OFFLINE） | ComM 请求 SILENT_COMMUNICATION |
 *          | 恢复中 | bus-off / tx 超时的退避与重启 | CanIf 回调 |
 *
 * @note  本实现对应项目当前的同步驱动：模式切换成功即推进子状态；
 *        `CanSM_ControllerModeIndication` 只记录模式，不重复驱动状态机。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANSM_H
#define CANSM_H

#include "ComStack_Types.h"
#include "Rte_ComM_Type.h"

/* ============================ [ bus-off 恢复子状态（诊断用） ] ============================ */

#define CANSM_BOR_IDLE                  ((CanSM_BusOffRecoveryStateType)0u)
#define CANSM_S_BUS_OFF_CHECK           ((CanSM_BusOffRecoveryStateType)1u)
#define CANSM_S_NO_BUS_OFF              ((CanSM_BusOffRecoveryStateType)2u)
#define CANSM_S_BUS_OFF_RECOVERY_L1     ((CanSM_BusOffRecoveryStateType)3u)
#define CANSM_S_RESTART_CC              ((CanSM_BusOffRecoveryStateType)4u)
#define CANSM_S_RESTART_CC_WAIT         ((CanSM_BusOffRecoveryStateType)5u)
#define CANSM_S_BUS_OFF_RECOVERY_L2     ((CanSM_BusOffRecoveryStateType)6u)

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_CanSM_00654 */
#define CANSM_E_UNINIT                  (0x01u)
#define CANSM_E_PARAM_POINTER           (0x02u)
#define CANSM_E_INVALID_NETWORK_HANDLE  (0x03u)
#define CANSM_E_PARAM_CONTROLLER        (0x04u)
#define CANSM_E_PARAM_TRANSCEIVER       (0x05u)
#define CANSM_E_NOT_IN_NO_COM           (0x0Bu)

/* ============================ [ 类型 ] ============================ */

/** @brief 配置表（结构见 CanSM_Priv.h） */
typedef struct CanSM_Config_s CanSM_ConfigType;

/** @brief 向 BswM 上报的通信状态 */
typedef enum
{
	CANSM_BSWM_NO_COMMUNICATION,
	CANSM_BSWM_SILENT_COMMUNICATION,
	CANSM_BSWM_FULL_COMMUNICATION,
	CANSM_BSWM_BUS_OFF,
	CANSM_BSWM_CHANGE_BAUDRATE
} CanSM_BswMCurrentStateType;

typedef uint8_t CanSM_BusOffRecoveryStateType;

/* ============================ [ 接口 ] ============================ */

/** @brief 初始化（状态全部回到 PRE_NOCOM） */
void CanSM_Init(const CanSM_ConfigType *configPtr);

/** @brief 反初始化（只允许在 NOCOM 时调用） */
void CanSM_DeInit(void);

/** @brief ComM 请求某网络模式 */
Std_ReturnType CanSM_RequestComMode(NetworkHandleType network, ComM_ModeType mode);

/** @brief 读当前实际通信模式 */
Std_ReturnType CanSM_GetCurrentComMode(NetworkHandleType network,
                                       ComM_ModeType *modePtr);

/** @brief 允许唤醒源（进入唤醒校验） */
Std_ReturnType CanSM_StartWakeupSource(NetworkHandleType network);

/** @brief 关闭唤醒源 */
Std_ReturnType CanSM_StopWakeupSource(NetworkHandleType network);

/** @brief ECU 被动模式：在线但不发送 */
Std_ReturnType CanSM_SetEcuPassive(boolean passive);

/** @brief 10 ms 主函数：推进状态机 */
void CanSM_MainFunction(void);

/** @brief 读 bus-off 恢复子状态（诊断/台架用） */
Std_ReturnType CanSM_GetBusoff_Substate(NetworkHandleType network,
                                        CanSM_BusOffRecoveryStateType *statePtr);

/** @brief 读版本信息 */
void CanSM_GetVersionInfo(Std_VersionInfoType *versionInfo);

#endif /* CANSM_H */
