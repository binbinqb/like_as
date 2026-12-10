/**
 * @file    CanTp_Cfg.c
 * @brief   CanTp 通道表：boot 版（由 tools/new_config_tool 从 cantp.yaml 生成）
 *
 * @generated
 *
 * @details App 与 Boot 各一份：参数与时序头文件共享，区别只在各自镜像的
 *          CanIf / PduR 编号（宏在编译时解析），避免两边参数分叉。
 *          改参数请改 cantp.yaml，然后跑 tool.py cantp-generate --write。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanTp_Cfg.h"
#include "CanTp.h"
#include "CanTp_Priv.h"

#include "CanIf_Cfg.h"
#include "PduR_Cfg.h"

/* ============================ [ 数据 ] ============================ */

/**
 * @brief 通道的 N-PDU 收发缓冲
 * @note  这是一个 CAN 帧的落点，不是整包缓冲；长度必须 >= LL_DL。
 */
static uint8_t CanTp_P2PData[CANTP_CFG_DATA_SIZE];

/** @brief 通道配置表（下标即通道号） */
static const CanTp_ChannelConfigType CanTp_ChannelConfigs[CANTP_CFG_NUM_CHANNELS] = {
	{
		.data = CanTp_P2PData,
		.AddressingFormat = CANTP_STANDARD,
		.CanIfTxPduId = (PduIdType)CANIF_TX_DIAG_RESP,
		.PduR_RxPduId = (PduIdType)PDUR_CANTP_TO_DCM_RX,
		.PduR_TxPduId = (PduIdType)PDUR_DCM_TO_CANTP_TX,
		.N_As = (uint16_t)CANTP_CFG_N_AS,
		.N_Bs = (uint16_t)CANTP_CFG_N_BS,
		.N_Cr = (uint16_t)CANTP_CFG_N_CR,
		.STmin = (uint8_t)CANTP_CFG_STMIN,
		.BS = (uint8_t)CANTP_CFG_BS,
		.N_TA = 0u,   /* STANDARD 寻址不用 */
		.CanTpRxWftMax = (uint8_t)CANTP_CFG_RX_WFT_MAX,
		.LL_DL = (uint8_t)CANTP_CFG_LL_DL,
		.padding = (uint8_t)CANTP_CFG_PADDING,
		.comType = CANTP_PHYSICAL,
	},
};

/** @brief 通道运行上下文（状态机、定时器、SN 等），运行期改写 */
static CanTp_ChannelContextType CanTp_ChannelContexts[CANTP_CFG_NUM_CHANNELS];

/* ============================ [ 总表 ] ============================ */

const CanTp_ConfigType CanTp_Config = {
	CanTp_ChannelConfigs,
	CanTp_ChannelContexts,
	(uint8_t)ARRAY_SIZE(CanTp_ChannelConfigs),
};
