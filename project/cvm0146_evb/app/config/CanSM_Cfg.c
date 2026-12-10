/**
 * @file    CanSM_Cfg.c
 * @brief   CanSM 的网络配置（bus-off 两级恢复）
 *
 * @generated
 *
 * @details 由 tools/new_config_tool 从 cansm.yaml 生成，不要手改。
 *          两级恢复：L1 快速重试，连续失败超过 BorCounterL1ToL2 次后升级到 L2。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "CanSM.h"
#include "CanSM_Cfg.h"
#include "CanSM_Priv.h"

/* ============================ [ 网络配置 ] ============================ */

static const CanSM_NetworkConfigType CanSM_NetworkConfigs[] = {
	{
		/** @brief 用户自定义的 bus-off 退避时间回调；NULL = 用固定 BorTime */
		.UserGetBusOffDelayFnc    = NULL,
		/** @brief L1（快速恢复）等待时间 */
		.BorTimeL1                = CANSM_CONVERT_MS_TO_MAIN_CYCLES(100u),
		/** @brief L2（慢速恢复）等待时间 */
		.BorTimeL2                = CANSM_CONVERT_MS_TO_MAIN_CYCLES(1000u),
		/** @brief 重启后等"发送已确保"的时间 */
		.BorTimeTxEnsured         = CANSM_CONVERT_MS_TO_MAIN_CYCLES(50u),
		/** @brief Tx 超时恢复窗口 */
		.TxRecoveryTime           = CANSM_CONVERT_MS_TO_MAIN_CYCLES(100u),
		/** @brief 连续 bus-off 超过这个次数就从 L1 升级到 L2 */
		.BorCounterL1ToL2         = 3u,
		/** @brief 控制器号 */
		.ControllerId             = 0u,
		/** @brief 收发器号 */
		.TransceiverId            = 0u,
		/** @brief 上报给 ComM 的通道号，与 ComM_Cfg.c 的 smHandle 对应 */
		.ComMHandle               = 0u,
		/** @brief 不用"轮询 Tx 确认"的方式判断恢复完成 */
		.BorTxConfirmationPolling = FALSE,
		/** @brief 收发器是否支持部分网络（PN） */
		.CanTrcvPnEnabled         = FALSE,
	},
};

/* ============================ [ 运行期上下文 ] ============================ */

static CanSM_ChannelContextType CanSm_ChannelContexts[ARRAY_SIZE(CanSM_NetworkConfigs)];

/* ============================ [ 总表 ] ============================ */

const CanSM_ConfigType CanSM_Config = {
	.networks              = CanSM_NetworkConfigs,
	.contexts              = CanSm_ChannelContexts,
	.numOfNetworks         = (uint8_t)ARRAY_SIZE(CanSM_NetworkConfigs),
	/** @brief 模式请求重发次数上限（CanIf 同步返回，正常一次就成功） */
	.ModeRequestRepetitionMax = 2u,
	.RequestRepetitionTime    = CANSM_CONVERT_MS_TO_MAIN_CYCLES(100u),
};
