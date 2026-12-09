# like_as 架构设计与复用边界

本文梳理 `like_as` 的 CVM0146 BCM 工程，基线为 `main` 的 `58ced6f`（按职责重组 BCM 应用目录）。阅读时工作区另有 CanTp、Dcm、配置和诊断工具改动。**2026-12-09 更新**：构建体系已收敛到 Kconfig + CMake + Ninja（SCons 全部移除），工具分层与边界见 [构建框架设计方案](构建框架设计方案.md)；本文保留架构判断，构建相关的具体路径以该方案为准。诊断部分只追踪模块职责及目标装配，不逐项描述这些进行中的协议改动。上游对照以同目录的 [AS-master 原版架构设计参考](<AS-master 原版架构设计参考.md>) 为准。

## 1. 架构总览

**项目装配决定用哪些模块、怎么调度以及用哪套配置。共享模块负责协议和公共服务，平台适配负责把这些服务落实到芯片。** `like_as` 沿用 AS 的 BSW 接口，构建装配由 CMake 描述，并在 App 内增加了面向 BCM 的端口、信号语义和板级 I/O。`App`、`AppB` 共享一套应用源码，按不同地址链接。`Boot` 有自己的入口和诊断配置。

| 层次 | 位置 | 职责 |
| --- | --- | --- |
| 应用装配 | `project/cvm0146_evb/app/`、`project/cvm0146_evb/boot/` | 选择模块、平台、配置和链接地址，确定启动与周期调用顺序。 [App 装配](../../project/cvm0146_evb/app/CMakeLists.txt) · [Boot 装配](../../project/cvm0146_evb/boot/CMakeLists.txt) |
| BCM 业务与服务 | `project/cvm0146_evb/app/src/` | 实现业务状态机、端口、信号绑定、I/O、启动和台架入口。 [分组约定](../../AGENTS.md) |
| 基础软件 | `src/infras/` | 提供 CanIf、CanTp、PduR、Com、CanSM、Dcm、Dem、NvM、EcuM 等实现。公共头由各模块的 `include/` 导出，共同基础类型放在 `common/include/`。 [公共 CAN 接口](../../src/infras/mcal/Can/include/Can.h) · [PduR](../../src/infras/communication/PduR/PduR.c) |
| 平台适配 | `src/platform/cvm0146/`、`src/platform/include/` | 利用芯片 SDK 实现时基、控制台、CAN、ADC、DIO、存储与启动跳转。构建时消费所选项目的板级配置。 [平台构建入口](../../src/platform/cvm0146/CMakeLists.txt) · [平台公共契约](../../src/platform/include/platform.h) |
| 验证和生成 | `src/platform/host/`、`tools/` | 使用同一份应用源码做 Host 测试，检查配置一致性，并用串口和 CAN 做台架验证。 [Host 构建](../../tools/host/host_build.py) · [工具索引](../../tools/README.md) |

### 1.1 App 内部分组

| 分组 | 模块与接口 |
| --- | --- |
| `runtime/` | `main.c` 负责装配，`EcuM_Cfg.c` 和 `ecum_callout.c` 负责初始化、BSW 调度和生命周期接入，`boot_app.c` 负责 App 侧升级交接。 [运行入口](../../project/cvm0146_evb/app/src/runtime/main.c) |
| `features/` | `led_biz.c` 实现 LED 闭环，`bcm_biz.c` 是驻车制动到灯状态的业务骨架，上电默认不接管。两者通过 RTE 访问逻辑端口。 [LED 业务](../../project/cvm0146_evb/app/src/features/led_biz.c) · [BCM 业务](../../project/cvm0146_evb/app/src/features/bcm_biz.c) |
| `rte/` | `rte.h` 为业务提供逻辑端口和有效性接口，`rte.c` 分发读写，`rte_sched.c` 推进应用 runnable。 [RTE 契约](../../project/cvm0146_evb/app/src/rte/rte.h) · [调度器](../../project/cvm0146_evb/app/src/rte/rte_sched.c) |
| `services/signals/` | `BcmSig` 绑定 Com 信号和业务语义，`RxMon` 记录接收时刻，`bcm_sig_cfg.c` 持有车型信号映射。 [信号绑定](../../project/cvm0146_evb/app/src/services/signals/bcm_sig.c) · [车型绑定表](../../project/cvm0146_evb/app/src/services/signals/bcm_sig_cfg.c) |
| `services/io/` | IoHwAb 提供逻辑数字、模拟和输出接口，AdcSampler 负责非阻塞采样，MUX 负责选通和采样组织。板级后端由平台提供，Host 可替换为测试实现。 [IoHwAb](../../project/cvm0146_evb/app/src/services/io/iohwab.c) · [采样调度](../../project/cvm0146_evb/app/src/services/io/adc_sampler.c) · [平台 I/O 后端](../../src/platform/cvm0146/src/IoHwAbAc.c) |
| `bench/` | Shell 接入及命令注册。另有 `can_test.c`、`com_app.c`、`storage_app.c` 暂在 `src/`，它们同时提供运行入口和台架能力，拆分时以函数职责为准。 [Shell 接入](../../project/cvm0146_evb/app/src/bench/sh_app.c) · [CAN 混合模块](../../project/cvm0146_evb/app/src/can_test.c) · [存储混合模块](../../project/cvm0146_evb/app/src/storage_app.c) |

## 2. 构建、配置和参数归属

当前目录已按项目和固件工程划分。根入口支持 `--project=cvm0146_evb`。也可在 `app/` 或 `boot/` 内直接用 `cmake --preset`（见各工程的 `CMakePresets.json`）。Board 与 Shell 的生成物落在各构建目录的 `generated/` 下。项目共享 CAN 矩阵和物理配置，Boot 的诊断 PDU 配置由 Boot 自己提供。

| 目标 | 向量表地址 | 装配边界 |
| --- | --- | --- |
| `Boot` | `0x00000000` | 初始入口、选槽、校验、升级模式和跳转。独立链接，提供 Boot 版 CanIf、PduR、Dcm 等配置。 |
| `App` | `0x00020000` | A 槽应用。 |
| `AppB` | `0x00090000` | B 槽应用。同源使用不同链接脚本与槽位定义。 |

App/A-B 两个变体共享源文件分组、库清单和模块配置。地址以实际链接脚本与 Flash 分区头为准。部分构建文件的历史注释仍有旧地址或旧库清单，判读目标时应核对当前 `CMakeLists.txt` 的模块清单、链接参数及 Map。 [App 装配](../../project/cvm0146_evb/app/CMakeLists.txt) · [Boot 装配](../../project/cvm0146_evb/boot/CMakeLists.txt) · [A 槽链接脚本](../../project/cvm0146_evb/app/linker/CVM0146_app_a.ld) · [B 槽链接脚本](../../project/cvm0146_evb/app/linker/CVM0146_app_b.ld) · [Flash 分区定义](../../project/cvm0146_evb/config/boot_flash_map.h)

| 输入 | 产物及消费者 |
| --- | --- |
| `Board.json` | 板级时钟、引脚、CAN 波特率、逻辑 I/O、RTE 端口和 runnable 顺序。构建时生成 `Board_Cfg`、`IoHwAb_Cfg`、`Mux_Cfg`、`Rte_Ports.h`、`Rte_Schedule.h` 等。 |
| `Can.json`、`CanIf.json`、`PduR.json`、`Com.json` 及 OEM DBC | 描述邮箱、发送句柄、软件过滤、PDU 路由及信号布局。`tools/config/config.py` 统一调用生成和同步入口，`sync_can`、`sync_canif`、`sync_pdur` 按依赖顺序执行。 |
| `Shell.json` | 定义命令裁剪范围。应用构建将禁用项转换为编译宏。 |
| 模块 `*_Cfg.c/h` | 提供目标的配置对象，平台 CMake 按模块注册。通信生成中间文件与入库配置应区分，缺 OEM DBC 时可使用已入库的通信配置构建，通过构建也不能证明全量再生成功。 |

源码入口：[板级配置](../../project/cvm0146_evb/config/Board/Board.json) · [CAN 配置输入](../../project/cvm0146_evb/config/Can/Can.json) · [配置工具](../../tools/config/config.py) · [生成规则](../配置层约定.md)

## 3. 启动、运行和更新

### 3.1 App 启动与周期调度

```text
平台初始化 → BootApp / FlashLoader 初始化 → EcuM_Init → EcuM_StartupTwo
           → 请求并推进 RUN → BootApp_Confirm
           → BcmSig、IoHwAb、AdcSampler、业务初始化 → Shell 接入

主循环 → Shell、台架 CAN 辅助、Bus-Off 观察
       → 到 10 ms 时推进 EcuM_BswService → Rte_MainFunction
       → EcuM_MainFunction → BootApp_MainFunction
```

EcuM 的 Zero 表先配置 Port，再初始化 Can、Adc、Pwm。One 表初始化通信、诊断和存储栈，Two 表通过 `Storage_InitData()` 等入口执行回读、启动计数等数据初始化。BSW 的周期函数以 EcuM 表为统一入口，存储阻塞等待等特定调用有独立用途。App 的 RTE 表按 `BcmSig → BcmBiz → LedBiz → ComApp → AdcSampler → IoHwAb` 执行。目前这些 runnable 都配置为 10 ms，表项先后顺序就是同一拍的数据依赖。 [启动与循环](../../project/cvm0146_evb/app/src/runtime/main.c) · [EcuM 表](../../project/cvm0146_evb/app/src/runtime/EcuM_Cfg.c) · [EcuM Callout](../../project/cvm0146_evb/app/src/runtime/ecum_callout.c) · [RTE 配置](../../project/cvm0146_evb/config/Board/Board.json)

`main.c` 到期后按当前时间更新时间基准，每次执行一拍。遇到长耗时，基于拍数的 BSW 定时会随实际调用间隔被拉长。现有 PerfMon 可以观察部分运行耗时。若要判断 10 ms 周期是否稳定，还需同时记录任务启动间隔，并在串口输出、CAN 负载和存储操作并发时实测。 [10 ms 调度入口](../../project/cvm0146_evb/app/src/runtime/main.c) · [性能监控](../../src/platform/cvm0146/src/perf_mon.c)

### 3.2 A/B 启动与升级交接

Boot 读取两槽元数据，处理升级启动请求，按槽位状态、镜像校验和尝试次数决定启动目标。每槽尾部有主备元数据，状态包括 `EMPTY`、`TESTING`、`CONFIRMED` 和 `INVALID`。升级写入由 FlashLoader 和 Boot 侧诊断装配协作，新镜像的确认由 App 发起。App 侧交接、写入工具、槽地址和链接脚本都必须遵守同一分区定义。 [Boot 主入口](../../project/cvm0146_evb/boot/src/main.c) · [选槽与校验](../../project/cvm0146_evb/boot/src/boot_choice.c) · [元数据实现](../../src/platform/cvm0146/src/BootMeta.c) · [升级写入实现](../../src/platform/cvm0146/src/FlashLoader.c)

当前 `BootApp_Confirm()` 在首次推进 RUN 后调用，早于 `IoHwAb_Init()` 和业务初始化。确认函数检查 BootApp 是否初始化，然后委托 `BootMeta_Confirm()`。因此 `CONFIRMED` 的实际含义应按调用顺序解读。独立确认哪些本地条件算启动成功，才能用故障注入验证回滚判据。 [确认调用点](../../project/cvm0146_evb/app/src/runtime/main.c) · [App 槽位确认](../../project/cvm0146_evb/app/src/runtime/boot_app.c)

## 4. 端到端链路

### 4.1 CAN 驱动和协议栈

```text
应用信号 → Com → PduR → CanIf → Can_Write → CanAc → FlexCanDrv → 邮箱
邮箱 ISR → CanAc → CanIf_RxIndication → 软件匹配/路由 → Com 或 CanTp
TX 完成 ISR → 释放邮箱占用 → CanIf_TxConfirmation → 上层确认
```

`Can.c` 持有逻辑控制器和收发器模式，模式切换调用 `CanAc_*`。`Can_Write()` 的平台实现在 `CanAc.c`。`CanAc` 翻译硬件邮箱表，首次 START 时配置控制器，后续 STOP／SLEEP 进入冻结，重启沿用已有邮箱配置。发送端用 HTH 找控制器、邮箱、固定 ID 与 DLC，记录 `swPduHandle`，由完成中断归还。接收端以物理邮箱、控制器和实际 CAN ID 上报，再由 CanIf 软件过滤。CAN ID、HTH、邮箱号、TxPduId 和 PduR 路径号属于不同接口，跨层核对时应分别追踪。 [Can 公共层](../../src/infras/mcal/Can/Can.c) · [CanAc](../../src/platform/cvm0146/src/CanAc.c) · [厂商 FlexCAN](../../src/platform/cvm0146/sdk/drivers/flexcan/flexcan_drv.c) · [CanIf](../../src/infras/communication/CanIf/CanIf.c)

### 4.2 LED 业务、信号有效性和 I/O

```text
CAN1 CCVS.ParkingBrakeSwitch → CanIf / PduR / Com → BcmSig + RxMon
    → RTE LED_CTRL → LedBiz → RTE LED_R → IoHwAb → 平台 DIO
    → 模式、相位、故障与输出状态 → RTE / BcmSig → Com → CAN0 0x200
```

`BcmSig` 转换 raw 信号和业务语义，接收年龄由 `RxMon` 提供。RTE 区分有效、无效、超龄、从未收到。LedBiz 分别处理有效控制、无效命令和失联，输出状态按平台写入成功后提交的逻辑状态上报，其含义是软件提交结果。IoHwAb 负责逻辑通道、反相、安全值、去抖和样本有效性，AdcSampler 负责采样推进。当前板配置还包含 Host 测试通道，`selectBuses` 和 `devices` 为空。 [车型信号绑定](../../project/cvm0146_evb/app/src/services/signals/bcm_sig_cfg.c) · [LED 业务](../../project/cvm0146_evb/app/src/features/led_biz.c) · [I/O 配置](../../project/cvm0146_evb/config/Board/Board.json) · [LED 用例](../../tools/bench/led_loop_check.py)

### 4.3 诊断和存储

CAN 诊断由 CanIf、PduR、CanTp 和 Dcm 协作。CanTp 管传输，Dcm 管服务，Dem 管故障事件。Boot 和 App 使用不同服务和路由配置。存储通过 NvM 接口管理逻辑块，平台配置将 Fee 适配到 DFlash。App 的存储接入分栈初始化与数据初始化，后续由 NvM 周期服务推进。应用是否成功提交请求与介质是否写完，应分别看 API 返回和作业结果。 [Boot 诊断装配](../../project/cvm0146_evb/boot/CMakeLists.txt) · [App 存储接入](../../project/cvm0146_evb/app/src/storage_app.c) · [NvM 板级配置](../../project/cvm0146_evb/config/NvM_Cfg.c) · [DFlash 适配](../../src/platform/cvm0146/src/FeeAc.c)

## 5. 对照原版与后续优先级

相较原版的示例目标和 Simulator，`like_as` 将配置和执行固定到具体 BCM 板与车型。共有的模块装配、EcuM 生命周期和协议 API 仍可用。变化集中在真实硬件中断、项目配置生成、最小 RTE、IoHwAb 和 A/B 分区。能否复用，应以替换配置或后端后仍能验证接口行为为准。

| 顺序 | 应解决的边界 | 判断依据与验收 |
| --- | --- | --- |
| 1 | **完成项目装配与台架职责拆分。** | `can_test.c` 同时拥有自测、CAN/诊断回调和 Bus-Off 观察，`storage_app.c`、`com_app.c` 也有双重职责。先按符号和调用方归属拆分。以 App/AppB/Boot 构建、Host 和现有命令回归确认入口完整。 |
| 2 | **定义输出所有权和启动就绪条件。** | 台架可直接写 IoHwAb，业务也会写同一通道。明确接管、交还和安全状态。与此同时，把“测试镜像可确认”对应到明确的本地健康条件。用台架接管退出、初始化失败和选槽回退验证。 |
| 3 | **闭合 CAN 发送与故障恢复契约。** | 当前发送依赖邮箱占用和完成中断。CanIf 到 CanSM 的 Bus-Off 路径受宏控制，App 有独立复查。明确在途请求的成功、取消和失败，以及恢复后何时放行 PDU。以 STOP/START、Bus-Off 恢复后的首帧及确认验证。 |
| 4 | **用第二个配置验证共享模块。** | `CanAc` 仍有逻辑通道到硬件实例的固定绑定，`BcmSig` 的矩阵配置有项目语义。优先用交换通道或更换 RTE 端口绑定验证公共契约，再将具备独立配置、状态和测试的模块提到共享位置。 |

## 6. 验证范围

- 本次 `a1_sched_check.py` 通过，带一条 CanIf 周期入口／编译配置告警。
- 本次 `can_table_check.py` 通过 68 项，覆盖邮箱、HTH、CanIf TX 表及发送完成中断配置。
- 本次 `led_loop_check.py --static` 核对了报文布局，未打开 CAN 总线。之前重组时记录的 App、AppB、Host 与 RTE 变体结果属于当时的构建证据。本次文档评审未重新构建固件或跑台架。

验证入口：[调度表规则](../../tools/checks/rte_sched_check.py) · [CAN 表一致性](../../tools/config/can_table_check.py) · [RTE 端口变体](../../tools/checks/rte_portmap_check.py) · [Host 测试](../../tools/host/host_build.py) · [台架验收](../../tools/bench/README.md)
