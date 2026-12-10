/**
 * @file    CanSM_Priv.h
 * @brief   CanSM 私有契约：网络配置、运行上下文与状态常量
 *
 * @details 一个网络一台状态机（本工程单网络）。状态分两层：
 *          - `BusState`：大状态（NOCOM / PRE_FULLCOM / FULLCOM / SILENTCOM…）；
 *          - `BusSubState`：大状态内的同步步骤（先收发器、再控制器、再 PDU 模式）。
 *
 *          @note 切换顺序固定：**收发器 NORMAL → 控制器 STOPPED → 控制器 STARTED
 *                → PDU 模式**。任何一步失败就停在原步骤，下一拍重试。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CAN_SM_PRIV_H
#define CAN_SM_PRIV_H

#include "ComStack_Types.h"
#include "Rte_ComM_Type.h"
#include "Can_GeneralTypes.h"

#define DET_THIS_MODULE_ID  MODULE_ID_CANSM

#define CANSM_BUSOFF_COUNTER_MAX    ((uint8_t)0xFFu)

/* ============================ [ 大状态 ] ============================ */

#define CANSM_ST_NOT_INITIALIZED    ((CanSM_BusStateType)0u)
#define CANSM_ST_PRE_NOCOM          ((CanSM_BusStateType)1u)
#define CANSM_ST_WAKEUP_VALIDATION  ((CanSM_BusStateType)2u)
#define CANSM_ST_PRE_FULLCOM        ((CanSM_BusStateType)3u)
#define CANSM_ST_FULLCOM            ((CanSM_BusStateType)4u)
#define CANSM_ST_SILENTCOM          ((CanSM_BusStateType)5u)
#define CANSM_ST_CHANGE_BAUDRATE    ((CanSM_BusStateType)6u)
#define CANSM_ST_SILENTCOM_BOR      ((CanSM_BusStateType)7u)
#define CANSM_ST_NOCOM              ((CanSM_BusStateType)8u)

/* ============================ [ 子状态 ] ============================ */

#define CANSM_SS_ENTRY              ((CanSM_BusSubStateType)0u)
#define CANSM_SS_TRCV_NORMAL        ((CanSM_BusSubStateType)1u)
#define CANSM_SS_CC_STOPPED         ((CanSM_BusSubStateType)2u)
#define CANSM_SS_CC_STARTED         ((CanSM_BusSubStateType)3u)
#define CANSM_SS_WAIT_WUV_LEAVE     ((CanSM_BusSubStateType)4u)
#define CANSM_SS_BUS_OFF_CHECK      ((CanSM_BusSubStateType)5u)
#define CANSM_SS_RESTART_CC         ((CanSM_BusSubStateType)6u)
#define CANSM_SS_TX_OFF             ((CanSM_BusSubStateType)7u)
#define CANSM_SS_NO_BUS_OFF         ((CanSM_BusSubStateType)8u)
#define CANSM_SS_TX_TIMEOUT         ((CanSM_BusSubStateType)9u)
#define CANSM_SS_CC_SLEEP           ((CanSM_BusSubStateType)10u)
#define CANSM_SS_TRCV_STANDBY       ((CanSM_BusSubStateType)11u)
#define CANSM_SS_EXIT               ((CanSM_BusSubStateType)0xFFu)

/* ============================ [ 类型 ] ============================ */

typedef uint8_t CanSM_BusStateType;
typedef uint8_t CanSM_BusSubStateType;

/** @brief 用户自定义 bus-off 退避时间回调（NULL = 用配置的固定值） */
typedef void (*CanSM_UserGetBusOffDelayFncType)(NetworkHandleType network,
                                                uint8_t *delayCyclesPtr);

/** @brief 网络运行上下文 */
typedef struct
{
	uint16_t                busOffTimer;          /**< bus-off 退避倒计时（拍） */
	uint16_t                busOffTxEnsuredTimer; /**< 重启后"发送已确保"倒计时 */
	uint16_t                txRecoveryTimer;      /**< TX 超时恢复倒计时 */
	uint8_t                 busOffCounter;        /**< 连续 bus-off 次数 */
	ComM_ModeType           requestedMode;        /**< ComM 最近请求的模式 */
	CanSM_BusStateType      busState;             /**< 大状态 */
	CanSM_BusSubStateType   busSubState;          /**< 子状态 */
	boolean                 bBusOff;              /**< 收到 bus-off 事件标志 */
	boolean                 bTxTimeout;           /**< 收到 TX 超时标志 */
	boolean                 bStartWakeup;         /**< 请求唤醒 */
	boolean                 bStopWakeup;          /**< 请求停止唤醒 */
	Can_ControllerStateType controllerMode;       /**< 最近一次模式指示值 */
	uint16_t                pduModeRepairTimer;  /**< 鎭㈠閿ゅ彛鍐呴噸鏂板姞 PDU 妯″紡鐨勬椂闂达紙鎷嶏級 */
} CanSM_ChannelContextType;

/** @brief 网络配置 */
typedef struct
{
	CanSM_UserGetBusOffDelayFncType UserGetBusOffDelayFnc;
	uint16_t BorTimeL1;             /**< 快速恢复等待 */
	uint16_t BorTimeL2;             /**< 慢速恢复等待 */
	uint16_t BorTimeTxEnsured;      /**< 重启后等发送确保 */
	uint16_t TxRecoveryTime;        /**< TX 超时恢复窗口 */
	uint8_t  BorCounterL1ToL2;      /**< 升级到 L2 的连续次数 */
	uint8_t  ControllerId;
	uint8_t  TransceiverId;
#ifdef USE_COMM
	NetworkHandleType ComMHandle;   /**< 上报 ComM 用的通道号 */
#endif
	boolean  BorTxConfirmationPolling;
	boolean  CanTrcvPnEnabled;
} CanSM_NetworkConfigType;

/** @brief 配置表 */
struct CanSM_Config_s
{
	const CanSM_NetworkConfigType *networks;
	CanSM_ChannelContextType      *contexts;
	uint8_t                        numOfNetworks;
	uint8_t                        ModeRequestRepetitionMax;
	uint16_t                       RequestRepetitionTime;
};

#endif /* CAN_SM_PRIV_H */
