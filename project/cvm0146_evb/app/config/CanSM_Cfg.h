/**
 * @file    CanSM_Cfg.h
 * @brief   CanSM 的时基换算
 *
 * @generated
 *
 * @details 由 tools/new_config_tool 从 cansm.yaml 生成，不要手改。
 *          所有 Bor* 时间在配置里写毫秒，这里换算成主函数拍数。
 *
 * @author  binbina
 * @version V2.0.0
 */

#ifndef CANSM_CFG_H
#define CANSM_CFG_H

#ifndef CANSM_MAIN_FUNCTION_PERIOD
#define CANSM_MAIN_FUNCTION_PERIOD  (10u)
#endif

#define CANSM_CONVERT_MS_TO_MAIN_CYCLES(x)                                         \
	(((x) + CANSM_MAIN_FUNCTION_PERIOD - 1u) / CANSM_MAIN_FUNCTION_PERIOD)

/* 不定义 CANSM_USE_PB_CONFIG：本工程是编译前固定配置。 */

#endif /* CANSM_CFG_H */
