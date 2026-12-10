/**
 * @file    ComM_Priv.h
 * @brief   ComM 私有契约：通道/用户配置与运行上下文
 *
 * @details 字段名与 `ComM_Cfg.c` 的指定初始化器一致。ComM 是"用户请求"到
 *          "总线状态管理（CanSM）+ 网络管理（Nm）"的仲裁层：
 *
 *          @code
 *          用户 RequestComMode(FULL/NO)
 *                ↓ 汇总到通道 requestMode
 *          ComM 通道状态机（5 个状态）
 *                ↓                              ↓
 *          CanSM_RequestComMode()          Nm_NetworkRequest/Release()
 *          @endcode
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef COMM_PRIV_H
#define COMM_PRIV_H

#include "ComStack_Types.h"
#include "Com.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_COMM
#endif

/* ============================ [ 总线类型 ] ============================ */

#define COMM_BUS_TYPE_CAN          ((ComM_BusTypeType)0u)
#define COMM_BUS_TYPE_CDD          ((ComM_BusTypeType)1u)
#define COMM_BUS_TYPE_ETH          ((ComM_BusTypeType)2u)
#define COMM_BUS_TYPE_FR           ((ComM_BusTypeType)3u)
#define COMM_BUS_TYPE_CINTERNAL    ((ComM_BusTypeType)4u)
#define COMM_BUS_TYPE_LIN          ((ComM_BusTypeType)5u)

/* ============================ [ NM 变体 ] ============================ */

#define COMM_NM_VARIANT_FULL       ((ComM_NmVariantType)0u)
#define COMM_NM_VARIANT_LIGHT      ((ComM_NmVariantType)1u)
#define COMM_NM_VARIANT_NONE       ((ComM_NmVariantType)2u)
#define COMM_NM_VARIANT_PASSIVE    ((ComM_NmVariantType)3u)

/* ============================ [ NM 标志 ] ============================ */

#define COMM_NM_FLAG_NETWORK_START      ((ComM_NmFlagType)0x01u)
#define COMM_NM_FLAG_NETWORK_MODE       ((ComM_NmFlagType)0x02u)
#define COMM_NM_FLAG_PREPARE_BUS_SLEEP  ((ComM_NmFlagType)0x04u)
#define COMM_NM_FLAG_BUS_SLEEP          ((ComM_NmFlagType)0x04u)

/* ============================ [ 类型 ] ============================ */

typedef uint8_t ComM_BusTypeType;
typedef uint8_t ComM_NmVariantType;
typedef uint8_t ComM_NmFlagType;

/** @brief 用户上下文 */
typedef struct
{
	ComM_ModeType requestMode;
} ComM_UserContextType;

/** @brief 通道上下文 */
typedef struct
{
	ComM_ModeType  requestMode;          /**< 通道汇总后的用户请求 */
	ComM_StateType state;                /**< 通道状态机 */
	ComM_NmFlagType nmFlag;              /**< Nm 上报的标志 */
	boolean        bCommunicationAllowed; /**< BswM/ECU 是否允许通信 */
} ComM_ChannelContextType;

/** @brief 通道配置 */
typedef struct
{
	const uint8_t              *users;            /**< 关心本通道的用户号表 */
	const Com_IpduGroupIdType  *ComIpduGroupIds;  /**< 本通道的 Com IPDU 组 */
	NetworkHandleType           smHandle;         /**< CanSM 网络句柄 */
	ComM_BusTypeType            busType;          /**< 总线类型 */
	uint8_t                     numOfUsers;
	uint8_t                     numOfComIpduGroups;
	ComM_NmVariantType          NmVariant;        /**< NM 变体 */
	NetworkHandleType           nmHandle;         /**< Nm 通道句柄 */
} ComM_ChannelConfigType;

/** @brief 用户配置 */
typedef struct
{
	const uint8_t *channels;    /**< 本用户关心的通道号表 */
	uint8_t        numOfChannels;
} ComM_UserConfigType;

/** @brief 配置表 */
struct ComM_Config_s
{
	const ComM_ChannelConfigType *channelConfigs;
	ComM_ChannelContextType      *channelContexts;
	const ComM_UserConfigType    *userConfigs;
	ComM_UserContextType         *userContexts;
	uint8_t                       numOfChannels;
	uint8_t                       numOfUsers;
};

#endif /* COMM_PRIV_H */
