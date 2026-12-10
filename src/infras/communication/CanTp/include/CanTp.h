/**
 * @file    CanTp.h
 * @brief   CAN Transport Layer 公共接口（SWS_CanTp 子集，ISO 15765-2）
 *
 * @details 本实现覆盖经典 CAN、标准寻址、单物理通道：
 *          单帧收发、多帧发送（等流控）、多帧接收（发流控），
 *          含 N_As / N_Bs / N_Cr 超时与 STmin/BS/WFTmax 处理。
 *
 *          未实现（项目未使用，接口不声明）：功能寻址、扩展寻址、FD 大帧、
 *          取消传输、运行时改参数。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANTP_H
#define CANTP_H

#include "ComStack_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_CanTp_00293 */
#define CANTP_E_PARAM_CONFIG        (0x01u)
#define CANTP_E_PARAM_ID            (0x02u)
#define CANTP_E_PARAM_POINTER       (0x03u)
#define CANTP_E_INIT_FAILED         (0x04u)
#define CANTP_E_UNINIT              (0x20u)
#define CANTP_E_INVALID_TX_ID       (0x30u)
#define CANTP_E_INVALID_RX_ID       (0x40u)

/* ============================ [ 类型 ] ============================ */

/** @brief 配置表（结构见 CanTp_Priv.h） */
typedef struct CanTp_Config_s CanTp_ConfigType;

/* ============================ [ 接口 ] ============================ */

/** @brief 初始化全部通道 */
void CanTp_Init(const CanTp_ConfigType *config);

/** @brief 复位单个通道到空闲 */
void CanTp_InitChannel(uint8_t channel);

/** @brief 收到一帧 N-PDU（CanIf → PduR → CanTp） */
void CanTp_RxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr);

/** @brief 一帧 N-PDU 发送完成（CanIf → PduR → CanTp） */
void CanTp_TxConfirmation(PduIdType txPduId, Std_ReturnType result);

/** @brief 开始发送一条 SDU（PduR → CanTp），忙时返回 E_NOT_OK */
Std_ReturnType CanTp_Transmit(PduIdType txPduId, const PduInfoType *pduInfoPtr);

/** @brief 10 ms 主函数：超时与流控等待 */
void CanTp_MainFunction(void);

/** @brief 单通道 10 ms 主函数 */
void CanTp_MainFunction_Channel(uint8_t channel);

/** @brief 1 ms 主函数：STmin 间隔与发送重试 */
void CanTp_MainFunction_Fast(void);

/** @brief 单通道 1 ms 主函数 */
void CanTp_MainFunction_ChannelFast(uint8_t channel);

/** @brief 读版本信息 */
void CanTp_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* CANTP_H */
