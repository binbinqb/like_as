/**
 * @file    Crc_16.c
 * @brief   CRC16 CCITT（poly 0x1021，初值 0xFFFF，xorout 0，非反射）
 *
 * @details 表驱动实现位于 `src/crc16/`（pycrc 生成）；
 *          本文件只做 AUTOSAR 分段语义封装。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Crc.h"

#define crc_update crc16_update

#include "crc16/crc16.h"
#include "crc16/crc16.c"

uint16_t Crc_CalculateCRC16(const uint8_t *dataPtr, uint32_t length, uint16_t startValue,
                            boolean isFirstCall)
{
	uint16_t crc = startValue;

	if (TRUE != isFirstCall)
	{
		crc = (uint16_t)crc_finalize(crc);
	}
	crc = (uint16_t)crc_update(crc, dataPtr, length);
	crc = (uint16_t)crc_finalize(crc);

	return crc;
}
