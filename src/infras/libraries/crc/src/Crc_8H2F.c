/**
 * @file    Crc_8H2F.c
 * @brief   CRC8 H2F（poly 0x2F，初值/xorout 0xFF，非反射）
 *
 * @details 表驱动实现位于 `src/crc8h2f/`（pycrc 生成）；
 *          本文件只做 AUTOSAR 分段语义封装。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Crc.h"

#define crc_update crc8h2f_update

#include "crc8h2f/crc8h2f.h"
#include "crc8h2f/crc8h2f.c"

uint8_t Crc_CalculateCRC8H2F(const uint8_t *dataPtr, uint32_t length, uint8_t startValue,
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
