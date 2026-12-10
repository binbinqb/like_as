/**
 * @file    PduR.h
 * @brief   PDU Router 公共接口（SWS_PduR 子集）
 *
 * @details PduR 只做一件事：把"来自某模块的 PDU"按静态路由表交给
 *          另一个模块的回调。路由方向与端点由 `PduR_Cfg.c` 决定，
 *          本模块不关心 PDU 内容。
 *
 *          | 入口 | 方向 | 典型调用方 |
 *          |------|------|-----------|
 *          | `PduR_CanIf*` / `PduR_Com*` / `PduR_CanTp*` / `PduR_Dcm*` | 见各自头文件 | 上/下层模块 |
 *          | `PduR_Transmit` | 上层 → 下层 | Com |
 *          | `PduR_TpTransmit` | 上层 → TP 层 | Dcm |
 *
 * @note 本实现只覆盖 CAN 通信链在用的路由类型：
 *       接口型（IF）与传输型（TP）。网关缓冲、路由组开关、多播以外的
 *       特性未实现（项目未使用），接口保留并登记。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef PDUR_H
#define PDUR_H

#include "ComStack_Types.h"

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_PduR_00100 */
#define PDUR_E_PDU_ID_INVALID               (0x02u)
#define PDUR_E_ROUTING_PATH_GROUP_ID_INVALID (0x08u)
#define PDUR_E_PARAM_POINTER                (0x09u)

/* ============================ [ 类型 ] ============================ */

/** @brief 路由组编号（本工程未启用路由组，接口保留） */
typedef uint16_t PduR_RoutingPathGroupIdType;

/** @brief 配置表（结构见 PduR_Priv.h） */
typedef struct PduR_Config_s PduR_ConfigType;

/* ============================ [ 接口 ] ============================ */

/** @brief 初始化（校验配置，不分配资源） */
void PduR_Init(const PduR_ConfigType *ConfigPtr);

/** @brief 读版本信息 */
void PduR_GetVersionInfo(Std_VersionInfoType *versionInfo);

/** @brief 打开一条路由组（本工程无路由组，空实现） */
void PduR_EnableRouting(PduR_RoutingPathGroupIdType id);

/** @brief 关闭一条路由组（本工程无路由组，空实现） */
void PduR_DisableRouting(PduR_RoutingPathGroupIdType id, boolean initialize);

#endif /* PDUR_H */
