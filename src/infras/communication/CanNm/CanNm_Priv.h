/**
 * @file    CanNm_Priv.h
 * @brief   CanNm 私有契约：通道配置、运行上下文与定时器
 *
 * @details 通道配置的字段名必须与 `CanNm_Cfg.c` 的指定初始化器一致；
 *          运行上下文里放状态、标志、NM 报文数据和 5 个定时器。
 *
 *          @section CANNM_PRIV_TIMER 定时器约定
 *          所有时间参数都是"主函数周期数"（`CANNM_MAIN_FUNCTION_PERIOD`）。
 *          定时器值 = 周期数 + 1：每拍减 1，减到 1 即超时；0 表示停止。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANNM_PRIV_H
#define CANNM_PRIV_H

#include "ComStack_Types.h"
#include "NmStack_Types.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_CANNM
#endif

#define CANNM_PDU_BYTE_0        ((CanNm_PduPositionType)0u)
#define CANNM_PDU_BYTE_1        ((CanNm_PduPositionType)1u)
#define CANNM_PDU_OFF           ((CanNm_PduPositionType)2u)
#define CANNM_INVALID_NODE_ID   (0xFFu)

/* NM 报文字节数 */
#define CANNM_PDU_LENGTH        (8u)

/* 控制位向量位定义（@SWS_CanNm_00045 / 00085） */
#define CANNM_CBV_REPEAT_MESSAGE_REQUEST    (0x01u)
#define CANNM_CBV_NM_COORDINATOR_SLEEP      (0x08u)
#define CANNM_CBV_ACTIVE_WAKEUP             (0x10u)
#define CANNM_CBV_PARTIAL_NETWORK_INFO      (0x40u)

/* 运行上下文标志 */
#define CANNM_FLAG_REQUEST                  (0x0001u)  /**< 本地请求网络 */
#define CANNM_FLAG_PASSIVE_START            (0x0002u)  /**< 被动启动请求 */
#define CANNM_FLAG_REPEAT_REQUEST           (0x0004u)  /**< 请求重发 RM */
#define CANNM_FLAG_DISABLE_COMM             (0x0008u)  /**< 禁止发送 */
#define CANNM_FLAG_RX_INDICATION            (0x0010u)  /**< 收到 NM 报文 */
#define CANNM_FLAG_NM_PDU_RECEIVED          (0x0020u)  /**< 至少收到过一帧 */
#define CANNM_FLAG_RX_REPEAT_BIT            (0x0040u)  /**< 对端请求 RM */

/** @brief PDU 内位置类型 */
typedef uint8_t CanNm_PduPositionType;

/** @brief 定时器编号 */
typedef enum
{
	CANNM_TIMER_TX = 0,
	CANNM_TIMER_TX_TIMEOUT,
	CANNM_TIMER_NM_TIMEOUT,
	CANNM_TIMER_REPEAT_MESSAGE,
	CANNM_TIMER_WAIT_BUS_SLEEP,
	CANNM_TIMER_NUM
} CanNm_TimerIdType;

/** @brief 通道配置（字段名与 CanNm_Cfg.c 对齐，禁止改大小写） */
typedef struct
{
	uint16_t ImmediateNmCycleTime;      /**< 立即发送的周期间隔（拍） */
	uint16_t MsgCycleOffset;            /**< 进入重发模式后的首帧偏移（拍） */
	uint16_t MsgCycleTime;              /**< 正常发送周期（拍） */
	uint16_t MsgReducedTime;            /**< 收帧后延迟发送时间（0 = 不延迟） */
	uint16_t MsgTimeoutTime;            /**< 单帧发送超时（拍） */
	uint16_t RepeatMessageTime;         /**< RepeatMessage 持续时间（拍） */
	uint16_t NmTimeoutTime;             /**< 收不到 NM 报文后进入睡眠的等待（拍） */
	uint16_t WaitBusSleepTime;          /**< PrepareBusSleep 到 BusSleep 的等待（拍） */

	PduIdType TxPdu;                    /**< 发送 NM 报文的 CanIf TX PDU */

	uint8_t NodeId;                     /**< 本节点 NM NodeId */
	NetworkHandleType nmNetworkHandle;  /**< 上报 Nm 的通道号 */

	uint8_t ImmediateNmTransmissions;   /**< 立即发送次数（0 = 不连发） */
	CanNm_PduPositionType PduCbvPosition; /**< CBV 所在字节；CANNM_PDU_OFF = 无 */
	CanNm_PduPositionType PduNidPosition; /**< NID 所在字节；CANNM_PDU_OFF = 无 */

	boolean ActiveWakeupBitEnabled;     /**< 主动请求时置 CBV 主动唤醒位 */
	boolean PassiveModeEnabled;         /**< 纯被动节点：不主动发起网络 */
	boolean RepeatMsgIndEnabled;        /**< 收到 RM 请求时上报 Nm */
	boolean NodeDetectionEnabled;       /**< 做节点检测（RM 位） */
} CanNm_ChannelConfigType;

/** @brief 通道运行上下文 */
typedef struct
{
	uint16_t timer[CANNM_TIMER_NUM];    /**< 5 个定时器 */
	uint16_t flags;                     /**< 标志位 */
	Nm_StateType state;                 /**< NM 状态 */
	uint8_t TxCounter;                  /**< 已成功发送帧计数 */
	uint8_t data[CANNM_PDU_LENGTH];     /**< 待发送 NM 报文 */
	uint8_t rxPdu[CANNM_PDU_LENGTH];    /**< 最近收到的 NM 报文 */
} CanNm_ChannelContextType;

/** @brief 配置表 */
struct CanNm_Config_s
{
	const CanNm_ChannelConfigType *ChannelConfigs;
	CanNm_ChannelContextType      *ChannelContexts;
	uint8_t                        numOfChannels;
};

#endif /* CANNM_PRIV_H */
