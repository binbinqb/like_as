/**
 * @file    test_det.c
 * @brief   Host 用例：真编译 Det.c，钉计数/最后三元组/弱符号日志钩子/版本
 *
 * @details @section DETTEST_WHY 为什么给 Det 单独一套
 *          Det 是"所有模块 DET_VALIDATE 的落点"：它写错不会让任何业务
 *          功能报错，只会让板上排障时**看不到错误**。业务 Host 用例一直
 *          用 `com_stub` 绕开它，所以这里单独真编 `Det.c`，用强符号
 *          `Det_Log()` 覆盖弱符号钩子，断言：
 *
 *          | 组 | 钉住什么 |
 *          |----|----------|
 *          | A | `Det_Init` 清零、`Det_ReportError` 计数与最后三元组、日志钩子收到同一组参数 |
 *          | B | `Det_Start` 无副作用；RuntimeError/TransientFault 都委托到同一记录点 |
 *          | C | 版本信息 15.0.0；空指针不崩、不计数 |
 *          | D | `DET_VALIDATE`：USE_DET 定义时报错+执行 ret；不定义时零开销（独立编译单元） |
 *
 *          @note `DET_VALIDATE` 只在 `USE_DET && DET_THIS_MODULE_ID` 时生效，
 *          本文件在 include Det.h 之前定义 `DET_THIS_MODULE_ID`，并用
 *          `-DUSE_DET` 编本套件；`det_validate_off.c` 在同一可执行文件内
 *          `#undef USE_DET`，提供"未定义"分支的对照。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-10 | binbina | 首版：P6c Det 边界 Host 用例 |
 */

#include <stdio.h>
#include <string.h>

#define DET_THIS_MODULE_ID  MODULE_ID_DET
#include "Det.h"

/* Det.c 的调试可见量（不 export 到头文件，板上调试用）；Host 侧 extern 引用 */
extern volatile uint32_t Det_ErrorCount;
extern volatile uint16_t Det_LastModuleId;
extern volatile uint8_t  Det_LastApiId;
extern volatile uint8_t  Det_LastErrorId;

/** @brief 对照探针（det_validate_off.c，USE_DET 未定义的编译单元） */
Std_ReturnType DetProbe_OffRun(void);

/* 调用方模块的真实错误码取值（Det 用例不 include 各模块头，避免把依赖拖进来） */
#define TST_ERR_NVM_BLOCK_ID   (0x0Au)   /**< NvM NVM_E_PARAM_BLOCK_ID */
#define TST_ERR_COM_PARAM_PTR  (0x03u)   /**< Com COM_E_PARAM_POINTER */
#define TST_ERR_CANTP_TX_ID    (0x30u)   /**< CanTp CANTP_E_INVALID_TX_ID */
#define TST_ERR_COM_PARAM      (0x01u)   /**< Com COM_E_PARAM */
#define TST_ERR_CANTP_UNINIT   (0x20u)   /**< CanTp CANTP_E_UNINIT */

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

/* ============================ [ 强符号 Det_Log：覆盖 Det.c 的弱符号 ] ============================ */

static int      s_logCalls;     /**< Det_Log 被调次数 */
static uint16_t s_logModule;    /**< 最近一次日志的模块 ID */
static uint8_t  s_logApi;       /**< 最近一次日志的 API ID */
static uint8_t  s_logError;     /**< 最近一次日志的错误码 */

/**
 * @brief 覆盖 Det.c 弱符号的日志钩子（应用层把错误打到串口就靠这个）
 * @note  强符号 + Det.c 的 `__attribute__((weak))`，链接器选本实现。
 */
void Det_Log(uint16_t ModuleId, uint8_t ApiId, uint8_t ErrorId)
{
	s_logCalls++;
	s_logModule = ModuleId;
	s_logApi = ApiId;
	s_logError = ErrorId;
}

/* ============================ [ DET_VALIDATE 探针：USE_DET 定义 ] ============================ */

/**
 * @brief 在 USE_DET 生效的编译单元里执行一次必失败的 DET_VALIDATE
 * @return E_NOT_OK（DET_VALIDATE 的 ret 参数被执行）
 */
static Std_ReturnType DetValidateActiveFail(void)
{
	DET_VALIDATE(FALSE, 0x11u, 0x22u, return E_NOT_OK);
	return E_OK;
}

/**
 * @brief 条件为真时 DET_VALIDATE 不报错、不返回
 */
static Std_ReturnType DetValidateActivePass(void)
{
	DET_VALIDATE(TRUE, 0x33u, 0x44u, return E_NOT_OK);
	return E_OK;
}

/** @brief 清零日志记录 */
static void LogReset(void)
{
	s_logCalls = 0;
	s_logModule = 0u;
	s_logApi = 0u;
	s_logError = 0u;
}

int main(void)
{
	Std_VersionInfoType ver;
	uint32_t countBefore;
	int      logBefore;
	Std_ReturnType ret;

	(void)printf("== like_as host test: Det (real Det.c) ==\n");

	/* ---------- A0. Det_Init 前先人为污染，再由 Init 清零 ---------- */
	(void)Det_ReportError(0x1234u, 0x55u, 0x66u, 0x77u);
	LogReset();
	Det_Init(NULL);
	CheckEq("Det_Init 清零错误计数", 0u, (uint32_t)Det_ErrorCount);
	CheckEq("Det_Init 清零最后模块 ID", 0u, (uint32_t)Det_LastModuleId);
	CheckEq("Det_Init 清零最后 API ID", 0u, (uint32_t)Det_LastApiId);
	CheckEq("Det_Init 清零最后错误码", 0u, (uint32_t)Det_LastErrorId);
	CheckEq("Det_Init 不调用日志钩子", 0, s_logCalls);

	(void)printf("-- A. ReportError：计数 / 最后三元组 / 日志钩子 --\n");

	/* ---------- A1. 单次上报 ---------- */
	ret = Det_ReportError((uint16_t)MODULE_ID_NVM, 0u, 0x0Bu, TST_ERR_NVM_BLOCK_ID);
	CheckEq("ReportError 返回 E_OK（不改变调用方流程）", (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("错误计数 = 1", 1u, (uint32_t)Det_ErrorCount);
	CheckEq("最后模块 ID = MODULE_ID_NVM", (uint32_t)MODULE_ID_NVM,
	        (uint32_t)Det_LastModuleId);
	CheckEq("最后 API ID = 0x0B", 0x0Bu, (uint32_t)Det_LastApiId);
	CheckEq("最后错误码 = NvM E_PARAM_BLOCK_ID(0x0A)", (uint32_t)TST_ERR_NVM_BLOCK_ID,
	        (uint32_t)Det_LastErrorId);
	CheckEq("日志钩子调用 1 次", 1, s_logCalls);
	Check("日志钩子收到同一组参数",
	      (MODULE_ID_NVM == s_logModule) && (0x0Bu == s_logApi) &&
	      (TST_ERR_NVM_BLOCK_ID == s_logError));

	/* ---------- A2. 多错误序列：每次更新"最后"三元组 ---------- */
	(void)Det_ReportError((uint16_t)MODULE_ID_COM, 0u, 0x0Au, TST_ERR_COM_PARAM_PTR);
	(void)Det_ReportError((uint16_t)MODULE_ID_CANTP, 0u, 0x02u, TST_ERR_CANTP_TX_ID);
	CheckEq("连续 3 次上报 → 计数 = 3", 3u, (uint32_t)Det_ErrorCount);
	CheckEq("最后模块 ID = MODULE_ID_CANTP", (uint32_t)MODULE_ID_CANTP,
	        (uint32_t)Det_LastModuleId);
	CheckEq("最后 API ID = 0x02", 0x02u, (uint32_t)Det_LastApiId);
	CheckEq("最后错误码 = CanTp E_INVALID_TX_ID(0x30)", (uint32_t)TST_ERR_CANTP_TX_ID,
	        (uint32_t)Det_LastErrorId);
	CheckEq("日志钩子累计 3 次", 3, s_logCalls);
	Check("最后一次日志与最后三元组一致",
	      (MODULE_ID_CANTP == s_logModule) && (0x02u == s_logApi) &&
	      (TST_ERR_CANTP_TX_ID == s_logError));

	(void)printf("-- B. Start / RuntimeError / TransientFault --\n");

	/* ---------- B1. Det_Start 无副作用 ---------- */
	countBefore = (uint32_t)Det_ErrorCount;
	logBefore = s_logCalls;
	Det_Start();
	CheckEq("Det_Start 不增加错误计数", countBefore, (uint32_t)Det_ErrorCount);
	CheckEq("Det_Start 不调用日志钩子", (uint32_t)logBefore, (uint32_t)s_logCalls);

	/* ---------- B2. 运行时错误/瞬态故障都落到同一记录点 ---------- */
	ret = Det_ReportRuntimeError((uint16_t)MODULE_ID_COM, 0u, 0x42u, TST_ERR_COM_PARAM);
	CheckEq("ReportRuntimeError 返回 E_OK", (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("ReportRuntimeError 计数 +1", 4u, (uint32_t)Det_ErrorCount);
	CheckEq("ReportRuntimeError 记录最后错误码", (uint32_t)TST_ERR_COM_PARAM,
	        (uint32_t)Det_LastErrorId);

	ret = Det_ReportTransientFault((uint16_t)MODULE_ID_CANTP, 0u, 0x06u, TST_ERR_CANTP_UNINIT);
	CheckEq("ReportTransientFault 返回 E_OK", (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("ReportTransientFault 计数 +1", 5u, (uint32_t)Det_ErrorCount);
	CheckEq("ReportTransientFault 记录最后错误码", (uint32_t)TST_ERR_CANTP_UNINIT,
	        (uint32_t)Det_LastErrorId);

	(void)printf("-- C. 版本信息 / 空指针 --\n");

	(void)memset(&ver, 0, sizeof(ver));
	Det_GetVersionInfo(&ver);
	CheckEq("版本 vendorID = 0", 0u, (uint32_t)ver.vendorID);
	CheckEq("版本 moduleID = 15（AUTOSAR Det）", 15u, (uint32_t)ver.moduleID);
	CheckEq("版本 1.0.0", 1u, (uint32_t)ver.sw_major_version);
	CheckEq("版本 minor = 0", 0u, (uint32_t)ver.sw_minor_version);
	CheckEq("版本 patch = 0", 0u, (uint32_t)ver.sw_patch_version);

	countBefore = (uint32_t)Det_ErrorCount;
	logBefore = s_logCalls;
	Det_GetVersionInfo(NULL);
	CheckEq("GetVersionInfo(NULL) 不崩且不计数", countBefore, (uint32_t)Det_ErrorCount);
	CheckEq("GetVersionInfo(NULL) 不调日志钩子", (uint32_t)logBefore,
	        (uint32_t)s_logCalls);

	(void)printf("-- D. DET_VALIDATE：USE_DET 定义 vs 不定义 --\n");

	/* ---------- D1. USE_DET 定义：报错并执行 ret ---------- */
	LogReset();
	countBefore = (uint32_t)Det_ErrorCount;
	ret = DetValidateActiveFail();
	CheckEq("USE_DET 定义：DET_VALIDATE 失败 → 执行 ret 返回 E_NOT_OK",
	        (uint32_t)E_NOT_OK, (uint32_t)ret);
	CheckEq("USE_DET 定义：DET_VALIDATE 失败 → 错误计数 +1",
	        countBefore + 1u, (uint32_t)Det_ErrorCount);
	CheckEq("USE_DET 定义：DET_VALIDATE 用 DET_THIS_MODULE_ID 上报",
	        (uint32_t)MODULE_ID_DET, (uint32_t)Det_LastModuleId);
	CheckEq("USE_DET 定义：DET_VALIDATE 透传 ApiId=0x11", 0x11u,
	        (uint32_t)Det_LastApiId);
	CheckEq("USE_DET 定义：DET_VALIDATE 透传 ErrorId=0x22", 0x22u,
	        (uint32_t)Det_LastErrorId);
	CheckEq("USE_DET 定义：DET_VALIDATE 触发日志钩子", 1, s_logCalls);

	/* ---------- D2. 条件为真：零副作用 ---------- */
	LogReset();
	countBefore = (uint32_t)Det_ErrorCount;
	ret = DetValidateActivePass();
	CheckEq("USE_DET 定义：条件为真 → 返回 E_OK", (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("USE_DET 定义：条件为真 → 计数不变", countBefore,
	        (uint32_t)Det_ErrorCount);
	CheckEq("USE_DET 定义：条件为真 → 不调日志钩子", 0, s_logCalls);

	/* ---------- D3. USE_DET 不定义（独立编译单元）：宏为空 ---------- */
	LogReset();
	countBefore = (uint32_t)Det_ErrorCount;
	ret = DetProbe_OffRun();
	CheckEq("USE_DET 不定义：DET_VALIDATE 为空 → 不执行 ret，返回 E_OK",
	        (uint32_t)E_OK, (uint32_t)ret);
	CheckEq("USE_DET 不定义：错误计数不变（零运行时代价）", countBefore,
	        (uint32_t)Det_ErrorCount);
	CheckEq("USE_DET 不定义：不调日志钩子", 0, s_logCalls);
	CheckEq("USE_DET 不定义：最后三元组保持上一次", (uint32_t)MODULE_ID_DET,
	        (uint32_t)Det_LastModuleId);

	(void)printf("-- det: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
