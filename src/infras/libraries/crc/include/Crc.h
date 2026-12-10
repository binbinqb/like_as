/**
 * @file    Crc.h
 * @brief   CRC 库公共接口（SWS_CRC 子集）
 *
 * @details 统一签名：`(data, length, startValue, isFirstCall)`。
 *          - `isFirstCall==TRUE`：从算法初始值开始（忽略 startValue）；
 *          - `FALSE`：把 startValue 当作上一段的最终结果继续算。
 *          本工程实际使用 CRC32（BootMeta/FlashLoader/镜像校验），
 *          其余算法保留接口以兼容 AUTOSAR 服务。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CRC_H
#define CRC_H

#include "Std_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* @SWS_Crc_00031 */
uint8_t Crc_CalculateCRC8(const uint8_t *dataPtr, uint32_t length, uint8_t startValue,
                          boolean isFirstCall);

/* @SWS_Crc_00043 */
uint8_t Crc_CalculateCRC8H2F(const uint8_t *dataPtr, uint32_t length, uint8_t startValue,
                             boolean isFirstCall);

/* @SWS_Crc_00002 */
uint16_t Crc_CalculateCRC16(const uint8_t *dataPtr, uint32_t length, uint16_t startValue,
                            boolean isFirstCall);

/* @SWS_Crc_00020：与 zlib.crc32 等价 */
uint32_t Crc_CalculateCRC32(const uint8_t *dataPtr, uint32_t length, uint32_t startValue,
                            boolean isFirstCall);

/* @SWS_Crc_00058 */
uint32_t Crc_CalculateCRC32P4(const uint8_t *dataPtr, uint32_t length, uint32_t startValue,
                              boolean isFirstCall);

#ifdef __cplusplus
}
#endif

#endif /* CRC_H */
