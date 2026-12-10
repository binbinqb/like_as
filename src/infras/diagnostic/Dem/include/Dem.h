/**
 * @file    Dem.h
 * @brief   诊断事件管理公共接口（SWS_Dem 子集）
 *
 * @details 本项目 Dem 是"够用"的简化实现：DTC 状态表 + NvM 持久化 +
 *          Dcm 的 0x14/0x19 后端，不做完整去抖/老化/冻结帧矩阵。
 *
 *          对外分三类：
 *          1. 初始化与周期：`Dem_PreInit/Init/Shutdown/MainFunction`；
 *          2. 事件上报（应用/平台）：`Dem_SetEventStatus*`、查询与清事件；
 *          3. Dcm 查询（0x14/0x19）：DTC 过滤、数量、遍历、清除。
 *
 *          未实现的接口（冻结帧/扩展数据/镜像内存等）保留声明，
 *          供后续扩展；未实现的函数不链接，调用前需确认 Dem.c 已提供。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef DEM_H
#define DEM_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 操作周期 ] ============================ */

#define DEM_OPERATION_CYCLE_POWER       (0u)
#define DEM_OPERATION_CYCLE_IGNITION    (1u)

/* ============================ [ UDS 状态位 ] ============================ */

#define DEM_UDS_STATUS_TF       ((Dem_UdsStatusByteType)0x01u)  /* testFailed */
#define DEM_UDS_STATUS_TFTOC    ((Dem_UdsStatusByteType)0x02u)  /* 本周期失败过 */
#define DEM_UDS_STATUS_PDTC     ((Dem_UdsStatusByteType)0x04u)  /* pending */
#define DEM_UDS_STATUS_CDTC     ((Dem_UdsStatusByteType)0x08u)  /* confirmed */
#define DEM_UDS_STATUS_TNCSLC   ((Dem_UdsStatusByteType)0x10u)  /* 清码后未完成测试 */
#define DEM_UDS_STATUS_TFSLC    ((Dem_UdsStatusByteType)0x20u)  /* 清码后失败过 */
#define DEM_UDS_STATUS_TNCTOC   ((Dem_UdsStatusByteType)0x40u)  /* 本周期未完成测试 */
#define DEM_UDS_STATUS_WIR      ((Dem_UdsStatusByteType)0x80u)  /* 警告灯请求 */

/* ============================ [ 事件状态 ] ============================ */

#define DEM_EVENT_STATUS_PASSED                 ((Dem_EventStatusType)0x00u)
#define DEM_EVENT_STATUS_FAILED                 ((Dem_EventStatusType)0x01u)
#define DEM_EVENT_STATUS_PREPASSED              ((Dem_EventStatusType)0x02u)
#define DEM_EVENT_STATUS_PREFAILED              ((Dem_EventStatusType)0x03u)
#define DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED  ((Dem_EventStatusType)0x04u)
#define DEM_EVENT_STATUS_UNKNOWN                ((Dem_EventStatusType)0xFFu)

/* ============================ [ DTC 格式 / 来源 ] ============================ */

#define DEM_DTC_FORMAT_OBD      ((Dem_DTCFormatType)0x00u)
#define DEM_DTC_FORMAT_UDS      ((Dem_DTCFormatType)0x01u)
#define DEM_DTC_FORMAT_J1939    ((Dem_DTCFormatType)0x02u)

#define DEM_DTC_ORIGIN_PRIMARY_MEMORY       ((Dem_DTCOriginType)0x0001u)
#define DEM_DTC_ORIGIN_MIRROR_MEMORY        ((Dem_DTCOriginType)0x0002u)
#define DEM_DTC_ORIGIN_PERMANENT_MEMORY     ((Dem_DTCOriginType)0x0003u)
#define DEM_DTC_ORIGIN_OBD_RELEVANT_MEMORY  ((Dem_DTCOriginType)0x0004u)

/* ============================ [ 监控初始化原因 ] ============================ */

#define DEM_INIT_MONITOR_CLEAR              ((Dem_InitMonitorReasonType)0x01u)
#define DEM_INIT_MONITOR_RESTART            ((Dem_InitMonitorReasonType)0x02u)
#define DEM_INIT_MONITOR_REENABLED          ((Dem_InitMonitorReasonType)0x03u)
#define DEM_INIT_MONITOR_STORAGE_REENABLED  ((Dem_InitMonitorReasonType)0x04u)

/* ============================ [ 监控状态 ] ============================ */

#define DEM_MONITOR_STATUS_TF       ((Dem_MonitorStatusType)0x01u)
#define DEM_MONITOR_STATUS_TNCTOC   ((Dem_MonitorStatusType)0x02u)

/* ============================ [ DTC 种类 / 请求 ] ============================ */

#define DEM_DTC_KIND_ALL_DTCS               ((Dem_DTCKindType)0x01u)
#define DEM_DTC_KIND_EMISSION_REL_DTCS      ((Dem_DTCKindType)0x02u)

#define DEM_FIRST_FAILED_DTC                ((Dem_DTCRequestType)0x01u)
#define DEM_MOST_RECENT_FAILED_DTC          ((Dem_DTCRequestType)0x02u)
#define DEM_FIRST_DET_CONFIRMED_DTC         ((Dem_DTCRequestType)0x03u)
#define DEM_MOST_REC_DET_CONFIRMED_DTC      ((Dem_DTCRequestType)0x04u)

/* ============================ [ DTC 严重度 ] ============================ */

#define DEM_SEVERITY_NO_SEVERITY                ((Dem_DTCSeverityType)0x00u)
#define DEM_SEVERITY_WWHOBD_CLASS_NO_CLASS      ((Dem_DTCSeverityType)0x01u)
#define DEM_SEVERITY_WWHOBD_CLASS_A             ((Dem_DTCSeverityType)0x02u)
#define DEM_SEVERITY_WWHOBD_CLASS_B1            ((Dem_DTCSeverityType)0x04u)
#define DEM_SEVERITY_WWHOBD_CLASS_B2            ((Dem_DTCSeverityType)0x08u)
#define DEM_SEVERITY_WWHOBD_CLASS_C             ((Dem_DTCSeverityType)0x10u)
#define DEM_SEVERITY_MAINTENANCE_ONLY           ((Dem_DTCSeverityType)0x20u)
#define DEM_SEVERITY_CHECK_AT_NEXT_HALT         ((Dem_DTCSeverityType)0x40u)
#define DEM_SEVERITY_CHECK_IMMEDIATELY          ((Dem_DTCSeverityType)0x80u)

/* ============================ [ 去抖状态 ] ============================ */

#define DEM_TEMPORARILY_DEFECTIVE   ((Dem_DebouncingStateType)0x01u)
#define DEM_FINALLY_DEFECTIVE       ((Dem_DebouncingStateType)0x02u)
#define DEM_TEMPORARILY_HEALED      ((Dem_DebouncingStateType)0x04u)
#define DEM_TEST_COMPLETE           ((Dem_DebouncingStateType)0x05u)
#define DEM_DTR_UPDATE              ((Dem_DebouncingStateType)0x10u)

#define DEM_DEBOUNCE_STATUS_FREEZE  ((Dem_DebounceResetStatusType)0x00u)
#define DEM_DEBOUNCE_STATUS_RESET   ((Dem_DebounceResetStatusType)0x01u)

/* ============================ [ 操作周期状态 ] ============================ */

#define DEM_OPERATION_CYCLE_STOPPED ((Dem_OperationCycleStateType)0u)
#define DEM_OPERATION_CYCLE_STARTED ((Dem_OperationCycleStateType)1u)

/* ============================ [ 返回值 ] ============================ */

/* @SWS_Dem_00599 @SWS_Dem_00666 */
#define DEM_BUFFER_TOO_SMALL    ((Std_ReturnType)21u)
#define DEM_PENDING             ((Std_ReturnType)4u)
#define DEM_CLEAR_BUSY          ((Std_ReturnType)5u)
#define DEM_CLEAR_MEMORY_ERROR  ((Std_ReturnType)6u)
#define DEM_CLEAR_FAILED        ((Std_ReturnType)7u)
#define DEM_WRONG_DTC           ((Std_ReturnType)8u)
#define DEM_WRONG_DTCORIGIN     ((Std_ReturnType)9u)
#define DEM_E_NO_DTC_AVAILABLE  ((Std_ReturnType)10u)
#define DEM_E_NO_FDC_AVAILABLE  ((Std_ReturnType)14u)
#define DEM_BUSY                ((Std_ReturnType)22u)
#define DEM_NO_SUCH_ELEMENT     ((Std_ReturnType)48u)

/* @SWS_Dem_00173：DET 错误码 */
#define DEM_E_WRONG_CONFIGURATION   (0x10u)
#define DEM_E_PARAM_POINTER         (0x11u)
#define DEM_E_PARAM_DATA            (0x12u)
#define DEM_E_PARAM_LENGTH          (0x13u)
#define DEM_E_INIT_FAILED           (0x14u)
#define DEM_E_UNINIT                (0x20u)
#define DEM_E_WRONG_CONDITION       (0x40u)
#define DEM_E_INVALID_OBDMID        (0x50u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_Dem_00925 */
typedef uint16_t Dem_EventIdType;
typedef uint16_t Dem_DtcIdType;

/* @SWS_Dem_00926 */
typedef uint8_t Dem_EventStatusType;

/* @SWS_Dem_00928 */
typedef uint8_t Dem_UdsStatusByteType;

/* @SWS_Dem_00933 */
typedef uint8_t Dem_DTCFormatType;

/* @SWS_Dem_00942 */
typedef uint8_t Dem_InitMonitorReasonType;

/* @SWS_Dem_91036 */
typedef uint32_t Dem_MonitorDataType;

/* @SWS_Dem_91005 */
typedef uint8_t Dem_MonitorStatusType;

/* @SWS_Dem_00932 */
typedef uint8_t Dem_DTCKindType;

/* @SWS_Dem_00934 */
typedef uint16_t Dem_DTCOriginType;

/* @SWS_Dem_00935 */
typedef uint8_t Dem_DTCRequestType;

/* @SWS_Dem_00927 */
typedef uint8_t Dem_DebounceResetStatusType;

/* @SWS_Dem_00937 */
typedef uint8_t Dem_DTCSeverityType;

/* @SWS_Dem_01000 */
typedef uint8_t Dem_DebouncingStateType;

typedef uint8_t Dem_OperationCycleStateType;

/* @SWS_Dem_00924 */
typedef struct Dem_Config_s Dem_ConfigType;

/* ============================ [ 初始化 / 周期 ] ============================ */

/* @SWS_Dem_00179 */
void Dem_PreInit(void);
/* @SWS_Dem_00181 */
void Dem_Init(const Dem_ConfigType *configPtr);
/* @SWS_Dem_00182 */
void Dem_Shutdown(void);
/* @SWS_Dem_00266 */
void Dem_MainFunction(void);

/* ============================ [ Dcm 查询：0x14 / 0x19 后端 ] ============================ */

/* @SWS_Dem_00213 */
Std_ReturnType Dem_GetDTCStatusAvailabilityMask(uint8_t clientId,
                                                Dem_UdsStatusByteType *dtcStatusMask,
                                                Dem_DTCOriginType dtcOrigin);

/* @SWS_Dem_00208 */
Std_ReturnType Dem_SetDTCFilter(uint8_t clientId, uint8_t dtcStatusMask,
                                Dem_DTCFormatType dtcFormat, Dem_DTCOriginType dtcOrigin,
                                boolean filterWithSeverity,
                                Dem_DTCSeverityType dtcSeverityMask,
                                boolean filterForFaultDetectionCounter);

/* @SWS_Dem_00214 */
Std_ReturnType Dem_GetNumberOfFilteredDTC(uint8_t clientId, uint16_t *numberOfFilteredDTC);

/* @SWS_Dem_00215 */
Std_ReturnType Dem_GetNextFilteredDTC(uint8_t clientId, uint32_t *dtc, uint8_t *dtcStatus);

/* @SWS_Dem_00227 */
Std_ReturnType Dem_GetNextFilteredDTCAndFDC(uint8_t clientId, uint32_t *dtc,
                                            sint8_t *dtcFaultDetectionCounter);

/* @SWS_Dem_00281 */
Std_ReturnType Dem_GetNextFilteredDTCAndSeverity(uint8_t clientId, uint32_t *dtc,
                                                 uint8_t *dtcStatus,
                                                 Dem_DTCSeverityType *dtcSeverity,
                                                 uint8_t *dtcFunctionalUnit);

/* @SWS_Dem_00209 */
Std_ReturnType Dem_SetFreezeFrameRecordFilter(uint8_t clientId, Dem_DTCFormatType dtcFormat);

/* @SWS_Dem_00224 */
Std_ReturnType Dem_GetNextFilteredRecord(uint8_t clientId, uint32_t *dtc,
                                         uint8_t *recordNumber);

/* @SWS_Dem_00218 */
Std_ReturnType Dem_GetDTCByOccurrenceTime(uint8_t clientId, Dem_DTCRequestType dtcRequest,
                                          uint32_t *dtc);

/* @SWS_Dem_91016 */
Std_ReturnType Dem_SelectDTC(uint8_t clientId, uint32_t dtc, Dem_DTCFormatType dtcFormat,
                             Dem_DTCOriginType dtcOrigin);

/* @SWS_Dem_00665 */
Std_ReturnType Dem_ClearDTC(uint8_t clientId);

/* @SWS_Dem_00242 / 00243 */
Std_ReturnType Dem_DisableDTCSetting(uint8_t clientId);
Std_ReturnType Dem_EnableDTCSetting(uint8_t clientId);

/* @SWS_Dem_00233 / 00234 */
Std_ReturnType Dem_DisableDTCRecordUpdate(uint8_t clientId);
Std_ReturnType Dem_EnableDTCRecordUpdate(uint8_t clientId);

/* 冻结帧 / 扩展数据（本工程未启用，保留接口） */
Std_ReturnType Dem_GetSizeOfExtendedDataRecordSelection(uint8_t clientId,
                                                        uint16_t *sizeOfExtendedDataRecord);
Std_ReturnType Dem_GetSizeOfFreezeFrameSelection(uint8_t clientId,
                                                 uint16_t *sizeOfFreezeFrame);
Std_ReturnType Dem_GetNextExtendedDataRecord(uint8_t clientId, uint8_t *destBuffer,
                                             uint16_t *bufSize);
Std_ReturnType Dem_GetNextFreezeFrameData(uint8_t clientId, uint8_t *destBuffer,
                                          uint16_t *bufSize);
Std_ReturnType Dem_SelectExtendedDataRecord(uint8_t clientId, uint8_t extendedDataNumber);
Std_ReturnType Dem_SelectFreezeFrameData(uint8_t clientId, uint8_t recordNumber);
Std_ReturnType Dem_GetNumberOfFreezeFrameRecords(uint8_t clientId,
                                                 uint16_t *numberOfFilteredRecords);

/* ============================ [ 事件接口 ] ============================ */

/* @SWS_Dem_00683 */
Std_ReturnType Dem_ResetEventDebounceStatus(Dem_EventIdType eventId,
                                            Dem_DebounceResetStatusType debounceResetStatus);

/* @SWS_Dem_00679 */
Std_ReturnType Dem_SetOperationCycleState(uint8_t operationCycleId,
                                          Dem_OperationCycleStateType cycleState);

/* @SWS_Dem_00194 */
Std_ReturnType Dem_RestartOperationCycle(uint8_t operationCycleId);

/* @SWS_Dem_00183 */
Std_ReturnType Dem_SetEventStatus(Dem_EventIdType eventId, Dem_EventStatusType eventStatus);

/* @SWS_Dem_91037 */
Std_ReturnType Dem_SetEventStatusWithMonitorData(Dem_EventIdType eventId,
                                                 Dem_EventStatusType eventStatus,
                                                 Dem_MonitorDataType monitorData0,
                                                 Dem_MonitorDataType monitorData1);

/* @SWS_Dem_00556 */
Std_ReturnType Dem_SetStorageCondition(uint8_t storageConditionId, boolean conditionFulfilled);

/* @SWS_Dem_00185 */
Std_ReturnType Dem_ResetEventStatus(Dem_EventIdType eventId);

/* @SWS_Dem_00188 */
Std_ReturnType Dem_PrestoreFreezeFrame(Dem_EventIdType eventId);

/* @SWS_Dem_00201 */
Std_ReturnType Dem_SetEnableCondition(uint8_t enableConditionId, boolean conditionFulfilled);

/* @SWS_Dem_01080 */
Std_ReturnType Dem_SetEventAvailable(Dem_EventIdType eventId, boolean availableStatus);

/* @SWS_Dem_00203 */
Std_ReturnType Dem_GetFaultDetectionCounter(Dem_EventIdType eventId,
                                            sint8_t *faultDetectionCounter);

/* @SWS_Dem_91008 */
Std_ReturnType Dem_GetEventUdsStatus(Dem_EventIdType eventId,
                                     Dem_UdsStatusByteType *udsStatusByte);

/* @SWS_Dem_00177 */
void Dem_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* DEM_H */
