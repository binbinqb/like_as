/**
 * @file    Can.c
 * @brief   CAN 驱动：控制器状态机、HTH 校验、发送入口
 *
 * @details 分工：本文件只有**逻辑**（状态、校验、CAN_BUSY 语义）；
 *          寄存器、邮箱翻译、中断、bus-off 现场全在平台层 `CanAc.c`。
 *
 *          判据是 SWS_CANDriver R25-11；本版实现范围与不实现项登记在
 *          `doc/设计评审/CAN协议栈规范符合性与重写方案.md` §2。
 *
 * @note    `Can_Write` 不检查控制器状态：SWS_CAN 明确由 CanIf/CanSM 保证。
 * @note    模式迁移成功后调用 `CanIf_ControllerModeIndication`（SWS_CANIF_00699），
 *          由 CanIf 决定转发给 CanSM。
 *
 * @author  binbina
 * @version V2.0.0
 */

#include "Can.h"
#include "Can_Cfg.h"
#include "Can_Priv.h"
#include "Can_HwCfg.h"
#include "Det.h"
#include "CanIf_Can.h"   /* CanIf_ControllerModeIndication：模式变化上报 */

/* ============================ [ 宏 ] ============================ */

/**
 * @brief 参数校验
 * @note  DET 打开时上报 `Det_ReportError`；关闭时只返回 `E_NOT_OK`。
 *        不能直接用 `DET_VALIDATE`：它在 DET 关闭时展开为空，校验会被静默跳过。
 */
#if defined(USE_DET) && defined(DET_THIS_MODULE_ID)
#define CAND_CHECK(cond, api, err, ret)   DET_VALIDATE(cond, api, err, ret)
#else
#define CAND_CHECK(cond, api, err, ret)   do { if (FALSE == (cond)) { ret; } } while (0)
#endif

/** @brief 工程配置（单工程一份静态表，见 Can_Cfg.c） */
#define CAN_CONFIG          (&Can_Config)

/** @brief 驱动版本，`Can_GetVersionInfo` 用 */
#define CAND_SW_MAJOR       (2u)
#define CAND_SW_MINOR       (0u)
#define CAND_SW_PATCH       (0u)

/* DET 服务号：取值见 SWS_CAN R25-11 各 API 定义段，写成名字避免裸十六进制 */
#define CAND_API_SET_MODE       (0x03u)  /* Can_SetControllerMode */
#define CAND_API_DIS_INT        (0x04u)  /* Can_DisableControllerInterrupts */
#define CAND_API_ENA_INT        (0x05u)  /* Can_EnableControllerInterrupts */
#define CAND_API_WRITE          (0x06u)  /* Can_Write */
#define CAND_API_VERSION        (0x07u)  /* Can_GetVersionInfo */
#define CAND_API_WAKEUP         (0x0Bu)  /* Can_CheckWakeup */
#define CAND_API_SET_BAUD       (0x0Fu)  /* Can_SetBaudrate */
#define CAND_API_ERROR_STATE    (0x11u)  /* Can_GetControllerErrorState */
#define CAND_API_GET_MODE       (0x12u)  /* Can_GetControllerMode */
#define CAND_API_RX_ERRCNT      (0x30u)  /* Can_GetControllerRxErrorCounter */
#define CAND_API_TX_ERRCNT      (0x31u)  /* Can_GetControllerTxErrorCounter */

/* ============================ [ 小工具 ] ============================ */

/** @brief 通道号是否合法（调用方先校验，再取配置） */
static boolean CanDrv_IsChannel(uint8_t controller)
{
	return ((uint32_t)controller < (uint32_t)CAN_CONFIG->numOfChannels) ? TRUE : FALSE;
}

/** @brief 通道配置 */
static const Can_ChannelConfigType *CanDrv_Channel(uint8_t controller)
{
	return &CAN_CONFIG->channelConfigs[controller];
}

/** @brief 控制器状态（状态存在通道 context 里，CanS/CanSM/平台共享同一份） */
static Can_ControllerStateType CanDrv_State(uint8_t controller)
{
	return CanDrv_Channel(controller)->context->state;
}

/** @brief 写控制器状态 */
static void CanDrv_SetState(uint8_t controller, Can_ControllerStateType state)
{
	CAN_CONFIG->channelConfigs[controller].context->state = state;
}

/* ============================ [ 初始化 ] ============================ */

void Can_Init(const Can_ConfigType *config)
{
	uint8_t i;

	(void)config;   /* 单工程单配置，NULL 与显式传入等价 */
	for (i = 0u; i < CAN_CONFIG->numOfChannels; i++)
	{
		CanDrv_SetState(i, CAN_CS_STOPPED);
	}

#ifdef CAN_USE_CTRL_AC_GLOBAL
	(void)CanAc_GlobalInit(CAN_CONFIG);
#endif
}

void Can_DeInit(void)
{
	uint8_t i;

	for (i = 0u; i < CAN_CONFIG->numOfChannels; i++)
	{
		if (CAN_CS_STARTED == CanDrv_State(i))
		{
			(void)CanAc_DeInit(i, CanDrv_Channel(i));
		}
		CanDrv_SetState(i, CAN_CS_UNINIT);
	}

#ifdef CAN_USE_CTRL_AC_GLOBAL
	(void)CanAc_GlobalDeInit(CAN_CONFIG);
#endif
}

/* ============================ [ 模式切换 ] ============================ */

Std_ReturnType Can_SetControllerMode(uint8_t controller, Can_ControllerStateType transition)
{
	const Can_ChannelConfigType *cfg;
	Std_ReturnType ret = E_OK;

	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_SET_MODE,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK((transition >= CAN_CS_STARTED) && (transition <= CAN_CS_SLEEP),
	             CAND_API_SET_MODE, CAN_E_TRANSITION, return E_NOT_OK);

	/* UNINIT 下要先 Can_Init；模式切换只从 STOPPED/SLEEP 发起 */
	if (CAN_CS_UNINIT == CanDrv_State(controller))
	{
		return E_NOT_OK;
	}

	cfg = CanDrv_Channel(controller);
	switch (transition)
	{
	case CAN_CS_STARTED:
		if (CAN_CS_STARTED != CanDrv_State(controller))
		{
			ret = CanAc_Init(controller, cfg);
			if (E_OK == ret)
			{
				CanDrv_SetState(controller, CAN_CS_STARTED);
				CanIf_ControllerModeIndication(controller, CAN_CS_STARTED);
			}
		}
		break;

	case CAN_CS_STOPPED:
		if (CAN_CS_STOPPED != CanDrv_State(controller))
		{
			ret = CanAc_DeInit(controller, cfg);
			if (E_OK == ret)
			{
				CanDrv_SetState(controller, CAN_CS_STOPPED);
				CanIf_ControllerModeIndication(controller, CAN_CS_STOPPED);
			}
		}
		break;

	case CAN_CS_SLEEP:
		if (CAN_CS_SLEEP != CanDrv_State(controller))
		{
			ret = CanAc_SetSleepMode(controller, cfg);
			if (E_OK == ret)
			{
				CanDrv_SetState(controller, CAN_CS_SLEEP);
				CanIf_ControllerModeIndication(controller, CAN_CS_SLEEP);
			}
		}
		break;

	default:
		ret = E_NOT_OK;
		break;
	}

	return ret;
}

Std_ReturnType Can_GetControllerMode(uint8_t controller,
                                     Can_ControllerStateType *modePtr)
{
	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_GET_MODE,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK(NULL != modePtr, CAND_API_GET_MODE, CAN_E_PARAM_POINTER,
	             return E_NOT_OK);

	*modePtr = CanDrv_State(controller);

	return E_OK;
}

/* ============================ [ 发送 ] ============================ */

Std_ReturnType Can_Write(Can_HwHandleType hth, const Can_PduType *pdu)
{
	const CanHw_HohType *hoh;

	CAND_CHECK((uint32_t)hth < (uint32_t)CAN_HW_HOH_NUM, CAND_API_WRITE,
	           CAN_E_PARAM_HANDLE, return E_NOT_OK);
	CAND_CHECK(NULL != pdu, CAND_API_WRITE, CAN_E_PARAM_POINTER, return E_NOT_OK);
	CAND_CHECK(NULL != pdu->sdu, CAND_API_WRITE, CAN_E_PARAM_POINTER, return E_NOT_OK);

	hoh = &CanHw_Hohs[hth];   /* 范围已校验 */

	/* 邮箱 ID/DLC 配置期写死（厂商 SetTxMsg 不回写），发错 ID 必须报错，
	 * 而不是照发一帧"ID 不对"的报文 */
	if ((pdu->id & CAN_CANID_MASK) != hoh->canId)
	{
		return E_NOT_OK;
	}
	if ((uint32_t)pdu->length > (uint32_t)hoh->dlc)
	{
		return E_NOT_OK;
	}

	/* 邮箱占用与确认句柄在平台侧跟踪；这里只转发，忙时原样返回 CAN_BUSY */
	return CanAc_Transmit(hoh->controller, hoh->msgBufId,
	                      pdu->sdu, pdu->length, pdu->swPduHandle);
}

/* ============================ [ 错误状态与计数 ] ============================ */

#ifdef CAN_SET_BAUDRATE_API
Std_ReturnType Can_SetBaudrate(uint8_t controller, uint16_t baudrateConfigId)
{
	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_SET_BAUD,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK(0u == baudrateConfigId, CAND_API_SET_BAUD,
	           CAN_E_PARAM_BAUDRATE, return E_NOT_OK);

	/* 只在 STOPPED 下允许：运行中重配置会丢在途报文 */
	if (CAN_CS_STOPPED != CanDrv_State(controller))
	{
		return E_NOT_OK;
	}

	return CanAc_SetBaudrate(controller,
	                         CanDrv_Channel(controller)->baudrate,
	                         CanDrv_Channel(controller)->samplePoint);
}
#endif /* CAN_SET_BAUDRATE_API */

Std_ReturnType Can_GetControllerErrorState(uint8_t controller,
                                           Can_ErrorStateType *errorStatePtr)
{
	uint8_t fltConf;

	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_ERROR_STATE,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK(NULL != errorStatePtr, CAND_API_ERROR_STATE,
	           CAN_E_PARAM_POINTER, return E_NOT_OK);

	if (FALSE == CanAc_GetFaultConf(controller, &fltConf))
	{
		return E_NOT_OK;
	}

	switch (fltConf)
	{
	case 1u:
		*errorStatePtr = CAN_ERRORSTATE_PASSIVE;
		break;
	case 2u:
		*errorStatePtr = CAN_ERRORSTATE_BUSOFF;
		break;
	default:
		*errorStatePtr = CAN_ERRORSTATE_ACTIVE;
		break;
	}

	return E_OK;
}

Std_ReturnType Can_GetControllerRxErrorCounter(uint8_t controller,
                                               uint16_t *counterPtr)
{
	uint16_t rx;
	uint16_t tx;

	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_RX_ERRCNT,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK(NULL != counterPtr, CAND_API_RX_ERRCNT,
	           CAN_E_PARAM_POINTER, return E_NOT_OK);

	if (FALSE == CanAc_GetErrorCounters(controller, &rx, &tx))
	{
		return E_NOT_OK;
	}
	*counterPtr = rx;

	return E_OK;
}

Std_ReturnType Can_GetControllerTxErrorCounter(uint8_t controller,
                                               uint16_t *counterPtr)
{
	uint16_t rx;
	uint16_t tx;

	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_TX_ERRCNT,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);
	CAND_CHECK(NULL != counterPtr, CAND_API_TX_ERRCNT,
	           CAN_E_PARAM_POINTER, return E_NOT_OK);

	if (FALSE == CanAc_GetErrorCounters(controller, &rx, &tx))
	{
		return E_NOT_OK;
	}
	*counterPtr = tx;

	return E_OK;
}

/* ============================ [ 中断控制与唤醒 ] ============================ */

Std_ReturnType Can_DisableControllerInterrupts(uint8_t controller)
{
	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_DIS_INT,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);

	return CanAc_SetInterrupts(controller, FALSE) ? E_OK : E_NOT_OK;
}

Std_ReturnType Can_EnableControllerInterrupts(uint8_t controller)
{
	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_ENA_INT,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);

	return CanAc_SetInterrupts(controller, TRUE) ? E_OK : E_NOT_OK;
}

Std_ReturnType Can_CheckWakeup(uint8_t controller)
{
	CAND_CHECK(CanDrv_IsChannel(controller), CAND_API_WAKEUP,
	           CAN_E_PARAM_CONTROLLER, return E_NOT_OK);

	/* 无收发器唤醒源（STB 由平台直接控制），按不支持返回 */
	return E_NOT_OK;
}

/* ============================ [ 版本 ] ============================ */

#ifdef CAN_VERSION_INFO_API
void Can_GetVersionInfo(Std_VersionInfoType *versionInfo)
{
	DET_VALIDATE(NULL != versionInfo, CAND_API_VERSION,
	           CAN_E_PARAM_POINTER, return);

	versionInfo->vendorID = (uint16_t)CAN_VENDOR_ID;
	versionInfo->moduleID = (uint16_t)MODULE_ID_CAN;
	versionInfo->sw_major_version = (uint8_t)CAND_SW_MAJOR;
	versionInfo->sw_minor_version = (uint8_t)CAND_SW_MINOR;
	versionInfo->sw_patch_version = (uint8_t)CAND_SW_PATCH;
}
#endif /* CAN_VERSION_INFO_API */

/* ============================ [ 周期函数：空实现 ] ============================ */
/*
 * 本驱动纯中断驱动：收帧、TX 完成、bus-off 都在中断里处理，没有轮询状态。
 * 保留这些空函数是为了让上层调用不报链接错误，也避免误以为"没调就等于没跑"。
 */

void Can_MainFunction_Write(void)
{
}

void Can_MainFunction_Read(void)
{
}

void Can_MainFunction_WriteChannel(uint8_t channel)
{
	(void)channel;
}

void Can_MainFunction_ReadChannel(uint8_t channel)
{
	(void)channel;
}

void Can_MainFunction_BusOff(void)
{
}

void Can_MainFunction_WakeUp(void)
{
}

void Can_MainFunction_Mode(void)
{
}
