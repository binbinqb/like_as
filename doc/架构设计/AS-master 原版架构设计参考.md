# AS-master 原版架构设计参考

本文依据 `T:/优秀开源项目/as-master` 的本地源码快照编写。整体以 `CanApp` 为主线，另以 `CanBL` 说明不同应用目标如何装配同一套基础模块。CAN 部分沿本地可查的 Simulator 后端追到 `Can.c` 和 CanIf。快照没有 `.git` 元数据，无法核定上游提交号。本文的源码链接指向该本地快照，正文中的仓库相对路径可用于在其他副本中定位。

## 1. 总体架构

AS 按**应用目标装配、基础软件模块、平台后端、宿主工具**组织。一个应用目标决定使用哪些库、给每个库哪一套配置，以及由哪个平台提供底层操作。项目之间可以复用同一协议实现，同时保留各自的路由表、定时参数和启动入口。

| 目录 | 责任 | 从哪里读起 |
| --- | --- | --- |
| `app/app/` | 示例应用的目标装配、启动入口、应用钩子和配置。CAN、LIN、网络等示例复用公共装配逻辑 | [应用 SConscript](../../../优秀开源项目/as-master/app/app/SConscript) · [应用入口](../../../优秀开源项目/as-master/app/app/main.c) |
| `app/bootloader/` | 独立启动加载目标及其运行循环。按诊断传输方式选模块，有独立的 BL、Dcm 和传输配置 | [Bootloader SConscript](../../../优秀开源项目/as-master/app/bootloader/SConscript) · [启动加载入口](../../../优秀开源项目/as-master/app/bootloader/main.c) |
| `app/examples/` | 特定用例的独立装配，例如 SOME/IP 相关示例 | [SOME/IP 示例](../../../优秀开源项目/as-master/app/examples/someip/SConscript) |
| `infras/include/` | 跨模块公共接口和公共类型，例如 `Can.h`、`CanIf_Can.h`、`PduR.h`、`MemIf.h` | [Can.h](../../../优秀开源项目/as-master/infras/include/Can.h) · [CanIf_Can.h](../../../优秀开源项目/as-master/infras/include/CanIf_Can.h) |
| `infras/communication/`、`infras/diagnostic/` | 信号通信、PDU 路由、传输、网络模式、诊断和故障事件管理 | [通信模块注册入口](../../../优秀开源项目/as-master/infras/communication/SConscript) · [诊断模块注册入口](../../../优秀开源项目/as-master/infras/diagnostic/SConscript) |
| `infras/memory/`、`infras/mcal/` | 存储作业与底层外设公共接口。具体硬件或模拟操作由平台实现 | [NvM 实现](../../../优秀开源项目/as-master/infras/memory/NvM/NvM.c) · [Can 公共实现](../../../优秀开源项目/as-master/infras/mcal/Can/Can.c) |
| `infras/system/`、`infras/libraries/`、`infras/crypto/` | 生命周期管理、定时、Shell、OS/OSAL、通用库和加密服务 | [EcuM 实现](../../../优秀开源项目/as-master/infras/system/EcuM/EcuM.c) |
| `app/platform/simulator/` | 本地快照里的宿主平台实现，提供 CAN、LIN、Flash 等接口的模拟后端 | [Simulator 构建入口](../../../优秀开源项目/as-master/app/platform/simulator/SConscript) |
| `tools/` | SCons 装配框架、JSON 生成器、宿主总线库、模拟器和 PC 工具 | [构建框架](../../../优秀开源项目/as-master/tools/building.py) · [生成器入口](../../../优秀开源项目/as-master/tools/generator/__init__.py) |

原版 README 还列出多个 MCU 及 QEMU 平台的支持范围。本文只分析这个快照里实际存在的代码，平台支持列表可作为进一步查找相应移植工程的入口。 [原版 README](../../../优秀开源项目/as-master/README.md)

## 2. 构建和配置如何装配

### 2.1 构建入口

1. 根 `SConstruct` 将 `tools/` 加入 Python 搜索路径，导入 `building`，通过 `variant_dir` 调用根 `SConscript`。
2. 根 `SConscript` 下钻模块脚本，再调用 `Building()`。各脚本用 `register_application`、`register_library` 等向框架登记目标。
3. 应用类的 `config()` 装配 `LIBS`、`CPPPATH`、`CPPDEFINES`、应用源码与配置。`ApplicationApp` 按模块清单调用 `RegisterConfig()`，同时派生相应的 `USE_*`。例如 `CanApp` 的清单有 CanIf、CanTp、PduR、Com、CanSM、ComM、CanNm 等，平台配置再拼入 Simulator 及宿主依赖。
4. `CanBL` 复用基础通信和诊断模块，使用自己的 `main.c`、配置目录和调用关系。目标名字决定构建图，不能由目录里有哪些源码推断最终镜像链接了哪些模块。

源码入口：[SConstruct](../../../优秀开源项目/as-master/SConstruct) · [根 SConscript](../../../优秀开源项目/as-master/SConscript) · [App 目标](../../../优秀开源项目/as-master/app/app/SConscript) · [BL 目标](../../../优秀开源项目/as-master/app/bootloader/SConscript)

### 2.2 配置链与模块契约

```text
应用目标 → 模块清单及 USE_* → RegisterConfig
                              ├─ JSON → 按 class 分派生成器 → 配置 C/H
                              └─ 手写配置 C/H → 注册为目标配置
模块实现 + 当前目标配置 + 平台后端 → 链接产物
```

- **配置表表达关系。** 典型数据有 PDU 映射、路由方向、连接参数、块定义和定时。一个模块可由不同目标提供不同配置。配置输入既有 JSON，也可直接绑定手写 C，例如应用目标按存储后端选择 Fls 或 Eep 的配置源。
- **编译开关决定代码和结构布局。** 某功能可能同时影响配置结构体字段、调用路径及周期入口。复用模块时要把库、配置、宏、回调和调度作为一套核对。单独把库放进链接清单，无法证明功能路径已编进产物。
- **配置指针按实现确认。** 例如原版 `Can_Init(const Can_ConfigType *Config)` 内部通过 `CAN_CONFIG` 使用链接符号 `Can_Config`。这类入口即使保留配置参数，也应按当前实现核对配置来源和切换能力。

源码入口：[RegisterConfig 与目标装配](../../../优秀开源项目/as-master/tools/building.py) · [生成器按 class 分派](../../../优秀开源项目/as-master/tools/generator/__init__.py) · [Can 配置选择](../../../优秀开源项目/as-master/infras/mcal/Can/Can.c)

## 3. 应用、生命周期与调度

### 3.1 原版应用启动

```text
main → EcuM_Init
       → OSAL_Start（启用时）或进入 Task_MainLoop
Task_MainLoop → EcuM_StartupTwo → Cdd_Init / App_Init → 循环
循环 → 约 1 ms 的 fast 服务
     → 每累计 10 个基准拍执行 MainTask_10ms
     → 每累计 100 个基准拍执行存活指示
     → 循环中执行 Shell、App_MainFunction 等入口
```

EcuM 配置提供三阶段初始化表。`Zero` 放目标选用的 MCU、Port、Can、Lin、Fls／Eep 等较低层入口。`One` 放 CanIf、CanTp、PduR、Com、ComM、NvM 等。`Two` 安排 Dem、Dcm 及按目标启用的网络、加密和其他服务。启用 NvM 时，阶段二的 callout 先发起 `NvM_ReadAll()`，并推进存储作业直到空闲，再执行第三张初始化表。应用层在 `EcuM_StartupTwo()` 之后调用 `App_Init()`。

`MainTask_10ms()` 调用 `EcuM_BswService()`，根据点火和睡眠条件更新 RUN／POST_RUN 请求，然后推进 `EcuM_MainFunction()`。`EcuM_BswServiceFast()` 与普通 BSW 服务有各自入口。EcuM 的 fast 配置表包含按构建条件启用的 `Can_MainFunction_Write()` 和 `Can_MainFunction_Read()`，这两个入口推进 Simulator CAN 收发。示例循环从 `Std_Timer` 分频，`App_MainFunction()` 内还维护自己的业务时间入口。源码体现的是调用安排和目标节拍，实际抖动、超时及顺序仍取决于目标时基和执行耗时。

源码入口：[应用主循环与 RUN 请求](../../../优秀开源项目/as-master/app/app/main.c) · [示例应用钩子](../../../优秀开源项目/as-master/app/app/src/app.c) · [EcuM 配置表](../../../优秀开源项目/as-master/infras/system/EcuM/config/EcuM_Cfg.c) · [EcuM Callout](../../../优秀开源项目/as-master/infras/system/EcuM/EcuM_Callout.c)

### 3.2 Bootloader 是独立应用目标

CAN、LIN 和 DoIP 启动加载目标有各自的模块装配。以 `CanBL` 为例，启动加载入口可以直接提供 `CanIf_RxIndication()`、`CanIf_TxConfirmation()` 和 Bus-Off 回调，借这些符号接入传输路径。它自己的 10 ms 任务推进已选传输层、Dcm 和 `BL_MainFunction()`，循环中还有 CAN 读写轮询与 fast 服务入口。分析启动加载目标时，应按其 `SConscript` 和 `main.c` 确认真正使用的模块与回调提供者。

源码入口：[启动加载目标机制](../../../优秀开源项目/as-master/app/bootloader/SConscript) · [启动加载回调与调度](../../../优秀开源项目/as-master/app/bootloader/main.c)

## 4. CAN 栈的原版设计

### 4.1 公共控制面、平台数据面、上层路由

| 位置 | 拥有的职责 | 关键接口或状态 |
| --- | --- | --- |
| `infras/mcal/Can/Can.c` | 处理控制器和收发器模式，按配置选择通道并调用平台钩子 | `Can_Init()`、`Can_SetControllerMode()`、`Can_GetControllerMode()`、`CanIf_SetTrcvMode()`。通道上下文保存控制器模式与收发器模式 |
| `infras/mcal/Can/Can_Priv.h` | 定义公共 CAN 实现与平台之间的配置和钩子 | `Can_ChannelConfigType`、硬件实例映射、`CanAc_Init()`、`CanAc_DeInit()`、`CanAc_SetSleepMode()` |
| `app/platform/simulator/src/Can.cpp` | 实现平台钩子和 `Can_Write()`，将软件请求交给宿主总线后端 | 通道开启状态、总线映射、待确认句柄、发送队列、轮询入口 |
| `infras/communication/CanIf/CanIf.c` | 基于控制器、PDU 模式和配置表管理上层 PDU 的发送、接收匹配与确认分发 | `CanIf_Transmit()`、`CanIf_RxIndication()`、`CanIf_TxConfirmation()`、`CanIf_ControllerBusOff()` |
| `tools/libraries/Can/` | 提供宿主侧 CAN 设备访问与总线实现，供 Simulator 选用 | 总线后端由宿主构建与运行配置决定 |

原版 `Can_Init()` 初始化各通道的软件模式。`Can_SetControllerMode(STARTED)` 调 `CanAc_Init()`，STOPPED 调 `CanAc_DeInit()`，SLEEP 调 `CanAc_SetSleepMode()`，成功后才提交通道状态。定义 `USE_PORT` 时，收发器 STB 通过 DIO；否则走平台的 pin 钩子。通道状态描述控制器生命周期，业务 PDU 能否收发还要看 CanIf 的 PDU 模式。

源码入口：[Can 公共层](../../../优秀开源项目/as-master/infras/mcal/Can/Can.c) · [Can 私有契约](../../../优秀开源项目/as-master/infras/mcal/Can/Can_Priv.h) · [Simulator CAN](../../../优秀开源项目/as-master/app/platform/simulator/src/Can.cpp) · [CanIf](../../../优秀开源项目/as-master/infras/communication/CanIf/CanIf.c) · [宿主 CAN 库](../../../优秀开源项目/as-master/tools/libraries/Can/SConscript)

### 4.2 发送与完成确认

```text
Com / CanTp / 其他上层
  → 经目标配置的路由或接口 → CanIf_Transmit(TxPduId)
  → Can_Write(HTH, Can_PduType)
  → Simulator can_write(...) / 后端发送队列
  → Can_MainFunction_Write* 推进
  → CanIf_TxConfirmation(swPduHandle) → 配置的上层确认函数
```

`TxPduId` 指向 CanIf 的发送配置。CanIf 根据该项构造 CAN ID、长度、数据指针和软件确认句柄，并把 HTH 交给平台实现。Simulator 的 `Can_Write()` 在该后端按 HTH 选择逻辑通道。空闲时调用 `can_write()`，忙时将请求放进队列。`Can_MainFunction_WriteChannel()` 取出保存的句柄或继续发送队列项，并调用对应确认。这里的完成基于模拟后端与轮询约定。换一种平台后端时，应单独定义 `E_OK`、排队、真正发送完成以及回调触发时机。

源码入口：[CanIf 发送与确认](../../../优秀开源项目/as-master/infras/communication/CanIf/CanIf.c) · [Simulator 发送与轮询](../../../优秀开源项目/as-master/app/platform/simulator/src/Can.cpp) · [原版 CanIf 配置说明](../../../优秀开源项目/as-master/doc/CN/CanIf.md)

### 4.3 接收、缓冲区和故障

Simulator 的 `Can_MainFunction_ReadChannelById()` 通过 `can_read()` 得到 CAN ID、长度和数据，再填写 `Can_HwType` 与 `PduInfoType` 并调用 `CanIf_RxIndication()`。在这个实现中，`ControllerId` 和 `Hoh` 都取逻辑通道号。CanIf 再根据自身配置匹配并分发，编译配置也能启用接收池。栈上的接收数据需要在回调有效期内消费，跨上下文或延后处理要拷贝。

Simulator 支持在相应编译条件下通过模拟后端触发 Bus-Off 事件。CanIf 的 Bus-Off 上报与 CanSM 编译条件相关；启用时，由 CanSM 状态机控制恢复过程和 PDU 模式。模拟事件适合验证状态转换与调用顺序。物理层错误检测、恢复时序和发送完成条件需要对应平台的运行证据。

| 标识 | 意义 | 读码时怎样区分 |
| --- | --- | --- |
| CAN ID | 帧上的标识及帧类型 | 跟踪过滤与报文匹配。 |
| `ControllerId` | 软件看到的逻辑控制器 | 追到通道配置与实际平台资源。 |
| HTH／HRH | 发送／接收硬件对象句柄 | 含义由驱动与 CanIf 配置约定。Simulator 可把它与通道号绑定。 |
| `TxPduId`／`swPduHandle` | 发送配置索引及确认关联信息 | 追踪谁发起请求、哪个回调接收完成通知。 |
| PduR 路由编号 | 路由表里的路径索引 | 在 PduR 配置查源、目标模块和目标 PDU。 |

源码入口：[Simulator 接收与故障上报](../../../优秀开源项目/as-master/app/platform/simulator/src/Can.cpp) · [CanIf 接收和模式](../../../优秀开源项目/as-master/infras/communication/CanIf/CanIf.c) · [CanSM 状态机](../../../优秀开源项目/as-master/infras/communication/CanSM/CanSM.c)

## 5. 其余典型链路怎样分责

| 链路 | 模块各自拥有的工作 | 跟踪建议 |
| --- | --- | --- |
| 信号通信 | Com 处理信号和 I-PDU。PduR 按路由表转发，CanIf 把链路 PDU 送入 CAN 驱动 | 选一条 TX I-PDU，从信号配置追到 Com 周期发送、PduR 目的项、CanIf HTH 和最终确认。 [Com](../../../优秀开源项目/as-master/infras/communication/Com/Com.c) · [PduR](../../../优秀开源项目/as-master/infras/communication/PduR/PduR.c) |
| CAN 诊断 | CanTp 管分段、重组和流控制，PduR 对接传输路径，Dcm 管诊断请求、会话和服务分派，Dem 管故障事件 | 对照同一路由的请求路径和响应确认路径，核对传输周期和缓冲区交接。 [CanTp](../../../优秀开源项目/as-master/infras/communication/CanTp/CanTp.c) · [Dcm](../../../优秀开源项目/as-master/infras/diagnostic/Dcm/Dcm.c) · [Dem](../../../优秀开源项目/as-master/infras/diagnostic/Dem/Dem.c) |
| 网络模式 | 应用／EcuM 提出通信需求，ComM 管通信请求和模式协调，CanSM 管 CAN 网络及控制器转换，Nm／CanNm 管网络管理协议行为 | 分别跟踪控制器、收发器、PDU 三类模式，再追进入和退出的事件。 [ComM](../../../优秀开源项目/as-master/infras/communication/ComM/ComM.c) · [CanNm](../../../优秀开源项目/as-master/infras/communication/CanNm/CanNm.c) |
| 持久化 | NvM 管逻辑块和异步作业，通过 MemIf 接入 Fee／Fls 或 Ea／Eep 后端 | 区分作业提交、实际介质操作、作业完成和 `GetErrorStatus()`；确认初始化、运行和关机都有人推进。 [NvM](../../../优秀开源项目/as-master/infras/memory/NvM/NvM.c) · [MemIf](../../../优秀开源项目/as-master/infras/include/MemIf.h) |
| 应用组件 | `app/app/src/app.c` 提供应用入口和弱钩子，部分示例目标另接入 SWC/RTE 配置与生成流程 | 先看应用目标有没有选择相应生成配置，再查组件端口与 runnable 的实际调用点。 [应用钩子](../../../优秀开源项目/as-master/app/app/src/app.c) · [RTE 生成器](../../../优秀开源项目/as-master/tools/generator/Rte.py) |

## 6. 作为原版设计参考，优先保存哪些约束

原版最有价值的组织方式是**同一模块被多个目标装配**。能否复用取决于公共接口、配置和平台契约能否闭合。以下顺序适合用来审查或学习原版设计。

1. **先确认构建目标。** 查应用的库清单、配置注册和 `USE_*`，沿链接符号找到真实实现。以 `Can_Write()` 为例，从公共头只能看到契约，最终实现由目标选入的平台提供。
2. **再确认每份状态由谁拥有。** `Can.c` 的控制器状态、CanIf 的 PDU 模式、Simulator 的待发送请求、CanSM 的恢复状态分别有依据和更新者。定位问题时，先找哪一个状态没按预期变化。
3. **把时序与回调一起核对。** 对每个 `Init`、`MainFunction`、中断或轮询入口记录调用方、首调时机、周期、上下文和缓冲区有效期。验证正常、忙、失败、停止再启动这几种路径时，始终追到最终结果或确认。
4. **区分配置一致性与运行证据。** 检查跨层编号和宏是必要的静态步骤。Simulator 能检验路由、回调和部分状态机；平台接入后，还需验证真实收发、定时和恢复条件。

本文采用只读源码梳理，未执行原版构建、模拟总线或板级测试。原版使用双许可，复用或分发时以原版许可文件为准。 [原版许可](../../../优秀开源项目/as-master/LICENSE)
