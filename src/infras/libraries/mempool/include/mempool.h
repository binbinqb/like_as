/**
 * @file    mempool.h
 * @brief   固定尺寸内存块池（发送队列/N-PDU 缓冲用）
 *
 * @details 两种用法：
 *          1. `mempool_t`：单一尺寸块池，`mp_alloc/mp_free`；
 *          2. `mem_cluster_t`：多个尺寸池组成的簇，按大小向上匹配，
 *             `mc_alloc/mc_free` 自动选池。
 *
 *          块的链表节点复用块自身存储（零额外开销），所以块尺寸必须
 *          ≥ `sizeof(mp_entry_t)`。池操作在临界区内完成，可被中断调用。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef MEM_POOL_H
#define MEM_POOL_H

#include <stdint.h>
#include <sys/queue.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef USE_LTM
#define mp_init mempool_init
#endif

/* ============================ [ 类型 ] ============================ */

/** @brief 块首部的空闲链表节点（占块本身空间） */
typedef struct mp_entry_s
{
	SLIST_ENTRY(mp_entry_s) entry;
} mp_entry_t;

/** @brief 单尺寸块池 */
typedef struct
{
	SLIST_HEAD(mp_head, mp_entry_s) head;
} mempool_t;

/** @brief 簇内一个尺寸池的配置 */
typedef struct
{
	uint8_t *buffer;   /**< 池底地址 */
	uint32_t size;     /**< 单块字节数（含链表节点） */
	uint16_t number;   /**< 块个数 */
} mem_cluster_cfg_t;

/** @brief 多尺寸块池簇 */
typedef struct
{
	mempool_t                *pools;
	const mem_cluster_cfg_t  *configs;
	uint16_t                  numOfPools;
} mem_cluster_t;

/* ============================ [ 接口 ] ============================ */

void mp_init(mempool_t *mp, uint8_t *buffer, uint32_t size, uint16_t number);
uint8_t *mp_alloc(mempool_t *mp);
void mp_free(mempool_t *mp, uint8_t *buffer);

void mc_init(const mem_cluster_t *mc);
uint8_t *mc_alloc(const mem_cluster_t *mc, uint32_t size);
uint8_t *mc_get(const mem_cluster_t *mc, uint32_t *size);
void mc_free(const mem_cluster_t *mc, uint8_t *buffer);

#ifdef __cplusplus
}
#endif

#endif /* MEM_POOL_H */
