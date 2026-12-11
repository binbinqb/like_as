/**
 * @file    test_nvm.c
 * @brief   Host 用例：真编译 NvM.c 包装层，用 fake `NvM_Port*` 模拟后端存储
 *
 * @details @section NVMTEST_WHY 为什么假后端就够
 *          `NvM.c` 是"自研 AUTOSAR 外观 + 厂商引擎"之间的包装层：块状态映射、
 *          脏块掩码、WriteAll 游标、DET 参数检查都在这里，厂商引擎只在
 *          `NvM_Port*` 后面。本用例**不编** `config/NvM_Cfg.c`（它拖 FEE/Flash
 *          厂商代码），而是在测试里实现 `NvM_Port.h` 的一张 4 块假存储表：
 *          块数/长度用真实 `NvM_Cfg.h` 宏，读写把内容落到测试自己的 NV 镜像，
 *          用 busy/拒写开关模拟引擎异步与失败。
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | 未初始化：全部 API 返回 E_NOT_OK 且上报 DET（NVM_E_UNINIT） |
 *          | B | Init 后 UNINIT→NVM_REQ_NOT_OK 映射、busy→idle、块指针/长度 |
 *          | C | ReadBlock/WriteBlock 受理语义、`WriteBlock(id,NULL)` 写 RAM 映像、非法 id/空指针 DET |
 *          | D | 块状态 6 种映射（OK/PENDING/ERASE/INTEGRITY_FAILED/NOT_OK/ERROR） |
 *          | E | 脏块掩码 + WriteAll 每拍一个块、跳过不脏块 |
 *          | F | WriteAll 受理失败时游标不前进（下一拍重试同一块） |
 *          | G | CancelWriteAll 后不再投递，再次 WriteAll 从游标 0 继续 |
 *          | H | ReadAll / JobEnd/ErrorNotification / 版本信息 |
 *          | I | 受理成功、最终失败：脏保留，下一次 WriteAll 重新投递 |
 *          | J | 在途期间同块再修改：旧写成功后不清新修改，下一次 WriteAll 重投 |
 *
 *          @note fake 后端只模拟"受理/拒绝/状态"，不模拟真实 FEE 扇区扫描与
 *          CRC；真实掉电/FEE 行为仍以台架为准。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-10 | binbina | 首版：P6c NvM 包装层 Host 用例（fake 后端） |
 * | V1.1.0 | 2026-12-11 | binbina | P7-H3：新增异步失败/在途再改两种后端模式与用例 I/J |
 */

#include <stdio.h>
#include <string.h>

#include "NvM.h"
#include "NvM_Port.h"
#include "NvM_Cfg.h"
#include "Det.h"

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

static void Check(const char *name, int cond)
{
	if (0 != cond)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s\n", name);
	}
}

static void CheckEq(const char *name, uint32_t expect, uint32_t actual)
{
	if (expect == actual)
	{
		s_pass++;
		(void)printf("  PASS  %s\n", name);
	}
	else
	{
		s_fail++;
		(void)printf("  FAIL  %s（expect=0x%08X actual=0x%08X）\n",
		             name, (unsigned)expect, (unsigned)actual);
	}
}

/* ============================ [ Det stub ] ============================ */

static int      s_detCount;
static uint16_t s_detModule;
static uint8_t  s_detApi;
static uint8_t  s_detError;

Std_ReturnType Det_ReportError(uint16_t ModuleId, uint8_t InstanceId, uint8_t ApiId,
                               uint8_t ErrorId)
{
	(void)InstanceId;
	s_detCount++;
	s_detModule = ModuleId;
	s_detApi = ApiId;
	s_detError = ErrorId;
	return E_OK;
}

/* ============================ [ fake 后端：NvM_Port* ] ============================ */

#define TST_BLK_NUM   (4)
#define TST_BLK_MAX   (64)

/** @brief fake 后端的写完成模式 */
typedef enum
{
	TST_WRITE_SYNC_OK = 0,  /**< 受理即完成成功（既有用例依赖这个同步语义） */
	TST_WRITE_ASYNC_OK,     /**< 受理后 PENDING，下一拍完成成功 */
	TST_WRITE_ASYNC_FAIL    /**< 受理后 PENDING，下一拍完成失败 */
} TstWriteModeType;

static uint8_t s_nv[TST_BLK_NUM][TST_BLK_MAX];    /**< 非易失镜像（假 Flash） */
static uint8_t s_ram[TST_BLK_NUM][TST_BLK_MAX];   /**< 块 RAM 映像 */
static uint16_t s_blkSize[TST_BLK_NUM];
static NvM_PortBlockStateType s_blkState[TST_BLK_NUM];

static bool     s_portBusy;       /**< 引擎忙（含初始化扫描/异步写） */
static uint16_t s_busyTicks;      /**< 还剩几拍忙 */
static bool     s_writeReject;    /**< 下一次 NvM_PortWrite 拒绝 */
static bool     s_readReject;     /**< 下一次 NvM_PortRead 拒绝 */
static bool     s_ramNull;        /**< BlockRam 返回 NULL（模拟块无 RAM 映像） */

static TstWriteModeType s_writeMode;      /**< 写完成模式 */
static bool     s_asyncActive;    /**< 有一笔异步写挂着 */
static uint16_t s_asyncId;        /**< 挂起写的块 id */
static uint16_t s_asyncTicks;     /**< 再几拍完成 */
static uint8_t  s_asyncData[TST_BLK_MAX]; /**< 受理时抓取的数据快照 */

static int      s_initCalls;
static int      s_mainCalls;
static int      s_readCalls;
static int      s_writeCalls;
static int      s_readAllCalls;
static uint16_t s_lastWriteId;
static uint16_t s_lastReadId;
static uint16_t s_writtenIds[32];

/** @brief 重置 fake 后端到干净状态（不碰 NvM.c 的静态量） */
static void PortFake_Reset(void)
{
	(void)memset(s_nv, 0, sizeof(s_nv));
	(void)memset(s_ram, 0, sizeof(s_ram));
	(void)memset(s_blkState, 0, sizeof(s_blkState));
	(void)memset(s_writtenIds, 0, sizeof(s_writtenIds));

	s_blkSize[0] = (uint16_t)NVM_CFG_BLK_BOOTCNT_SIZE;
	s_blkSize[1] = (uint16_t)NVM_CFG_BLK_CONFIG_SIZE;
	s_blkSize[2] = (uint16_t)NVM_CFG_BLK_VIN_SIZE;
	s_blkSize[3] = (uint16_t)NVM_CFG_BLK_DTC_SIZE;

	s_portBusy = false;
	s_busyTicks = 0u;
	s_writeReject = false;
	s_readReject = false;
	s_ramNull = false;
	s_writeMode = TST_WRITE_SYNC_OK;
	s_asyncActive = false;
	s_asyncId = 0u;
	s_asyncTicks = 0u;
	(void)memset(s_asyncData, 0, sizeof(s_asyncData));

	s_initCalls = 0;
	s_mainCalls = 0;
	s_readCalls = 0;
	s_writeCalls = 0;
	s_readAllCalls = 0;
	s_lastWriteId = 0u;
	s_lastReadId = 0u;
	s_detCount = 0;
	s_detModule = 0u;
	s_detApi = 0u;
	s_detError = 0u;
}

/** @brief fake 引擎初始化：模拟"扫描扇区"异步忙 2 拍 */
void NvM_PortInit(void)
{
	s_initCalls++;
	s_portBusy = true;
	s_busyTicks = 2u;
}

/**
 * @brief fake 引擎主函数：推进初始化忙计数与异步写
 * @note  异步模式模拟厂商引擎：受理时只置 PENDING，之后若干拍才完成，
 *        完成时把状态改成 OK/NOT_OK 并释放忙标志 —— NvM.c 的完成轮询
 *        只有在"引擎空闲 + 最终状态"同时成立时才清脏。
 */
void NvM_PortMainFunction(void)
{
	s_mainCalls++;
	if (s_busyTicks > 0u)
	{
		s_busyTicks--;
		if (0u == s_busyTicks)
		{
			s_portBusy = false;
		}
	}

	if (s_asyncActive)
	{
		if (s_asyncTicks > 0u)
		{
			s_asyncTicks--;
		}
		if (0u == s_asyncTicks)
		{
			s_asyncActive = false;
			s_portBusy = false;
			if (TST_WRITE_ASYNC_FAIL == s_writeMode)
			{
				s_blkState[s_asyncId] = NVM_PORT_BLK_NOT_OK;
			}
			else
			{
				(void)memcpy(s_nv[s_asyncId], s_asyncData,
				             (size_t)s_blkSize[s_asyncId]);
				s_blkState[s_asyncId] = NVM_PORT_BLK_OK;
			}
		}
	}
}

bool NvM_PortIsBusy(void)
{
	return s_portBusy;
}

uint16_t NvM_PortBlockCount(void)
{
	return (uint16_t)TST_BLK_NUM;
}

uint16_t NvM_PortBlockSize(uint16_t id)
{
	return (id < (uint16_t)TST_BLK_NUM) ? s_blkSize[id] : 0u;
}

uint8_t *NvM_PortBlockRam(uint16_t id)
{
	if (id >= (uint16_t)TST_BLK_NUM)
	{
		return NULL;
	}
	return s_ramNull ? NULL : s_ram[id];
}

NvM_PortRetType NvM_PortRead(uint16_t id, uint8_t *dst)
{
	if ((id >= (uint16_t)TST_BLK_NUM) || (NULL == dst))
	{
		return NVM_PORT_RET_NOT_OK;
	}
	s_readCalls++;
	s_lastReadId = id;
	if (s_readReject)
	{
		s_readReject = false;
		return NVM_PORT_RET_NOT_OK;
	}
	(void)memcpy(dst, s_nv[id], (size_t)s_blkSize[id]);
	s_blkState[id] = NVM_PORT_BLK_OK;
	return NVM_PORT_RET_OK;
}

NvM_PortRetType NvM_PortWrite(uint16_t id, const uint8_t *src)
{
	if ((id >= (uint16_t)TST_BLK_NUM) || (NULL == src))
	{
		return NVM_PORT_RET_NOT_OK;
	}
	s_writeCalls++;
	s_lastWriteId = id;
	if (id < (uint16_t)(sizeof(s_writtenIds) / sizeof(s_writtenIds[0])))
	{
		s_writtenIds[id] = (uint16_t)(s_writtenIds[id] + 1u);
	}
	if (s_writeReject)
	{
		return NVM_PORT_RET_NOT_OK;
	}

	if (TST_WRITE_SYNC_OK == s_writeMode)
	{
		/* 既有用例依赖的同步语义：受理即完成 */
		(void)memcpy(s_nv[id], src, (size_t)s_blkSize[id]);
		(void)memcpy(s_ram[id], src, (size_t)s_blkSize[id]);
		s_blkState[id] = NVM_PORT_BLK_OK;
		return NVM_PORT_RET_OK;
	}

	/* 异步模式：只受理。数据先抓快照（引擎真正写的是受理瞬间的内容），
	 * 状态置 PENDING、引擎忙，由 NvM_PortMainFunction() 完成。 */
	(void)memcpy(s_asyncData, src, (size_t)s_blkSize[id]);
	s_asyncActive = true;
	s_asyncId = id;
	s_asyncTicks = 1u;
	s_blkState[id] = NVM_PORT_BLK_PENDING;
	s_portBusy = true;
	return NVM_PORT_RET_OK;
}

NvM_PortRetType NvM_PortReadAll(void)
{
	uint16_t id;

	s_readAllCalls++;
	for (id = 0u; id < (uint16_t)TST_BLK_NUM; id++)
	{
		(void)memcpy(s_ram[id], s_nv[id], (size_t)s_blkSize[id]);
		s_blkState[id] = NVM_PORT_BLK_OK;
	}
	return NVM_PORT_RET_OK;
}

NvM_PortBlockStateType NvM_PortBlockState(uint16_t id)
{
	return (id < (uint16_t)TST_BLK_NUM) ? s_blkState[id] : NVM_PORT_BLK_ERROR;
}

/* ============================ [ 用例辅助 ] ============================ */

/** @brief 重置 fake 后 Init，并推进到引擎空闲（blocked 状态由 NvM_MainFunction 推） */
static void Test_InitNvM(void)
{
	PortFake_Reset();
	NvM_Init(NULL);
	while (NvM_PortIsBusy())
	{
		NvM_MainFunction();
	}
}

/**
 * @brief 用同步成功模式把 Init 标脏的 4 个块全部落盘，得到"全干净"起点
 * @note  H3 用例需要只缺一个块来验证重投；Init 会把所有块标脏，
 *        所以先跑一遍完整 WriteAll。
 */
static void Test_FlushAll(void)
{
	int i;

	NvM_WriteAll();
	for (i = 0; i < 6; i++)
	{
		NvM_MainFunction();
	}
}

/** @brief 断言一次 DET 上报的模块/API/错误码 */
static void CheckDet(const char *name, uint8_t api, uint8_t error)
{
	int ok = (1 == s_detCount) && ((uint16_t)20u == s_detModule) &&
	         (api == s_detApi) && (error == s_detError);

	if (!ok)
	{
		(void)printf("  (det 实际: count=%d module=%u api=0x%02X err=0x%02X)\n",
		             s_detCount, (unsigned)s_detModule, (unsigned)s_detApi,
		             (unsigned)s_detError);
	}
	Check(name, ok);
}

/** @brief 查询块状态并返回请求结果 */
static uint8_t GetBlockResult(uint16_t id)
{
	NvM_RequestResultType result = 0xFFu;

	if (E_OK != NvM_GetErrorStatus((NvM_BlockIdType)id, &result))
	{
		return 0xFEu;
	}
	return (uint8_t)result;
}

/* ============================ [ 用例 ] ============================ */

/** @brief A. 未初始化：所有 API 返回失败并上报 NVM_E_UNINIT */
static void Phase_Uninit(void)
{
	uint8_t buf[8];
	void *p = NULL;
	uint16_t len = 0u;
	NvM_RequestResultType result = NVM_REQ_OK;

	(void)printf("-- A. 未初始化行为 --\n");

	PortFake_Reset();   /* 不调用 NvM_Init */

	CheckEq("未初始化 GetStatus = MEMIF_UNINIT", (uint32_t)MEMIF_UNINIT,
	        (uint32_t)NvM_GetStatus());

	s_detCount = 0;
	CheckEq("未初始化 ReadBlock → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_ReadBlock((NvM_BlockIdType)0u, buf));
	CheckDet("未初始化 ReadBlock 上报 NVM_E_UNINIT（api=0x0B）", 0x0Bu, NVM_E_UNINIT);

	s_detCount = 0;
	CheckEq("未初始化 WriteBlock → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)0u, buf));
	CheckDet("未初始化 WriteBlock 上报 NVM_E_UNINIT（api=0x0C）", 0x0Cu, NVM_E_UNINIT);

	s_detCount = 0;
	CheckEq("未初始化 GetErrorStatus → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_GetErrorStatus((NvM_BlockIdType)0u, &result));
	CheckDet("未初始化 GetErrorStatus 上报 NVM_E_UNINIT（api=0x13）", 0x13u, NVM_E_UNINIT);

	s_detCount = 0;
	CheckEq("未初始化 SetRamBlockStatus → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_SetRamBlockStatus((NvM_BlockIdType)0u, TRUE));
	CheckDet("未初始化 SetRamBlockStatus 上报 NVM_E_UNINIT（api=0x14）", 0x14u,
	         NVM_E_UNINIT);

	s_detCount = 0;
	CheckEq("未初始化 GetBlockDataPtrAndLength → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)0u, &p, &len));
	CheckDet("未初始化 GetBlockDataPtrAndLength 上报 NVM_E_UNINIT（api=0x15）", 0x15u,
	         NVM_E_UNINIT);

	s_detCount = 0;
	NvM_ReadAll();
	CheckDet("未初始化 ReadAll 上报 NVM_E_UNINIT（api=0x0D）", 0x0Du, NVM_E_UNINIT);

	s_detCount = 0;
	NvM_WriteAll();
	CheckDet("未初始化 WriteAll 上报 NVM_E_UNINIT（api=0x0E）", 0x0Eu, NVM_E_UNINIT);
}

/** @brief B. Init/状态/Busy→Idle/块指针 */
static void Phase_InitAndStatus(void)
{
	void *p = NULL;
	uint16_t len = 0u;
	uint16_t id;
	(void)printf("-- B. Init / 状态映射 / 块指针 --\n");

	PortFake_Reset();
	NvM_Init(NULL);
	CheckEq("NvM_Init 调用 NvM_PortInit", 1, s_initCalls);
	CheckEq("引擎扫描未完成时 GetStatus = MEMIF_BUSY", (uint32_t)MEMIF_BUSY,
	        (uint32_t)NvM_GetStatus());

	NvM_MainFunction();
	CheckEq("忙 2 拍：第 1 拍后仍 BUSY", (uint32_t)MEMIF_BUSY,
	        (uint32_t)NvM_GetStatus());
	NvM_MainFunction();
	CheckEq("忙 2 拍后 GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());
	CheckEq("NvM_MainFunction 转发到 NvM_PortMainFunction 2 次", 2, s_mainCalls);

	CheckEq("块表数量 = NVM_CFG_BLOCK_NUM", (uint32_t)NVM_CFG_BLOCK_NUM,
	        (uint32_t)NvM_PortBlockCount());

	for (id = 0u; id < (uint16_t)TST_BLK_NUM; id++)
	{
		CheckEq("未请求过的块 GetErrorStatus = NVM_REQ_NOT_OK", (uint32_t)NVM_REQ_NOT_OK,
		        (uint32_t)GetBlockResult(id));
	}

	CheckEq("GetBlockDataPtrAndLength → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)0u, &p, &len));
	Check("块 0 RAM 指针 = fake 后端 RAM 映像", p == (void *)s_ram[0]);
	CheckEq("块 0 长度 = BOOTCNT 载荷长度", (uint32_t)NVM_CFG_BLK_BOOTCNT_SIZE,
	        (uint32_t)len);

	s_detCount = 0;
	CheckEq("GetBlockDataPtrAndLength 非法 id → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)TST_BLK_NUM, &p, &len));
	CheckDet("GetBlockDataPtrAndLength 非法 id 上报 NVM_E_PARAM_BLOCK_ID",
	         0x15u, NVM_E_PARAM_BLOCK_ID);

	s_detCount = 0;
	CheckEq("GetBlockDataPtrAndLength 空指针 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)0u, NULL, &len));
	CheckDet("GetBlockDataPtrAndLength 空指针上报 NVM_E_PARAM_POINTER",
	         0x15u, NVM_E_PARAM_POINTER);
}

/** @brief C. ReadBlock / WriteBlock 受理语义 */
static void Phase_ReadWrite(void)
{
	uint8_t src[NVM_CFG_BLK_CONFIG_SIZE];
	uint8_t dst[NVM_CFG_BLK_CONFIG_SIZE];
	uint8_t *ram = NULL;
	uint16_t len = 0u;
	uint16_t i;

	(void)printf("-- C. ReadBlock / WriteBlock 受理语义 --\n");

	Test_InitNvM();

	/* 预置一块"Flash 里已有数据" */
	for (i = 0u; i < (uint16_t)NVM_CFG_BLK_BOOTCNT_SIZE; i++)
	{
		s_nv[NVM_CFG_ID_BOOTCNT][i] = (uint8_t)(0x40u + i);
	}
	s_blkState[NVM_CFG_ID_BOOTCNT] = NVM_PORT_BLK_OK;
	(void)memset(dst, 0, sizeof(dst));
	CheckEq("ReadBlock → E_OK（受理）", (uint32_t)E_OK,
	        (uint32_t)NvM_ReadBlock((NvM_BlockIdType)NVM_CFG_ID_BOOTCNT, dst));
	CheckEq("ReadBlock 调用 NvM_PortRead 一次", 1, s_readCalls);
	CheckEq("ReadBlock 读到的首字节 = 假 Flash 内容", 0x40u, dst[0]);
	CheckEq("ReadBlock 读到末字节 = 假 Flash 内容",
	        (uint32_t)(0x40u + NVM_CFG_BLK_BOOTCNT_SIZE - 1u),
	        (uint32_t)dst[NVM_CFG_BLK_BOOTCNT_SIZE - 1u]);

	s_detCount = 0;
	CheckEq("ReadBlock 非法 id → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_ReadBlock((NvM_BlockIdType)TST_BLK_NUM, dst));
	CheckDet("ReadBlock 非法 id 上报 NVM_E_PARAM_BLOCK_ID", 0x0Bu, NVM_E_PARAM_BLOCK_ID);

	s_detCount = 0;
	CheckEq("ReadBlock 空指针 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_ReadBlock((NvM_BlockIdType)0u, NULL));
	CheckDet("ReadBlock 空指针上报 NVM_E_PARAM_POINTER", 0x0Bu, NVM_E_PARAM_POINTER);

	s_readReject = true;
	s_detCount = 0;
	CheckEq("后端拒读 → ReadBlock E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_ReadBlock((NvM_BlockIdType)NVM_CFG_ID_BOOTCNT, dst));
	CheckEq("后端拒读不产生 DET（非参数错误）", 0, s_detCount);

	/* WriteBlock：显式源 */
	for (i = 0u; i < (uint16_t)NVM_CFG_BLK_CONFIG_SIZE; i++)
	{
		src[i] = (uint8_t)(0xA0u + i);
	}
	CheckEq("WriteBlock(显式源) → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)NVM_CFG_ID_CONFIG, src));
	CheckEq("WriteBlock 调用 NvM_PortWrite 一次", 1, s_writeCalls);
	CheckEq("WriteBlock 落到假 Flash 首字节", 0xA0u, s_nv[NVM_CFG_ID_CONFIG][0]);
	CheckEq("WriteBlock 后块状态 = OK",
	        (uint32_t)NVM_PORT_BLK_OK, (uint32_t)s_blkState[NVM_CFG_ID_CONFIG]);

	/* WriteBlock(id, NULL)：写该块自己的 RAM 映像 */
	CheckEq("取块 2 RAM 映像 → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)NVM_CFG_ID_VIN,
	                                               (void **)&ram, &len));
	CheckEq("VIN 块长度 = 17", (uint32_t)NVM_CFG_BLK_VIN_SIZE, (uint32_t)len);
	for (i = 0u; i < (uint16_t)NVM_CFG_BLK_VIN_SIZE; i++)
	{
		ram[i] = (uint8_t)('A' + (i % 26u));
	}
	CheckEq("WriteBlock(id, NULL) → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)NVM_CFG_ID_VIN, NULL));
	Check("WriteBlock(id, NULL) 把 RAM 映像刷进假 Flash",
	      0 == memcmp(s_nv[NVM_CFG_ID_VIN], s_ram[NVM_CFG_ID_VIN],
	                  (size_t)NVM_CFG_BLK_VIN_SIZE));

	/* 后端拒绝写：返回 E_NOT_OK，且不产生 DET */
	s_writeReject = true;
	s_detCount = 0;
	CheckEq("后端拒写 → WriteBlock E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)NVM_CFG_ID_CONFIG, src));
	CheckEq("后端拒写不产生 DET（非参数错误）", 0, s_detCount);
	s_writeReject = false;

	s_detCount = 0;
	CheckEq("WriteBlock 非法 id → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)TST_BLK_NUM, src));
	CheckDet("WriteBlock 非法 id 上报 NVM_E_PARAM_BLOCK_ID", 0x0Cu, NVM_E_PARAM_BLOCK_ID);

	/* 有效 id 但块没有 RAM 映像 */
	s_ramNull = true;
	s_detCount = 0;
	CheckEq("WriteBlock(id,NULL) 且块无 RAM 映像 → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)NVM_CFG_ID_DTC, NULL));
	CheckDet("块无 RAM 映像上报 NVM_E_PARAM_POINTER", 0x0Cu, NVM_E_PARAM_POINTER);
	s_ramNull = false;

	/* SetRamBlockStatus：TRUE 有效，FALSE 忽略 */
	s_detCount = 0;
	CheckEq("SetRamBlockStatus(TRUE) → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_BOOTCNT, TRUE));
	CheckEq("SetRamBlockStatus(FALSE) → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_BOOTCNT, FALSE));
	s_detCount = 0;
	CheckEq("SetRamBlockStatus 非法 id → E_NOT_OK", (uint32_t)E_NOT_OK,
	        (uint32_t)NvM_SetRamBlockStatus((NvM_BlockIdType)TST_BLK_NUM, TRUE));
	CheckDet("SetRamBlockStatus 非法 id 上报 NVM_E_PARAM_BLOCK_ID",
	         0x14u, NVM_E_PARAM_BLOCK_ID);
}

/** @brief D. 块状态映射 */
static void Phase_StateMapping(void)
{
	(void)printf("-- D. 块状态映射 --\n");

	Test_InitNvM();

	s_blkState[0] = NVM_PORT_BLK_OK;
	CheckEq("NVM_PORT_BLK_OK → NVM_REQ_OK", (uint32_t)NVM_REQ_OK,
	        (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_PENDING;
	CheckEq("PENDING → NVM_REQ_PENDING", (uint32_t)NVM_REQ_PENDING,
	        (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_ERASE;
	CheckEq("ERASE → NVM_REQ_PENDING", (uint32_t)NVM_REQ_PENDING,
	        (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_INTEGRITY_FAILED;
	CheckEq("INTEGRITY_FAILED → NVM_REQ_INTEGRITY_FAILED",
	        (uint32_t)NVM_REQ_INTEGRITY_FAILED, (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_NOT_OK;
	CheckEq("NOT_OK → NVM_REQ_NOT_OK", (uint32_t)NVM_REQ_NOT_OK,
	        (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_ERROR;
	CheckEq("ERROR → NVM_REQ_NOT_OK", (uint32_t)NVM_REQ_NOT_OK,
	        (uint32_t)GetBlockResult(0u));

	s_blkState[0] = NVM_PORT_BLK_UNINIT;
	CheckEq("UNINIT → NVM_REQ_NOT_OK", (uint32_t)NVM_REQ_NOT_OK,
	        (uint32_t)GetBlockResult(0u));
}

/** @brief E. 脏块掩码 + WriteAll 每拍一个块 */
static void Phase_WriteAll(void)
{
	int i;

	(void)printf("-- E. 脏块掩码 / WriteAll 每拍一个块 --\n");

	Test_InitNvM();
	CheckEq("Init 并推进后 GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());
	/* Init 把 4 块全标脏：WriteAll 应该 4 块都写一次 */
	s_writeCalls = 0;
	NvM_WriteAll();
	CheckEq("WriteAll 启动后 GetStatus = MEMIF_BUSY", (uint32_t)MEMIF_BUSY,
	        (uint32_t)NvM_GetStatus());

	for (i = 0; i < 4; i++)
	{
		NvM_MainFunction();
		CheckEq("WriteAll 每拍只投一个块", (uint32_t)(i + 1), (uint32_t)s_writeCalls);
		CheckEq("WriteAll 按块号顺序推进", (uint32_t)i, (uint32_t)s_lastWriteId);
	}
	NvM_MainFunction();   /* 游标到末尾后收尾 */
	CheckEq("WriteAll 收尾后不再多写", 4, s_writeCalls);
	CheckEq("WriteAll 完成后 GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 全部块已落盘：再次 WriteAll 一个都不写 */
	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("无脏块时 WriteAll 不写任何块", 0, s_writeCalls);
	CheckEq("无脏块 WriteAll 一拍收尾 → IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 只标脏一块：WriteAll 只写它 */
	NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_VIN, TRUE);
	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	NvM_MainFunction();
	CheckEq("只标脏 VIN 时只写 1 块", 1, s_writeCalls);
	CheckEq("写入的正是 VIN 块", (uint32_t)NVM_CFG_ID_VIN, (uint32_t)s_lastWriteId);
	CheckEq("只写脏块后 IDLE", (uint32_t)MEMIF_IDLE, (uint32_t)NvM_GetStatus());
}

/** @brief F. WriteAll 受理失败：游标不前进，下一拍重试同一块 */
static void Phase_WriteAllRetry(void)
{
	(void)printf("-- F. WriteAll 受理失败重试游标 --\n");

	Test_InitNvM();

	s_writeCalls = 0;
	NvM_WriteAll();

	/* 连续两拍都拒写：每拍都重试块 0，游标不前进 */
	s_writeReject = true;
	NvM_MainFunction();
	CheckEq("拒写第 1 拍：尝试写块 0", 0u, (uint32_t)s_lastWriteId);
	CheckEq("拒写第 1 拍：投递次数 +1", 1, s_writeCalls);
	NvM_MainFunction();
	CheckEq("拒写第 2 拍：仍重试块 0", 0u, (uint32_t)s_lastWriteId);
	CheckEq("拒写第 2 拍：投递次数 +1", 2, s_writeCalls);
	CheckEq("WriteAll 未完成 → 仍 BUSY", (uint32_t)MEMIF_BUSY,
	        (uint32_t)NvM_GetStatus());

	/* 放开拒写：游标从块 0 继续，成功后前进 */
	s_writeReject = false;
	NvM_MainFunction();
	CheckEq("恢复后先补写块 0", 0u, (uint32_t)s_lastWriteId);
	NvM_MainFunction();
	CheckEq("块 0 成功后前进到块 1", 1u, (uint32_t)s_lastWriteId);
	NvM_MainFunction();
	CheckEq("继续块 2", 2u, (uint32_t)s_lastWriteId);
	NvM_MainFunction();
	CheckEq("继续块 3", 3u, (uint32_t)s_lastWriteId);
	CheckEq("重试 + 成功合计投递 6 次", 6, s_writeCalls);
	NvM_MainFunction();
	CheckEq("全部落盘后 IDLE", (uint32_t)MEMIF_IDLE, (uint32_t)NvM_GetStatus());
}

/** @brief G. CancelWriteAll：停止投递，再 WriteAll 从游标 0 继续 */
static void Phase_CancelWriteAll(void)
{
	(void)printf("-- G. CancelWriteAll --\n");

	Test_InitNvM();

	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();   /* 写块 0 */
	CheckEq("WriteAll 第一拍写块 0", 1, s_writeCalls);

	NvM_CancelWriteAll();
	CheckEq("CancelWriteAll 后 GetStatus = IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());
	NvM_MainFunction();
	NvM_MainFunction();
	NvM_MainFunction();
	CheckEq("Cancel 后不再投递新块", 1, s_writeCalls);

	/* 再次 WriteAll：块 0 已落盘（不脏），从块 1 继续 */
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("重新 WriteAll：跳过已落盘的块 0，写块 1", 1u, (uint32_t)s_lastWriteId);
	NvM_MainFunction();
	CheckEq("继续写块 2", 2u, (uint32_t)s_lastWriteId);
	NvM_MainFunction();
	CheckEq("继续写块 3", 3u, (uint32_t)s_lastWriteId);
	CheckEq("Cancel 后重启合计投递 4 次", 4, s_writeCalls);
	NvM_MainFunction();
	CheckEq("重启的 WriteAll 收尾 → IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());
}

/** @brief H. ReadAll / 通知 / 版本 */
static void Phase_Misc(void)
{
	Std_VersionInfoType ver;

	(void)printf("-- H. ReadAll / 通知回调 / 版本 --\n");

	Test_InitNvM();

	(void)memset(s_nv[NVM_CFG_ID_BOOTCNT], 0x5A, (size_t)NVM_CFG_BLK_BOOTCNT_SIZE);
	NvM_ReadAll();
	CheckEq("ReadAll 调用 NvM_PortReadAll 一次", 1, s_readAllCalls);
	CheckEq("ReadAll 把假 Flash 读进 RAM 映像", 0x5Au,
	        s_ram[NVM_CFG_ID_BOOTCNT][0]);
	CheckEq("ReadAll 后块状态 = OK", (uint32_t)NVM_REQ_OK, (uint32_t)GetBlockResult(0u));

	NvM_JobEndNotification();
	NvM_JobErrorNotification();
	CheckEq("JobEnd/JobErrorNotification 不改变状态", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	(void)memset(&ver, 0, sizeof(ver));
	NvM_GetVersionInfo(&ver);
	CheckEq("版本 moduleID = 20（AUTOSAR NvM）", 20u, (uint32_t)ver.moduleID);
	CheckEq("版本 1.0.0", 1u, (uint32_t)ver.sw_major_version);
	NvM_GetVersionInfo(NULL);   /* 不崩 */
	Check("GetVersionInfo(NULL) 可安全调用", 1);
}

/** @brief I. 受理成功、最终失败：脏保留，下一次 WriteAll 重新投递 */
static void Phase_AsyncWriteFail(void)
{
	(void)printf("-- I. 受理成功 / 最终失败：脏保留并重试 --\n");

	Test_InitNvM();
	Test_FlushAll();
	CheckEq("干净起点：GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 只弄脏块 0，用"受理成功、最终失败"的异步模式写 */
	NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_BOOTCNT, TRUE);
	s_writeCalls = 0;
	s_writeMode = TST_WRITE_ASYNC_FAIL;
	NvM_WriteAll();
	NvM_MainFunction();   /* 受理块 0：fake 置 PENDING，引擎忙 */
	CheckEq("异步失败模式：受理 1 次写请求", 1, s_writeCalls);
	CheckEq("受理的是块 0", (uint32_t)NVM_CFG_ID_BOOTCNT, (uint32_t)s_lastWriteId);
	CheckEq("受理后块状态 = PENDING（写还没完成）",
	        (uint32_t)NVM_PORT_BLK_PENDING,
	        (uint32_t)s_blkState[NVM_CFG_ID_BOOTCNT]);
	CheckEq("等待期间 GetStatus = MEMIF_BUSY", (uint32_t)MEMIF_BUSY,
	        (uint32_t)NvM_GetStatus());

	NvM_CancelWriteAll();   /* 只验证块 0 的结果，不让 WriteAll 继续推别的块 */
	NvM_MainFunction();     /* 完成失败：NvM 必须保留脏 */
	CheckEq("最终失败后块状态 = NOT_OK", (uint32_t)NVM_PORT_BLK_NOT_OK,
	        (uint32_t)s_blkState[NVM_CFG_ID_BOOTCNT]);
	CheckEq("失败不阻塞状态机：GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 关键断言：失败后脏必须保留 —— 下一次 WriteAll 会重新投递块 0 */
	s_writeMode = TST_WRITE_SYNC_OK;
	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("失败后再次 WriteAll 重新投递块 0", 1, s_writeCalls);
	CheckEq("重投的正是块 0", (uint32_t)NVM_CFG_ID_BOOTCNT, (uint32_t)s_lastWriteId);
	NvM_MainFunction();     /* 完成后清脏并收尾 */
	CheckEq("重投成功 → GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 成功清脏后，再 WriteAll 不应重复写 */
	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("成功清脏后不再重投块 0", 0, s_writeCalls);
}

/** @brief J. 在途期间同块再修改：旧写成功不清新修改 */
static void Phase_ModifyWhileInFlight(void)
{
	uint8_t *ram = NULL;
	uint16_t len = 0u;
	uint16_t i;

	(void)printf("-- J. 在途期间同块再修改：新修改不丢 --\n");

	Test_InitNvM();
	Test_FlushAll();

	/* 块 VIN 置脏并异步提交，得到"在途"窗口 */
	NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_VIN, TRUE);
	s_writeCalls = 0;
	s_writeMode = TST_WRITE_ASYNC_OK;
	CheckEq("异步写 VIN → E_OK（仅受理）", (uint32_t)E_OK,
	        (uint32_t)NvM_WriteBlock((NvM_BlockIdType)NVM_CFG_ID_VIN, NULL));
	CheckEq("异步写受理 1 次", 1, s_writeCalls);
	CheckEq("在途块状态 = PENDING", (uint32_t)NVM_PORT_BLK_PENDING,
	        (uint32_t)s_blkState[NVM_CFG_ID_VIN]);

	/* 等待期间同块再修改：改 RAM 内容 + 推进代次 */
	CheckEq("取 VIN 块 RAM 映像 → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_GetBlockDataPtrAndLength((NvM_BlockIdType)NVM_CFG_ID_VIN,
	                                               (void **)&ram, &len));
	CheckEq("VIN 块长度 = 17", (uint32_t)NVM_CFG_BLK_VIN_SIZE, (uint32_t)len);
	for (i = 0u; i < (uint16_t)NVM_CFG_BLK_VIN_SIZE; i++)
	{
		ram[i] = (uint8_t)('a' + (i % 26u));
	}
	CheckEq("在途期间再次标记修改 → E_OK", (uint32_t)E_OK,
	        (uint32_t)NvM_SetRamBlockStatus((NvM_BlockIdType)NVM_CFG_ID_VIN, TRUE));

	/* 旧写完成成功，但代次已经变了 → 不得清掉新修改 */
	NvM_MainFunction();
	CheckEq("旧写最终成功（fake 状态 OK）", (uint32_t)NVM_PORT_BLK_OK,
	        (uint32_t)s_blkState[NVM_CFG_ID_VIN]);
	CheckEq("旧写完成后 GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	/* 关键断言：新修改仍在脏集合里，下一次 WriteAll 重投并落盘新内容 */
	s_writeMode = TST_WRITE_SYNC_OK;
	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("在途期间的新修改触发重投", 1, s_writeCalls);
	CheckEq("重投的正是 VIN 块", (uint32_t)NVM_CFG_ID_VIN, (uint32_t)s_lastWriteId);
	Check("重投把新 RAM 内容刷进假 Flash",
	      0 == memcmp(s_nv[NVM_CFG_ID_VIN], ram, (size_t)NVM_CFG_BLK_VIN_SIZE));
	NvM_MainFunction();
	CheckEq("新修改落盘后 GetStatus = MEMIF_IDLE", (uint32_t)MEMIF_IDLE,
	        (uint32_t)NvM_GetStatus());

	s_writeCalls = 0;
	NvM_WriteAll();
	NvM_MainFunction();
	CheckEq("新修改落盘后不再重投", 0, s_writeCalls);
}

int main(void)
{
	(void)printf("== like_as host test: NvM wrapper (fake NvM_Port backend) ==\n");

	Phase_Uninit();
	Phase_InitAndStatus();
	Phase_ReadWrite();
	Phase_StateMapping();
	Phase_WriteAll();
	Phase_WriteAllRetry();
	Phase_CancelWriteAll();
	Phase_Misc();
	Phase_AsyncWriteFail();
	Phase_ModifyWhileInFlight();

	(void)printf("-- nvm: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
