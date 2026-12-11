/**
 * @file    Dcm_HostCompat.h
 * @brief   Host 侧补齐 Dcm.c 缺少的前向声明（不改运行时源码）
 *
 * @details `src/infras/diagnostic/Dcm/Dcm.c` 的 `Dcm_MainFunction()` 调用
 *          `Dcm_MainFunction_Request()`（定义在 `Dcm_Dsd.c`）和
 *          `Dcm_MainFunction_Response()`（定义在 `Dcm.c` 后面），两者都**没有**
 *          在任何头文件里声明。GCC 14 起隐式函数声明是错误（不再是警告），
 *          Host 构建因此编不过；固件用的 arm-none-eabi-gcc 版本较老，只报警告。
 *
 *          本文件由 `host_build.py` 用 `-include` 强制注入 **dcm 套件**的每个
 *          编译单元，只补前向声明、不定义任何符号，等价于把 `Dcm_Priv.h`
 *          漏掉的两行声明在 Host 侧补上。R1 修运行时应把这两行加进
 *          `Dcm_Priv.h`，然后删除本文件与 `-include`。
 *
 * @note 仅 Host 用例目录内文件；不参与固件构建。
 *
 * @author  binbina
 * @version V1.0.0
 *
 * @par 修改记录
 * | 版本   | 日期       | 作者    | 变更说明 |
 * |--------|------------|---------|----------|
 * | V1.0.0 | 2026-12-11 | binbina | 首版：P7 R0 补齐 Dcm 内部前向声明 |
 */

#ifndef DCM_HOSTCOMPAT_H
#define DCM_HOSTCOMPAT_H

#ifdef __cplusplus
extern "C" {
#endif

void Dcm_MainFunction_Request(void);
void Dcm_MainFunction_Response(void);

#ifdef __cplusplus
}
#endif

#endif /* DCM_HOSTCOMPAT_H */
