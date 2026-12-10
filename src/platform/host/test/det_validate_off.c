/**
 * @file    det_validate_off.c
 * @brief   Host 用例辅助：在编译期把 USE_DET 关掉，验证 DET_VALIDATE 零开销
 *
 * @details 本文件与 `test_det.c` 编进同一个可执行文件，但**故意先
 *          `#undef USE_DET` 再 include Det.h**：同一份 `Det.h` 在
 *          "定义 USE_DET" 与"不定义 USE_DET"两种编译状态下各展开一次，
 *          从而能在同一套件里断言两种行为，而不是只测其中一种。
 *
 *          @note DET_THIS_MODULE_ID 保留定义，确保两次编译的唯一差异是
 *          USE_DET 本身（Det.h 的生效条件是 `USE_DET && DET_THIS_MODULE_ID`）。
 *
 * @author  binbina
 * @version V1.0.0
 */

#undef USE_DET

#include "Det.h"

/* Det.h 里 MODULE_ID_DET 来自 Modules.h（经 Std_Types.h），先置模块号 */
#ifndef DET_THIS_MODULE_ID
#define DET_THIS_MODULE_ID  MODULE_ID_DET
#endif

/**
 * @brief 在"USE_DET 未定义"的编译单元里执行一次必失败的 DET_VALIDATE
 * @return DET_VALIDATE 展开后不再 return，函数继续执行并返回 E_OK
 * @note   同时验证 macro 为空时不会调用 Det_ReportError（错误计数由调用方检查）。
 */
Std_ReturnType DetProbe_OffRun(void)
{
	DET_VALIDATE(FALSE, 0x11u, 0x22u, return E_NOT_OK);
	return E_OK;
}
