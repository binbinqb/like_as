/**
 * @file    Dcm_Cfg.h
 * @brief   Host Dcm 用例的等价最小配置开关（只给 test_dcm.c 用）
 *
 * @details @section DCMCFG_HOST_WHY 为什么不直接编 app/boot 的 Dcm_Cfg.c
 *          `project/cvm0146_evb/{app,boot}/config/Dcm_Cfg.c` 同时引用
 *          NvM/Fee、Dem、FlashLoader、PduR_Cfg 等平台/项目符号；Host 用例
 *          要钉的是 Dcm 自身的会话/S3/0x78/服务分发，不是这些后端。
 *          所以本文件只保留 app 配置的**开关语义**，配置表在 `test_dcm.c`
 *          里按同样的位置化顺序写一份最小表。
 *
 *          @note 开关组合刻意等价于 app 的"最小可诊断集"：
 *                | 服务 | app | 本用例 | 说明 |
 *                |---|---|---|---|
 *                | 0x10 | ✅ | ✅ | 会话控制 |
 *                | 0x22 | ✅ | ✅ | 读 DID（F190/F187） |
 *                | 0x27 | ✅ | ✅ | 安全访问 |
 *                | 0x31 | ✅ | ✅ | 例程控制（只挂一个测试例程，验会话复位） |
 *                | 0x3E | ✅ | ✅ | 测试仪在线 |
 *                | 0x2E/0x14/0x19 | ✅ | ❌ | 依赖 NvM/Dem/FlashLoader |
 *                | 0x11/0x34/0x36/0x37 | ❌/❌ | ❌ | app 未开；0x11 用作"未知 SID" |
 *
 *                **第二套编译** `dcm_services`（host_build.py 的第二个 dcm 套件）
 *                在同一份源码上额外定义 `DCM_USE_SERVICE_COMMUNICATION_CONTROL` /
 *                `DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL` /
 *                `DCM_USE_SERVICE_CONTROL_DTC_SETTING`，覆盖 0x28/0x2F/0x85
 *                框架与项目钩子；两份 `Dcm_Cfg.h` 均不启用这些宏，A/B 镜像不变。
 *
 *          @warning `DCM_USE_SERVICE_SECURITY_ACCESS` 会让 `Dcm_SesSecAccessType`
 *          从 2 字段变 3 字段（多 `securityMask`）；本用例的每张表都按
 *          3 字段写，改开关时必须同步改表，否则是运行期字段错位。
 *
 * @author  binbina
 * @version V1.1.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-11 | binbina | 首版：P7 R0 Dcm Host 用例最小开关 |
 * | V1.1.0 | 2026-12-11 | binbina | P7 R2：加 0x31（例程会话复位）+ 第二套编译说明 |
 */

#ifndef DCM_CFG_H
#define DCM_CFG_H

/* ============================ [ 周期 ] ============================ */

/** @brief `Dcm_MainFunction()` 的调用周期（ms） */
#define DCM_MAIN_FUNCTION_PERIOD    (10u)

#define DCM_CONVERT_MS_TO_MAIN_CYCLES(x)                                                           \
	(((x) + DCM_MAIN_FUNCTION_PERIOD - 1u) / DCM_MAIN_FUNCTION_PERIOD)

/* ============================ [ 服务裁剪 ] ============================ */

/** @brief 0x22 ReadDataByIdentifier */
#define DCM_USE_SERVICE_READ_DATA_BY_IDENTIFIER

/** @brief 0x3E TesterPresent */
#define DCM_USE_SERVICE_TESTER_PRESENT

/** @brief 0x27 SecurityAccess（会使 Dcm_SesSecAccessType 变 3 字段） */
#define DCM_USE_SERVICE_SECURITY_ACCESS

/** @brief 0x31 RoutineControl（只挂一个测试例程，验"会话切换停止运行中例程"） */
#define DCM_USE_SERVICE_ROUTINE_CONTROL

/* 不定义：0x11 / 0x14 / 0x19 / 0x2E / 0x34 / 0x36 / 0x37 ——
 * 它们要么依赖 Dem/NvM/FlashLoader，要么在本用例里用作"未知 SID"。
 * 0x10 SessionControl 在 Dcm_Dsp.c 里始终编译，无开关。
 * 0x28/0x2F/0x85 由第二套编译（dcm_services）以 -D 打开，不写进本文件。 */

/* ============================ [ 会话掩码 ] ============================ */

/** @brief 会话掩码 = 1 << (会话ID - 1)；与 app `Dcm_Cfg.h` 的命名一致 */
#define DCM_DEFAULT_MASK            (0x01u)
#define DCM_EXTENDED_MASK           (0x04u)

/* ============================ [ 缓冲 ] ============================ */

/** @brief 诊断收发缓冲大小（>= 多 DID 响应 65 字节 + 余量） */
#define DCM_RX_BUF_SIZE             (128u)
#define DCM_TX_BUF_SIZE             (128u)

#endif /* DCM_CFG_H */
