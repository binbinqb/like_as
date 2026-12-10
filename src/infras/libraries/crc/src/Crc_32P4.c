/**
 * @file    Crc_32P4.c
 * @brief   CRC32P4（poly 0xF4ACFB13 反射，AUTOSAR Profile 4）
 *
 * @details 表驱动实现位于 `src/crc32p4/`（pycrc 生成）；
 *          本文件只做 AUTOSAR 分段语义封装。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Crc.h"

#ifndef DISABLE_CRC32P4

#define crc_update crc32p4_update

#include "crc32p4/crc32p4.h"
#include "crc32p4/crc32p4.c"

uint32_t Crc_CalculateCRC32P4(const uint8_t *dataPtr, uint32_t length, uint32_t startValue,
                              boolean isFirstCall)
{
	uint32_t crc = startValue;

	if (TRUE != isFirstCall)
	{
		crc = crc_finalize(crc);
	}
	crc = crc_update(crc, dataPtr, length);
	crc = crc_finalize(crc);

	return crc;
}

#endif /* DISABLE_CRC32P4 */
