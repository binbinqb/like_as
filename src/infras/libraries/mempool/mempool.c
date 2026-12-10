/**
 * @file    mempool.c
 * @brief   固定尺寸内存块池实现
 *
 * @details 空闲块用侵入式单链表管理：初始化时把所有块串起来，alloc 取头、
 *          free 插头；簇按"第一个能装下的池"分配，free 时按地址反查池。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "mempool.h"
#include "Std_Critical.h"
#include "Std_Types.h"

/* ============================ [ 单池 ] ============================ */

void mp_init(mempool_t *mp, uint8_t *buffer, uint32_t size, uint16_t number)
{
	mp_entry_t *entry;
	uint16_t index;

	SLIST_INIT(&mp->head);
	for (index = 0u; index < number; index++)
	{
		entry = (mp_entry_t *)&buffer[size * index];
		SLIST_INSERT_HEAD(&mp->head, entry, entry);
	}
}

uint8_t *mp_alloc(mempool_t *mp)
{
	uint8_t *buffer = NULL;
	mp_entry_t *entry;

	EnterCritical();
	entry = SLIST_FIRST(&mp->head);
	if (NULL != entry)
	{
		SLIST_REMOVE_HEAD(&mp->head, entry);
		buffer = (uint8_t *)entry;
	}
	ExitCritical();

	return buffer;
}

void mp_free(mempool_t *mp, uint8_t *buffer)
{
	mp_entry_t *entry = (mp_entry_t *)buffer;

	EnterCritical();
	SLIST_INSERT_HEAD(&mp->head, entry, entry);
	ExitCritical();
}

/* ============================ [ 池簇 ] ============================ */

void mc_init(const mem_cluster_t *mc)
{
	uint16_t index;

	for (index = 0u; index < mc->numOfPools; index++)
	{
		mp_init(&mc->pools[index], mc->configs[index].buffer, mc->configs[index].size,
		        mc->configs[index].number);
	}
}

uint8_t *mc_alloc(const mem_cluster_t *mc, uint32_t size)
{
	uint8_t *buffer = NULL;
	uint16_t index;

	/* 从能装下的最小池开始尝试，失败继续更大池 */
	for (index = 0u; index < mc->numOfPools; index++)
	{
		if (mc->configs[index].size >= size)
		{
			buffer = mp_alloc(&mc->pools[index]);
			if (NULL != buffer)
			{
				break;
			}
		}
	}

	return buffer;
}

uint8_t *mc_get(const mem_cluster_t *mc, uint32_t *size)
{
	uint8_t *buffer = NULL;
	uint16_t index;

	/* 先按请求大小找；失败再从最大池倒着试，并把实际尺寸回写给调用方 */
	for (index = 0u; index < mc->numOfPools; index++)
	{
		if (mc->configs[index].size >= *size)
		{
			buffer = mp_alloc(&mc->pools[index]);
			if (NULL != buffer)
			{
				return buffer;
			}
		}
	}

	for (index = mc->numOfPools; index > 0u; index--)
	{
		buffer = mp_alloc(&mc->pools[index - 1u]);
		if (NULL != buffer)
		{
			*size = mc->configs[index - 1u].size;
			return buffer;
		}
	}

	return NULL;
}

void mc_free(const mem_cluster_t *mc, uint8_t *buffer)
{
	uint16_t index;

	/* 按地址反查所属池：必须落在池内且是块对齐位置 */
	for (index = 0u; index < mc->numOfPools; index++)
	{
		const mem_cluster_cfg_t *config = &mc->configs[index];
		if ((buffer >= config->buffer) &&
		    (buffer < (config->buffer + (config->size * config->number))))
		{
			if (0u == (((uint32_t)(buffer - config->buffer)) % config->size))
			{
				mp_free((mempool_t *)&mc->pools[index], buffer);
			}
			break;
		}
	}
}
