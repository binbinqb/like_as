/**
 * @file    EcuM_Priv.h
 * @brief   EcuM 私有契约：配置表（初始化/周期）与运行上下文
 *
 * @details 字段顺序即配置表 ABI：`EcuM_Cfg.c` 用指定初始化器构造，
 *          `EcuM.c`/`ecum_callout.c` 按字段访问，不可调整顺序。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef ECUM_PRIV_H
#define ECUM_PRIV_H

#include "Std_Types.h"
#include "EcuM.h"

#define DET_THIS_MODULE_ID  MODULE_ID_ECUM

/* ============================ [ 类型 ] ============================ */

typedef void (*EcuM_DriverInitFncType)(const void *config);
typedef void (*EcuM_DriverMainFncType)(void);

/* @ECUC_EcuM_00110 */
typedef struct
{
	EcuM_DriverInitFncType InitFnc;
	const void            *config;
} EcuM_DriverInitItemType;

/** @brief EcuM 配置表 */
typedef struct
{
	const EcuM_DriverInitItemType *DriverInitListZero;   /**< 无配置阶段 */
	const EcuM_DriverInitItemType *DriverInitListOne;    /**< 有配置阶段 */
	const EcuM_DriverInitItemType *DriverInitListTwo;    /**< StartupTwo */
	const EcuM_DriverMainFncType  *DriverMainList;       /**< 10 ms 周期 */
	const EcuM_DriverMainFncType  *DriverMemMainList;    /**< 存储周期 */
	const EcuM_DriverMainFncType  *DriverMainFastList;   /**< 1 ms 周期 */
	uint16_t numOfZero;
	uint16_t numOfOne;
	uint16_t numOfTwo;
	uint16_t numOfMain;
	uint16_t numOfMainMem;
	uint16_t numOfMainFast;
	uint16_t TMinWakup;   /**< 唤醒后保持的拍数 */
} EcuM_ConfigType;

/** @brief EcuM 运行上下文 */
typedef struct
{
	EcuM_StateType state;
	boolean        bRequestRun;
	boolean        bRequestPostRun;
	uint16_t       Twakeup;   /**< 唤醒保持倒计时（拍） */
} EcuM_ContextType;

#endif /* ECUM_PRIV_H */
