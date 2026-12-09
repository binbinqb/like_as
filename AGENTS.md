# like_as 工程约定

在 `like_as` 仓库编写、修改、评审或清理 CVM0146 BCM 自有嵌入式 C 代码时，先阅读并遵循 [like-as-c-style](.agents/skills/like-as-c-style/SKILL.md)。自有 `.c` 和 `.h` 文件使用英文 Doxygen 文件说明，禁止套用 SSAS 版权和 DCM 规范引用模板。维护上游或 SDK 文件时保留其原有版权、许可和来源声明。

## 问题分析与验证

排查故障、评估架构或接口方案、制定复杂改动计划和做复盘时，使用 `$mao-dialectics` 的问题分析方法。先从源码、配置、日志、测试或台架中查证现象，区分已知事实和待验证假设。找出当前决定结果的关键约束，结合项目接口、时序和硬件条件比较可行方案。选定下一步后，通过构建、测试或台架结果检验判断，并根据证据调整。常规小改动按实际复杂度应用这些步骤，代码实现与评审遵循 `like-as-c-style`。

## App 分组与复用边界

`project/cvm0146_evb` 是项目，`app/` 和 `boot/` 是独立固件工程。每个工程只有一个 `CMakeLists.txt`（工具链、配置生成、源码与模块装配、链接与产物都在其中，互不 include），并持有自己的功能开关 `app.conf`/`boot.conf`、链接脚本和 `build/`。App 和 AppB 是 App 工程的两个链接变体。板级配置、Flash 分区和通信矩阵放在项目 `config/`，Boot 使用自己的诊断路由配置。镜像与工程目录的对应关系由 `project.json` 声明。

| `project/cvm0146_evb/app/src` 分组 | 职责与接口 |
| --- | --- |
| `runtime/` | 应用启动、EcuM 生命周期、A/B 交接和栈监视，由 `main.c` 编排。 |
| `features/` | 当前项目的产品行为，通过 `rte.h` 读写逻辑端口。 |
| `rte/` | 对业务提供端口接口，对运行层提供调度入口。端口映射和周期顺序由现有 `Board.json` 生成。 |
| `services/signals/`、`services/io/` | 分别负责通信信号绑定及接收时间、逻辑 I/O 及采样。对应的平台实现位于 `src/platform`。 |
| `bench/` | Shell 接入和台架命令。产品功能通过产品模块的接口运行。 |

CanIf 等基础软件由 `src/infras/` 提供公共接口，项目选用模块并提供相应配置，芯片实现由 `src/platform` 提供。提取新的共享模块前，先确认公共接口和配置由谁维护、哪些状态归模块、哪些调用依赖平台或项目，并用独立配置或第二个调用方验证复用条件。`bcm_sig_cfg.c` 等带车型信号定义的绑定留在项目侧。

平台通用接口 `platform.h` 位于 `src/platform/include/`，CVM0146 适配位于 `src/platform/cvm0146/`，Host 后端位于 `src/platform/host/`。BSW 模块从自己的 `include/` 导出公共头，跨模块基础类型和编译器契约放在 `src/infras/common/include/`。私有头留在模块内部，确需访问私有结构的配置或平台适配显式声明路径。IoHwAb、ADC 采样和 MUX 的头随 App 的 `services/io/` 一起维护。

`can_test.c`、`com_app.c` 和 `storage_app.c` 暂在 `src/` 过渡，后续按符号和调用入口拆分其中的运行职责与台架职责。迁移应用源码时同步核对 App、AppB、Host 用例和配置检查的源文件入口。
