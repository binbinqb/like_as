/**
 * @file    test_dem.c
 * @brief   Host 用例：Dem 脏标志只在 NvM 最终成功后清，失败/在途再改保留
 *
 * @details 真编 `src/infras/diagnostic/Dem/Dem.c`，NvM 四个 API 用 stub 模拟
 *          "受理→忙→最终 OK/NOT_OK"的异步时序；对应 P7-H3 的 Dem 侧语义。
 *
 * @author  binbina
 * @version V1.0.0
 */

#include <stdio.h>
#include <string.h>

#include "Dem.h"
#include "Dem_Cfg.h"
#include "NvM.h"

/* ============================ [ 断言框架 ] ============================ */

static int s_pass;
static int s_fail;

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

/* ============================ [ NvM stub ] ============================ */

static uint8_t              s_dtcBlock[NVM_CFG_BLK_DTC_SIZE];
static MemIf_StatusType     s_nvmStatus;
static NvM_RequestResultType s_lastResult;
static int                  s_writeCalls;

Std_ReturnType NvM_GetBlockDataPtrAndLength(NvM_BlockIdType BlockId, void **pDataPtr,
                                            uint16_t *pLength)
{
	if ((BlockId != (NvM_BlockIdType)DEM_CFG_NVM_BLOCK_ID) ||
	    (pDataPtr == NULL) || (pLength == NULL))
	{
		return E_NOT_OK;
	}
	*pDataPtr = s_dtcBlock;
	*pLength = (uint16_t)DEM_CFG_NVM_BLOCK_BYTES;
	return E_OK;
}

MemIf_StatusType NvM_GetStatus(void)
{
	return s_nvmStatus;
}

Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void *NvM_SrcPtr)
{
	(void)NvM_SrcPtr;
	if (BlockId != (NvM_BlockIdType)DEM_CFG_NVM_BLOCK_ID)
	{
		return E_NOT_OK;
	}
	s_writeCalls++;
	/* 受理成功：进入"引擎忙"，最终结果稍后由 s_lastResult 给出 */
	s_nvmStatus = MEMIF_BUSY;
	return E_OK;
}

Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId,
                                  NvM_RequestResultType *RequestResultPtr)
{
	if ((BlockId != (NvM_BlockIdType)DEM_CFG_NVM_BLOCK_ID) ||
	    (RequestResultPtr == NULL))
	{
		return E_NOT_OK;
	}
	*RequestResultPtr = s_lastResult;
	return E_OK;
}

/* ============================ [ 辅助 ] ============================ */

static void ResetAll(void)
{
	(void)memset(s_dtcBlock, 0, sizeof(s_dtcBlock));
	s_nvmStatus = MEMIF_IDLE;
	s_lastResult = NVM_REQ_NOT_OK;
	s_writeCalls = 0;
	Dem_PreInit();
	Dem_Init(NULL);
}

static void ReportFailed(void)
{
	(void)Dem_SetEventStatusWithMonitorData((Dem_EventIdType)DEM_CFG_EVENT_CAN0_BUSOFF,
	                                        (Dem_EventStatusType)DEM_EVENT_STATUS_FAILED,
	                                        (Dem_MonitorDataType)0u,
	                                        (Dem_MonitorDataType)0u);
}

/** @brief 让 NvM 结束当前写并给出最终结果 */
static void CompleteWrite(NvM_RequestResultType result)
{
	s_lastResult = result;
	s_nvmStatus = MEMIF_IDLE;
}

/* ============================ [ 用例 ] ============================ */

static void Test_SuccessClearsDirty(void)
{
	(void)printf("-- 最终成功才清脏 --\n");

	ResetAll();
	ReportFailed();
	Dem_MainFunction();
	CheckEq("脏表首次提交 1 次", 1, s_writeCalls);

	Dem_MainFunction();
	CheckEq("NvM 忙时不再提交", 1, s_writeCalls);

	CompleteWrite(NVM_REQ_OK);
	Dem_MainFunction();
	CheckEq("最终成功后确认，不额外提交", 1, s_writeCalls);

	Dem_MainFunction();
	Dem_MainFunction();
	CheckEq("清脏后不再提交", 1, s_writeCalls);
}

static void Test_FailureKeepsDirty(void)
{
	(void)printf("-- 最终失败保留脏并重试 --\n");

	ResetAll();
	ReportFailed();
	Dem_MainFunction();
	CheckEq("首次提交", 1, s_writeCalls);

	CompleteWrite(NVM_REQ_NOT_OK);
	Dem_MainFunction();     /* 读失败结果，保留脏 */
	Dem_MainFunction();     /* 下一拍重新提交 */
	CheckEq("失败后下一次 MainFunction 重新提交", 2, s_writeCalls);

	CompleteWrite(NVM_REQ_OK);
	Dem_MainFunction();     /* 成功清脏 */
	Dem_MainFunction();
	CheckEq("重试成功后清脏，不再提交", 2, s_writeCalls);
}

static void Test_ModifyWhileInFlight(void)
{
	(void)printf("-- 提交后、写完成前又有修改：不得误清 --\n");

	ResetAll();
	ReportFailed();
	Dem_MainFunction();
	CheckEq("在途写已提交", 1, s_writeCalls);

	/* 写还没完成，DTC 表又被修改 */
	ReportFailed();

	CompleteWrite(NVM_REQ_OK);
	Dem_MainFunction();     /* 旧写成功，但代次不一致 → 保留脏 */
	Dem_MainFunction();     /* 下一拍重投新修改 */
	CheckEq("在途期间的新修改触发重投", 2, s_writeCalls);

	CompleteWrite(NVM_REQ_OK);
	Dem_MainFunction();
	Dem_MainFunction();
	CheckEq("新修改落盘后清脏，不再提交", 2, s_writeCalls);
}

int main(void)
{
	(void)printf("== Dem dirty-flag host check (NvM stub) ==\n");

	Test_SuccessClearsDirty();
	Test_FailureKeepsDirty();
	Test_ModifyWhileInFlight();

	(void)printf("-- dem: %d passed, %d failed\n", s_pass, s_fail);
	return (0 == s_fail) ? 0 : 1;
}
