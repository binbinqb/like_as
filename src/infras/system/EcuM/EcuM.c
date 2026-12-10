/**
 * @file    EcuM.c
 * @brief   ECU 状态管理实现：启动三阶段、RUN/POST_RUN、睡眠/唤醒保持
 *
 * @details 状态迁移规则：
 *          - `EcuM_Init`：Block0/Block1 初始化 → STARTUP_ONE；
 *          - `EcuM_StartupTwo`：Block2 初始化 → STARTUP_TWO；
 *          - `EcuM_MainFunction`：有 RUN 请求 → RUN；否则有 POST_RUN 请求 →
 *            POST_RUN；都没有则保持唤醒/睡眠循环（Twakeup 倒计时）。
 *
 *          本模块不做功耗模式切换，也不直接调用任何驱动；驱动由
 *          `EcuM_Cfg.c` 的表 + `ecum_callout.c` 的 AL 回调决定。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "EcuM.h"
#include "EcuM_Externals.h"
#include "EcuM_Priv.h"
#include "Det.h"

#include <string.h>

/* ============================ [ 数据 ] ============================ */

extern const EcuM_ConfigType EcuM_Config;

static EcuM_ContextType s_context;

/* ============================ [ 内部 ] ============================ */

/** @brief 当前模式（供项目 `ecum` 命令/诊断展示） */
static EcuM_ModeType EcuM_StateToMode(EcuM_StateType state)
{
	switch (state)
	{
		case ECUM_STATE_STARTUP_ONE:
		case ECUM_STATE_STARTUP_TWO:
			return ECUM_MODE_STARTUP;
		case ECUM_STATE_RUN:
			return ECUM_MODE_RUN;
		case ECUM_STATE_POST_RUN:
			return ECUM_MODE_POST_RUN;
		case ECUM_STATE_SLEEP:
			return ECUM_MODE_SLEEP;
		case ECUM_STATE_WAKEUP:
			return ECUM_MODE_WAKE_SLEEP;
		default:
			return ECUM_MODE_OFF;
	}
}

/* ============================ [ 生命周期 ] ============================ */

void EcuM_Init(void)
{
	(void)memset(&s_context, 0, sizeof(s_context));

	/* @SWS_EcuM_02411：Block0（无配置）→ Block1（有配置） */
	EcuM_AL_SetProgrammableInterrupts();
	EcuM_AL_DriverInitZero();
	EcuM_AL_DriverInitOne();

	s_context.state = ECUM_STATE_STARTUP_ONE;
}

void EcuM_StartupTwo(void)
{
	EcuM_AL_DriverInitTwo();
	s_context.state = ECUM_STATE_STARTUP_TWO;
}

void EcuM_Shutdown(void)
{
	/* GO OFF I：通知集成层 → 关外设；GO OFF II 由 AL 回调决定 */
	EcuM_OnGoOffOne();
	EcuM_OnGoOffTwo();
	EcuM_AL_SwitchOff();
	s_context.state = ECUM_STATE_POST_SHUTDOWN;
}

void EcuM_SetState(EcuM_ShutdownTargetType state)
{
	s_context.state = (EcuM_StateType)(ECUM_STATE_POST_RUN | (state & ECUM_SUBSTATE_MASK));
}

/* ============================ [ RUN / POST_RUN ] ============================ */

Std_ReturnType EcuM_RequestRUN(EcuM_UserType user)
{
	(void)user;
	s_context.bRequestRun = TRUE;
	return E_OK;
}

Std_ReturnType EcuM_ReleaseRUN(EcuM_UserType user)
{
	(void)user;
	if (FALSE == s_context.bRequestRun)
	{
		return E_NOT_OK;   /* @SWS_EcuM_04032：不匹配的释放 */
	}
	s_context.bRequestRun = FALSE;
	return E_OK;
}

Std_ReturnType EcuM_RequestPOST_RUN(EcuM_UserType user)
{
	(void)user;
	s_context.bRequestPostRun = TRUE;
	return E_OK;
}

Std_ReturnType EcuM_ReleasePOST_RUN(EcuM_UserType user)
{
	(void)user;
	if (FALSE == s_context.bRequestPostRun)
	{
		return E_NOT_OK;
	}
	s_context.bRequestPostRun = FALSE;
	return E_OK;
}

/* ============================ [ 周期 ] ============================ */

void EcuM_MainFunction(void)
{
	if (TRUE == s_context.bRequestRun)
	{
		if (ECUM_STATE_RUN != s_context.state)
		{
			EcuM_AL_EnterRUN();
			s_context.state = ECUM_STATE_RUN;
		}
	}
	else if (TRUE == s_context.bRequestPostRun)
	{
		if (ECUM_STATE_POST_RUN != s_context.state)
		{
			EcuM_AL_EnterPOST_RUN();
			s_context.state = ECUM_STATE_POST_RUN;
		}
	}
	else
	{
		if (s_context.Twakeup > 0u)
		{
			s_context.Twakeup--;
		}
		else if (ECUM_STATE_SLEEP != s_context.state)
		{
			EcuM_AL_EnterSLEEP();
			s_context.Twakeup = EcuM_Config.TMinWakup;
			s_context.state = ECUM_STATE_WAKEUP;
		}
		else
		{
			/* 保持睡眠态 */
		}
	}
}

EcuM_ModeType EcuM_GetCurrentMode(void)
{
	return EcuM_StateToMode(s_context.state);
}

void EcuM_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, 0x00u, ECUM_E_PARAM_POINTER, return);

	versionInfo->vendorID = 0u;
	versionInfo->moduleID = (uint16_t)MODULE_ID_ECUM;
	versionInfo->sw_major_version = 2u;
	versionInfo->sw_minor_version = 0u;
	versionInfo->sw_patch_version = 0u;
}
