---
name: like-as-c-style
description: >-
  编写、修改、评审或清理 like_as 仓库的 CVM0146 BCM 嵌入式 C 代码时使用。
  统一文件、函数、变量、类型和注释风格，使用英文 Doxygen 和关键处中文注释，
  功能完成后复查本次 diff，清理冗余写法并验证行为。
---

# like_as 嵌入式 C 编码规范

## 选择现有约定

先读目标文件、同层相邻模块和仓库的开发约定。以下规则用于自有应用代码及新模块，命名和实现形式参考 [`led_biz.c`](../../../project/cvm0146_evb/app/src/features/led_biz.c) 和 [`bcm_sig.c`](../../../project/cvm0146_evb/app/src/services/signals/bcm_sig.c)，注释语言以本规范为准。维护上游、SDK 和已有公共接口时沿用对应文件的风格和契约。生成文件的变更从配置源或生成器做起。仅修改任务涉及的代码。

## 文件头

自有 `.c` 和 `.h` 文件用简短的英文 Doxygen `@file` 和 `@brief` 说明模块职责。禁止在文件开头套用 `SSAS - Simple Smart Automotive Software`、`Copyright (C) 2021 Parai Wang <parai@foxmail.com>` 和 `ref: Specification of Diagnostic CommunicationManager AUTOSAR CP Release 4.4.0` 组成的模板。维护上游、SDK 和派生代码时保留适用的版权、许可和来源声明。确有规范依据时，在对应接口或实现旁标记相关条款。

## 文件、函数和变量

| 对象 | 约定 | 示例 |
| --- | --- | --- |
| 自有文件 | 小写下划线，同一模块的源文件与头文件同名 | `lamp_ctrl.c`、`lamp_ctrl.h` |
| 格式 | 自有应用代码沿用 Tab 缩进和独占行的大括号。单语句控制体也使用大括号 | 与 `led_biz.c` 一致 |
| 头文件 | 源文件优先包含自己的头文件。公共头文件只暴露调用者需要的声明和类型 | 私有实现留在 `.c` |
| 函数 | 公共函数用模块前缀加动词或动作。已有周期入口用 `MainFunction`。私有函数用 `static` | `LampCtrl_Init()`、`LampCtrl_GetFeedback()` |
| 类型与常量 | 类型用模块及语义名称。枚举成员、宏用模块前缀和大写下划线 | `LampCtrl_StateType`、`LAMPCTRL_STATE_OFF` |
| 参数及局部变量 | 用 lowerCamelCase，表达含义、单位或方向。输入缓冲使用适当的 `const` | `channelId`、`rxAgeMs`、`feedbackOut` |
| 文件内状态 | `static` 和 `s_` 前缀。布尔变量用可直接理解的条件名 | `s_lastValidRxMs`、`hasValidRequest` |

按接口选择返回值和布尔类型。协议字段、寄存器、持久化数据按契约确定宽度。明确处理带状态返回的操作。确有意忽略返回值时，写明原因。业务代码通过现有 RTE 和 IoHwAb 契约访问 I/O。区分请求、最终命令、施加状态与负载反馈。将板型和车型参数放在现有配置入口。

## Doxygen 英文注释与关键中文注释

- 为文件和公共接口写英文 Doxygen。公共函数的契约写在声明处，按需使用 `@brief`、`@param[in]`、`@param[out]`、`@return`、`@retval`、`@note`。写清单位、有效范围、失败时输出参数行为、调用上下文和时序前提。
- 私有函数有关键前提、副作用或复杂返回语义时，使用英文 Doxygen。实现处避免复制头文件的契约。
- 函数内部可用中文块注释解释关键原因，例如共用 MUX 地址的保持时间、无效报文的超时规则或寄存器顺序。删除复述赋值和分支的注释。
- 有规范依据时标记实际 DBC 字段、芯片手册章节或规范条款。

```c
/**
 * @brief Process the latest remote lamp request.
 * @param[in] nowMs Monotonic timestamp in milliseconds.
 * @note Call once per BCM application cycle.
 */
void LampCtrl_MainFunction(uint32_t nowMs);
```

实现中可写 `/* 无效帧不刷新请求时间，避免持续无效帧掩盖超时。 */`。

## 功能完成后的第二轮评审

功能完成后，对照同层模块复查本次任务的 diff。按以下检查项做最小修改，并保留接口契约、输出参数行为、错误处理、调度顺序和时序语义。

- **注释与结构** 检查复述代码或重复接口契约的注释、只有转发而无独立职责的封装，以及可由现有状态推导的重复状态。保留 Doxygen 契约和解释关键原因的中文注释。
- **防御与控制流** 对照调用链确认前提，清理内部路径中已由契约保证的重复检查。保留公共入口、外部输入和 I/O 所需的校验与错误处理。嵌套较深时，可在保持清理动作、副作用和返回语义的前提下，用提前返回简化。
- **嵌入式 C** 将临时变量限制在实际使用的作用域，检查私有函数和跨调用状态的 `static`、只读数据和入参的 `const`、状态返回值的处理，以及业务层是否通过既有 RTE 和 IoHwAb 接口访问 I/O。命名、类型和层间契约沿用本仓库约定。

修改 C 代码后按仓库 [README](../../../README.md) 构建，并用现有测试或台架验证改动涉及的行为。报告实际验证结果和未验证项。

检查项参考 [Cursor deslop](https://github.com/cursor/plugins/blob/main/cursor-team-kit/skills/deslop/SKILL.md) 和 [embedded-cstyle](https://github.com/rovinax/embedded-skills/blob/master/skills/embedded-cstyle/SKILL.md)。
