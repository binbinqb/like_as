/**
 * @file    NvM.h
 * @brief   NVRAM Manager 公共接口（SWS_NvM 子集）
 *
 * @details 本工程 NvM 是"自有 AUTOSAR 外观 + MCU 厂家引擎"：
 *          - 本头文件定义对外 API 与状态；
 *          - 实现在 `NvM.c`（项目包装：脏块/队列/状态映射）；
 *          - 真正状态机/CRC/块缓存在 `vendor/nvm`、`vendor/fee`，
 *            通过 `NvM_Port.h` 隔离（不暴露厂商类型）。
 *
 *          未实现的 AUTOSAR API（RestoreBlockDefaults/EraseNvBlock 等）
 *          不在此声明，避免"声明了却没有实现"的链接陷阱。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef NVM_H
#define NVM_H

#include "MemIf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ [ 请求结果 ] ============================ */

#define NVM_REQ_OK                  ((NvM_RequestResultType)0x00u)
#define NVM_REQ_NOT_OK              ((NvM_RequestResultType)0x01u)
#define NVM_REQ_PENDING             ((NvM_RequestResultType)0x02u)
#define NVM_REQ_INTEGRITY_FAILED    ((NvM_RequestResultType)0x03u)
#define NVM_REQ_BLOCK_SKIPPED       ((NvM_RequestResultType)0x04u)
#define NVM_REQ_NV_INVALIDATED      ((NvM_RequestResultType)0x05u)
#define NVM_REQ_CANCELED            ((NvM_RequestResultType)0x06u)
#define NVM_REQ_RESTORED_DEFAULTS   ((NvM_RequestResultType)0x07u)

/* ============================ [ DET 错误码 ] ============================ */

/* @SWS_NvM_91004 */
#define NVM_E_PARAM_BLOCK_ID        (0x0Au)
#define NVM_E_PARAM_BLOCK_DATA_IDX  (0x0Cu)
#define NVM_E_PARAM_ADDRESS         (0x0Du)
#define NVM_E_PARAM_DATA            (0x0Eu)
#define NVM_E_PARAM_POINTER         (0x0Fu)
#define NVM_E_BLOCK_WITHOUT_DEFAULTS (0x11u)
#define NVM_E_UNINIT                (0x14u)
#define NVM_E_BLOCK_PENDING         (0x15u)
#define NVM_E_BLOCK_CONFIG          (0x18u)

/* ============================ [ 类型 ] ============================ */

/* @SWS_NvM_00471 */
typedef uint16_t NvM_BlockIdType;

/* @SWS_NvM_00470 */
typedef uint8_t NvM_RequestResultType;

typedef struct NvM_Config_s NvM_ConfigType;

/* ============================ [ 接口 ] ============================ */

/* @SWS_NvM_00447 */
void NvM_Init(const NvM_ConfigType *configPtr);

/* @SWS_NvM_00464：推进引擎与 WriteAll */
void NvM_MainFunction(void);

/* @SWS_NvM_00454：异步读块（E_OK 仅表示受理） */
Std_ReturnType NvM_ReadBlock(NvM_BlockIdType blockId, void *dstPtr);

/* @SWS_NvM_00455：写块；srcPtr=NULL 表示写该块 RAM 映像 */
Std_ReturnType NvM_WriteBlock(NvM_BlockIdType blockId, const void *srcPtr);

/* @SWS_NvM_00453：标记 RAM 块已改（FALSE 被忽略） */
Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType blockId, boolean blockChanged);

/* @SWS_NvM_00451：最近一次块操作结果（UNINIT → NVM_REQ_NOT_OK） */
Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType blockId,
                                  NvM_RequestResultType *requestResultPtr);

/* 项目扩展：直接取块 RAM 映像与有效载荷长度 */
Std_ReturnType NvM_GetBlockDataPtrAndLength(NvM_BlockIdType blockId, void **dataPtr,
                                            uint16_t *lengthPtr);

/* @SWS_NvM_00460 / 00461 / 00458：多块服务 */
void NvM_ReadAll(void);
void NvM_WriteAll(void);
void NvM_CancelWriteAll(void);

/* 异步引擎完成通知（由 vendor 回调层调用） */
void NvM_JobEndNotification(void);
void NvM_JobErrorNotification(void);

/** @brief 存储栈状态（UNINIT/IDLE/BUSY） */
MemIf_StatusType NvM_GetStatus(void);

/* @SWS_NvM_00452 */
void NvM_GetVersionInfo(Std_VersionInfoType *versionInfo);

#ifdef __cplusplus
}
#endif

#endif /* NVM_H */
