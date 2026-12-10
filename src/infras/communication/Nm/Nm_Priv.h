/**
 * @file    Nm_Priv.h
 * @brief   Nm 私有契约：通道配置与总线类型
 *
 * @details 字段名与 `Nm_Cfg.c` 的指定初始化器一致。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef NM_PRIV_H
#define NM_PRIV_H

#include "ComStack_Types.h"

#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_NM
#endif

/* ============================ [ 总线类型 ] ============================ */

#define NM_BUSNM_CANNM      ((Nm_StandardBusTypeType)0u)
#define NM_BUSNM_FRNM       ((Nm_StandardBusTypeType)1u)
#define NM_BUSNM_J1939NM    ((Nm_StandardBusTypeType)2u)
#define NM_BUSNM_LOCALNM    ((Nm_StandardBusTypeType)3u)
#define NM_BUSNM_UDPNM      ((Nm_StandardBusTypeType)4u)
#define NM_BUSNM_OSEKNM     ((Nm_StandardBusTypeType)5u)

/* ============================ [ 类型 ] ============================ */

typedef uint8_t Nm_StandardBusTypeType;

/** @brief Nm 通道配置 */
typedef struct
{
	Nm_StandardBusTypeType busType;      /**< 具体总线 NM 类型 */
	NetworkHandleType      handle;       /**< 具体总线 NM 的通道号 */
	NetworkHandleType      ComMHandle;   /**< 上报 ComM 的通道号 */
} Nm_ChannelConfigType;

/** @brief 配置表 */
struct Nm_Config_s
{
	const Nm_ChannelConfigType *channelConfigs;
	uint8_t                     numOfChannels;
};

#endif /* NM_PRIV_H */
