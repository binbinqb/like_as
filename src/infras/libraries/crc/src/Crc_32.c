/**
 * @file    Crc_32.c
 * @brief   CRC32（poly 0x04C11DB7 反射，初值/xorout 0xFFFFFFFF）
 *
 * @details 与 `zlib.crc32` 完全等价；表驱动实现位于 `src/crc32/`
 *          （pycrc 生成）；本文件只做 AUTOSAR 分段语义封装。
 *          BootMeta/FlashLoader/镜像校验都依赖本函数，改实现必须逐字节等价。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Crc.h"

#ifndef DISABLE_CRC32

#define crc_update crc32_update

#include "crc32/crc32.h"
#include "crc32/crc32.c"

uint32_t Crc_CalculateCRC32(const uint8_t *dataPtr, uint32_t length, uint32_t startValue,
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

#endif /* DISABLE_CRC32 */
