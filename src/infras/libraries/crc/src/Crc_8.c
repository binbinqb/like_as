/**
 * @file    Crc_8.c
 * @brief   CRC8（SAE J1850，poly 0x1D，初值/xorout 0xFF，非反射）
 *
 * @details 表驱动实现位于 `src/crc8/`（pycrc 生成，非 AS 派生）；
 *          本文件只做 AUTOSAR 分段语义封装：非首调用先 finalize 上一段结果。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Crc.h"

#define crc_update crc8_update

#include "crc8/crc8.h"
#include "crc8/crc8.c"

uint8_t Crc_CalculateCRC8(const uint8_t *dataPtr, uint32_t length, uint8_t startValue,
                          boolean isFirstCall)
{
	uint8_t crc = startValue;

	if (TRUE != isFirstCall)
	{
		crc = (uint8_t)crc_finalize(crc);
	}
	crc = (uint8_t)crc_update(crc, dataPtr, length);
	crc = (uint8_t)crc_finalize(crc);

	return crc;
}
