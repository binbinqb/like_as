/**
 * @file    Can_Cfg.h
 * @brief   CAN 通道配置的对外声明
 *
 * @details **不含任何厂商头**：本文件会被 `infras/mcal/Can/Can.c` 直接包含，
 *          一旦引入厂商类型，BSW 就被绑死在这颗芯片上，分层也就破了。
 *          厂商相关的邮箱表在 `src/CanAc.c` 内部，不出现在这里。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-11-10 | binbina | 首版：M1 只开 CAN0 |
 */

#ifndef CAN_CFG_H
#define CAN_CFG_H

#include "Can.h"

/* ============================ [ 通道 ] ============================ */

#define CAN_CHL_CAN0            (0u)
#define CAN_CHL_CAN1            (1u)

/** @brief 启用的控制器数量（M2：CAN0 + CAN1 双通道） */
#define CAN_CFG_NUM_CHANNELS    (2u)

/** @brief 驱动厂商标识（自研，取 0；`Can_GetVersionInfo` 用） */
#define CAN_VENDOR_ID           (0u)

/* 波特率不在这里定义：唯一来源是 config/Board/Board.json 的 can[].bitrate，
 * 由 Board.py 生成 BOARD_CAN0_BITRATE / BOARD_CAN1_BITRATE。
 * 以前这里另写一份 500000，Board.json 改了对不上也没人发现（02.1）。 */

/** @brief 采样点，单位 1%（75% 是 CAN 的通用推荐值） */
#define CAN_CFG_SAMPLE_POINT    (75u)

#endif /* CAN_CFG_H */
