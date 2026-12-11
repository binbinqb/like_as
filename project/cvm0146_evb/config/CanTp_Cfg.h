/**
 * @file    CanTp_Cfg.h
 * @brief   CAN Transport Layer 的通道编号与时序参数
 *
 * @generated
 *
 * @details 由 tools/new_config_tool 从 cantp.yaml 生成，不要手改。
 *          时间常量的单位是"主函数周期数"，不是毫秒：
 *          `CANTP_CONVERT_MS_TO_MAIN_CYCLES(1000)` = 100 个 10 ms 周期。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANTP_CFG_H
#define CANTP_CFG_H

/* ============================ [ 通道 ] ============================ */

/** @brief 物理寻址诊断通道（0x7E0 收 / 0x7E8 发） */
#define CANTP_CHL_P2P               (0u)

/** @brief 通道总数 */
#define CANTP_CFG_NUM_CHANNELS      (1u)

/* ============================ [ 周期 ] ============================ */

/** @brief `CanTp_MainFunction()` 的调用周期（ms），必须与主循环一致 */
#define CANTP_MAIN_FUNCTION_PERIOD  (10u)

/**
 * @brief `CanTp_MainFunction_Fast()` 的实际调度周期（ms）
 *
 * @details STmin 按它换算成"实际经过拍数"：亚毫秒值和不能被本周期整除
 *          的值向上取整到 1 拍，保证协议下限。本工程 Fast 与 Main 同在
 *          10 ms 周期表里，所以是 10。
 */
#define CANTP_CFG_FAST_FUNCTION_PERIOD (10u)

/** @brief 毫秒 → 主函数周期数（向上取整，宁可多等不早超时） */
#define CANTP_CONVERT_MS_TO_MAIN_CYCLES(x)                                         \
	(((x) + CANTP_MAIN_FUNCTION_PERIOD - 1u) / CANTP_MAIN_FUNCTION_PERIOD)

/* ============================ [ 时序（ISO 15765-2） ] ============================ */

/** @brief N_As：发送方等"CAN 帧发出去"的超时 */
#define CANTP_CFG_N_AS              CANTP_CONVERT_MS_TO_MAIN_CYCLES(1000u)

/** @brief N_Bs：发送方等"收到流控帧"的超时 */
#define CANTP_CFG_N_BS              CANTP_CONVERT_MS_TO_MAIN_CYCLES(1000u)

/** @brief N_Cr：接收方等"收到下一个连续帧"的超时 */
#define CANTP_CFG_N_CR              CANTP_CONVERT_MS_TO_MAIN_CYCLES(1000u)

/** @brief STmin：两个连续帧之间的最小间隔（ms），0 = 尽快发。接收方回给对端的编码 */
#define CANTP_CFG_STMIN             (0u)

/** @brief BS：块大小，一帧流控允许对方连发几个 CF。0 = 不再发流控 */
#define CANTP_CFG_BS                (8u)

/** @brief 接收方最多发几个"wait"流控（不能是 0xFF） */
#define CANTP_CFG_RX_WFT_MAX        (8u)

/** @brief 链路层数据长度：经典 CAN 是 8 */
#define CANTP_CFG_LL_DL             (8u)

/** @brief 帧内填充值（0xCC 便于在分析仪上区分填充与数据） */
#define CANTP_CFG_PADDING           (0xCCu)

/** @brief 单通道 N-PDU 缓冲长度（>= LL_DL，留够一帧即可） */
#define CANTP_CFG_DATA_SIZE         (64u)

/* ============================ [ 行为开关 ] ============================ */

/**
 * @brief 用"发送确认"驱动分段状态机
 *
 * @details 打开：`CanTp_SendCF()` 之后由 `CanTp_TxConfirmation()`（CanIf 的
 *          发送完成）推进；关闭：靠 1 ms 的 `CanTp_MainFunction_Fast()`
 *          无条件推进，且完全绕过 STmin。本工程用前者，STmin 语义才正确。
 */
#define CANTP_USE_TX_CONFIRMATION

/** @brief 收发确认在 CAN 中断上下文里跑（CVM0146） */
#define USE_CANTP_CRITICAL

#endif /* CANTP_CFG_H */
