/**
 * @file    Com.h
 * @brief   Communication 公共接口（SWS_Com 子集）
 *
 * @details 本工程 Com 是"信号打包层"：应用按信号 ID 读写，Com 负责位级
 *          打包/解包、I-PDU 组门控、周期发送与发送失败重试。
 *
 *          @note 句柄语义（重写/设计时必须分清）：
 *          - `Com_SignalIdType` = 信号数组下标；
 *          - `Com_IpduGroupIdType` = I-PDU 组号（位图位）；
 *          - `Com_RxIndication/Com_TxConfirmation` 的 PduId = **Com IPdu 下标**；
 *          - `Com_IPduTxConfigType.TxPduId` = **PduR 路径号**（不是 CanIf PDU）。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef COM_H
#define COM_H

#include "ComStack_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 返回值 / DET ] ============================ */

/* @SWS_Com_00865 */
#define COM_SERVICE_NOT_AVAILABLE   ((Std_ReturnType)0x80u)
#define COM_BUSY                    ((Std_ReturnType)0x81u)

/* @SWS_Com_91014 */
#define COM_E_PARAM                 (0x01u)
#define COM_E_UNINIT                (0x02u)
#define COM_E_PARAM_POINTER         (0x03u)
#define COM_E_INIT_FAILED           (0x04u)
#define COM_E_INVALID_SIGNALID      (0x05u)
#define COM_E_INVALID_RXPDUID       (0x06u)
#define COM_E_INVALID_TXPDUID       (0x07u)

/* ============================ [ Dcm 通信控制 ] ============================ */

#define COM_DCM_COM_MODE_TX_DISABLED    ((Com_DcmComModeType)0x01u)
#define COM_DCM_COM_MODE_RX_DISABLED    ((Com_DcmComModeType)0x02u)

#define COM_DCM_COM_CTRL_ENABLE_BOTH            ((Com_DcmComCtrlType)0x00u)
#define COM_DCM_COM_CTRL_ENABLE_RX_DISABLE_TX   ((Com_DcmComCtrlType)0x01u)
#define COM_DCM_COM_CTRL_DISABLE_RX_ENABLE_TX   ((Com_DcmComCtrlType)0x02u)
#define COM_DCM_COM_CTRL_DISABLE_BOTH           ((Com_DcmComCtrlType)0x03u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_Com_00819；@note 枚举顺序保持项目历史值（COM_INIT=0），不改 */
typedef enum
{
	COM_INIT,
	COM_UNINIT
} Com_StatusType;

/* @SWS_Com_00820 */
typedef uint16_t Com_SignalIdType;

/* @SWS_Com_00821 */
typedef uint16_t Com_SignalGroupIdType;

/* @SWS_Com_00822 */
typedef uint16_t Com_IpduGroupIdType;

/* @SWS_Com_00825 */
typedef struct Com_Config_s Com_ConfigType;

typedef uint8_t Com_DcmComCtrlType;
typedef uint8_t Com_DcmComModeType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_Com_00432 */
void Com_Init(const Com_ConfigType *config);

/* @SWS_Com_00130 */
void Com_DeInit(void);

/* I-PDU 组控制 */
void Com_IpduGroupStart(Com_IpduGroupIdType ipduGroupId, boolean initialize);
void Com_IpduGroupStop(Com_IpduGroupIdType ipduGroupId);
void Com_EnableReceptionDM(Com_IpduGroupIdType ipduGroupId);
void Com_DisableReceptionDM(Com_IpduGroupIdType ipduGroupId);

Com_StatusType Com_GetStatus(void);

/* 信号读写 */
Std_ReturnType Com_SendSignal(Com_SignalIdType signalId, const void *signalDataPtr);
Std_ReturnType Com_SendDynSignal(Com_SignalIdType signalId, const void *signalDataPtr,
                                 uint16_t length);
/**
 * @brief Read the latest value of one signal from its I-Pdu buffer.
 * @param[in]  signalId      Signal array index.
 * @param[out] signalDataPtr Caller result buffer; must not overlap the signal's
 *                           I-Pdu buffer.
 * @return E_OK / E_NOT_OK (update bit not set, parameter out of range, raw signal
 *         length larger than its I-Pdu, or unsupported endianness).
 * @note Snapshot consistency covers a single call only: the signal update bit and
 *       this signal's bytes are taken from the same received frame. Reading several
 *       signals of one frame through separate calls is not guaranteed to return the
 *       same frame, and a caller buffer that overlaps the I-Pdu buffer is outside
 *       the guarantee.
 */
Std_ReturnType Com_ReceiveSignal(Com_SignalIdType signalId, void *signalDataPtr);
Std_ReturnType Com_ReceiveDynSignal(Com_SignalIdType signalId, void *signalDataPtr,
                                    uint16_t *length);

/* 信号组（本项目未使用，保留接口） */
Std_ReturnType Com_SendSignalGroup(Com_SignalGroupIdType signalGroupId);
Std_ReturnType Com_ReceiveSignalGroup(Com_SignalGroupIdType signalGroupId);
Std_ReturnType Com_SendSignalGroupArray(Com_SignalGroupIdType signalGroupId,
                                        const uint8_t *signalGroupArrayPtr);
Std_ReturnType Com_ReceiveSignalGroupArray(Com_SignalGroupIdType signalGroupId,
                                           uint8_t *signalGroupArrayPtr);

/* 无更新位信号失效处理（本项目未使用） */
Std_ReturnType Com_InvalidateSignal(Com_SignalIdType signalId);
Std_ReturnType Com_InvalidateSignalGroup(Com_SignalGroupIdType signalGroupId);

/* 触发发送 */
Std_ReturnType Com_TriggerIPDUSend(PduIdType pduId);
Std_ReturnType Com_TriggerIPDUSendWithMetaData(PduIdType pduId, const uint8_t *metaData);
void Com_SwitchIpduTxMode(PduIdType pduId, boolean mode);

/* PduR 回调 */
Std_ReturnType Com_TriggerTransmit(PduIdType txPduId, PduInfoType *pduInfoPtr);
void Com_RxIndication(PduIdType rxPduId, const PduInfoType *pduInfoPtr);
void Com_TpRxIndication(PduIdType id, Std_ReturnType result);
void Com_TxConfirmation(PduIdType txPduId, Std_ReturnType result);
void Com_TpTxConfirmation(PduIdType id, Std_ReturnType result);
BufReq_ReturnType Com_StartOfReception(PduIdType id, const PduInfoType *info,
                                       PduLengthType tpSduLength, PduLengthType *bufferSizePtr);
BufReq_ReturnType Com_CopyRxData(PduIdType id, const PduInfoType *info,
                                 PduLengthType *bufferSizePtr);
BufReq_ReturnType Com_CopyTxData(PduIdType id, const PduInfoType *info,
                                 const RetryInfoType *retry, PduLengthType *availableDataPtr);

/* 周期主函数 */
void Com_MainFunctionRx(void);
void Com_MainFunctionTx(void);
void Com_MainFunction(void);
void Com_MainFunction_Fast(void);

/* Dcm 0x28 通信控制 */
void Com_DcmCommunicationControl(Com_DcmComCtrlType comCtrlMode);

/* @SWS_Com_00426 */
void Com_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* COM_H */
