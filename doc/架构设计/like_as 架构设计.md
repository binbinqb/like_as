# like_as 架构设计（CVM0146 BCM）

> **活文档** ｜ 基线 `main` @ `addd8aa`（2026-12-11）｜ 仓库 `T:/like_as`
>
> 2026-12-11 由同目录五篇文档合并而成：《like_as 架构设计与复用边界》《构建框架设计方案》
> 《tools 分层与职责重构方案》《配置组织与 YAML 迁移》《AS-master 原版架构设计参考》。
> 原文保留在 git 历史（合并前提交 `addd8aa`）中。本文只保留仍然成立的判断，删掉已完成的
> 阶段过程、已失效路径与"当时计划"，不再维护第二份架构口径。
>
> **分工**：命令与工具入口见 [项目主页](../../README.md) 与 [工具索引](../../tools/README.md)；
> 生成物规则见 [配置层约定](../配置层约定.md)；发布动作见 [发布流程](../发布/发布流程.md)；
> 方案与评审过程见 [设计评审](../设计评审/)；台架与里程碑数据见 [历史验收记录](../历史验收记录.md)。
> 本文不重复命令表，只回答"为什么这样分层、现在是什么样、边界在哪里"。
>
> **更新规则**：改分层、装配方式、模块边界、调度顺序或配置形态时同步改本文；已完成阶段的
> 叙事不再保留，只在 §12 追加决策与踩坑。

## 1 总览

**项目装配决定用哪些模块、怎么调度、用哪套配置；共享模块负责协议和公共服务；平台适配把
这些服务落实到芯片。** App 与 AppB 共享一套应用源码、按不同地址链接，Boot 是独立固件工程。
构建链为 Kconfig 选功能 → CMake 描述构建 → Ninja 执行 → Arm GNU GCC 编译，IDE 只是前端；
配置生成工具在这条链之外，显式运行、只写仓库文件。

### 1.1 三层分工

| 层 | 位置 | 负责什么 |
| --- | --- | --- |
| 框架 | `cmake/`、`src/`、`tools/` | 怎么造固件、怎么生成配置、怎么校验；不含具体项目知识 |
| 项目 | `project/cvm0146_evb/` | 这块板的板级事实、通信矩阵、Flash 分区、镜像归属 |
| 工程 | `project/cvm0146_evb/app/`、`boot/` | 这个固件编哪些源、放哪个地址、用哪份功能开关 |

每个工程只有一个 `CMakeLists.txt`。工具链文件在 `cmake/toolchain/`；Kconfig、生成步骤、
链接与产物路径的机制统一在 [cmake/likeas_image.cmake](../../cmake/likeas_image.cmake)，
工程只声明源、模块、槽位与宏。
[App 装配](../../project/cvm0146_evb/app/CMakeLists.txt) 136 行、
[Boot 装配](../../project/cvm0146_evb/boot/CMakeLists.txt) 94 行，没有两份逐字相同的构建段。

### 1.2 四个交付镜像

| 镜像 | 向量表 | 构建目录 | Kconfig 输入 |
| --- | --- | --- | --- |
| `Boot` | `0x00000000` | `project/cvm0146_evb/boot/build/` | `boot/boot.conf` |
| `App` | `0x00020000` | `project/cvm0146_evb/app/build/app_a/` | `app/app.conf` |
| `AppB` | `0x00090000` | `project/cvm0146_evb/app/build/app_b/` | `app/app.conf` |
| `App-no-shell` | 同 App | `project/cvm0146_evb/app/build/app_a-no-shell/` | `app.conf` + `profiles/no-shell.conf` |

地址以 [Flash 分区定义](../../project/cvm0146_evb/config/boot_flash_map.h) 和链接脚本为准；
App/AppB 只差链接脚本与 `APP_SLOT_INDEX`，源码、模块清单和配置完全相同。
`no-shell` 是 App 工程的裁剪变体（profile），不是第四个工程。

### 1.3 与上游 AS 的关系

BSW 的分层、接口和 EcuM 生命周期沿用上游 autoas/as 的组织方式，这部分仍是理解
`src/infras/` 的入口。但仓库已经不是 AS 的移植分支：

| 维度 | 上游 AS | like_as 现状 |
| --- | --- | --- |
| 构建 | SCons + `RegisterConfig` + 生成器按 class 分派 | Kconfig + CMake/Ninja + 自研 YAML 生成器；SCons 已全部移除 |
| 平台 | Simulator 轮询后端 | CVM0146 真实中断、邮箱、DFlash；Host 后端只用于测试 |
| 应用 | 示例应用与弱钩子 | BCM 端口、信号语义、逻辑 I/O、A/B 交接 |
| 配置 | JSON 驱动 AS 生成器 | YAML 真源自研生成器，生成物入库，DBC 已退出构建 |
| 许可 | GPLv3 / 商业双许可 | 自有代码 MIT；AS 派生代码与生成器已于 2026-12-10 前清零 |

因此上游只作为**接口与分层参照**，不再作为代码来源。许可与替换依据见
[THIRD_PARTY_NOTICES](../../THIRD_PARTY_NOTICES.md) 与
[CAN 协议栈规范符合性与重写方案](../设计评审/CAN协议栈规范符合性与重写方案.md)。

## 2 目录与依赖方向

### 2.1 顶层目录

| 位置 | 内容 |
| --- | --- |
| [cmake/](../../cmake/) | 工具链文件与镜像机制，唯一允许读工具链路径的地方 |
| [src/infras/](../../src/infras/) | BSW：communication、diagnostic、memory、system、mcal、shell、libraries、common |
| [src/platform/](../../src/platform/) | `cvm0146/` 芯片适配、`host/` 宿主后端与测试、`include/platform.h` 平台契约 |
| [project/cvm0146_evb/](../../project/cvm0146_evb/) | `project.json`、共享配置、App/Boot 两个工程 |
| [tools/](../../tools/) | 构建、配置、校验、烧写、台架、宿主测试六层与两个支撑目录 |
| [doc/](../) | 架构（本文）、配置约定、发布、设计评审、历史验收 |

### 2.2 依赖方向

只允许单向依赖，反过来就是边界泄漏：

- `app/src` 可以依赖 `src/infras` 与 `src/platform`；`src/infras` 不得包含项目或 App 的头；
- `src/platform/cvm0146` 只实现平台契约，不认识具体业务；`src/platform/host` 提供同一契约的测试后端；
- 工程消费生成物与 BSW 配置表，但**生成物不得在构建期被改写**；
- `tools/` 各层只经 `tools.common.project` 取路径与项目事实；`config` 不得 import `build` 或
  `checks`（B2），构建/检查/烧写/台架/宿主之间只允许单向依赖，跨层一律写全路径。

平台通用接口在 [platform.h](../../src/platform/include/platform.h)，芯片实现放在
`src/platform/cvm0146/`。BSW 模块从自己的 `include/` 导出公共头，跨模块基础类型与编译器契约
放在 `src/infras/common/include/`；私有头留在模块内部，确需访问私有结构时显式声明路径。

## 3 App 内部分组

| 分组 | 职责与接口 |
| --- | --- |
| `runtime/` | [main.c](../../project/cvm0146_evb/app/src/runtime/main.c) 负责启动装配与主循环；`EcuM_Cfg.c` 持有 Zero/One/Two 三张初始化表和 BSW 主函数表；`ecum_callout.c` 接生命周期与 BSW 服务；`boot_app.c` 负责槽位对账、首次注册和启动确认；`stack_mon.c` 记录栈水位 |
| `features/` | 产品行为。`led_biz.c` 是 LED 闭环（控制、闪烁、超时、状态上报）；`bcm_biz.c` 是驻车制动到灯状态的骨架，默认不接管输出 |
| `rte/` | `rte.h` 提供逻辑端口与四态有效性；`rte.c` 分发读写；`rte_cfg.c` 持有端口到 BcmSig/IoHwAb 的绑定；`rte_sched.c` 执行生成的 `Rte_Schedule.h` |
| `services/signals/` | `bcm_sig.c` 做 raw 信号与业务语义转换，`bcm_sig_cfg.c` 持有车型信号表，`rx_mon.c` 记录接收时刻并支持超龄判定 |
| `services/io/` | `iohwab.c` 提供逻辑数字/模拟/输出接口与去抖、安全值、样本有效性；`mux.c`、`iohwab_mux.c` 负责选通与采样组织；`adc_sampler.c` 做非阻塞采样。公共头在 `services/io/include/` |
| `bench/` | `sh_app.c` 接 Shell；`cmd/` 放 14 个命令模块；`led_bench.c` 是台架专用 LED 旁路，经 CAN0 `0x771` 控制、CAN1 `0x772` 回读，与产品 `LedBiz` 并行 |

`can_test.c`、`com_app.c`、`storage_app.c` 仍暂在 `app/src/` 根，同时承担运行职责与台架职责
（CAN 自测回调、Com 周期入口与 dump、存储初始化与命令）。它们由工程 CMakeLists 显式列出，
是 §11 第一项待办的现实对象，不要当成新的目录约定。

RTE 的边界是"业务只认端口名"：业务代码 include `rte.h`，看不到 `COM_SID_*`、报文 ID、字节偏移；
有效性分 `VALID` / `INVALID` / `MAX_AGE_EXCEEDED` / `NEVER_RECEIVED` 四态，由 `BcmSig` + `RxMon`
判定，RTE 只做分发。端口映射与 runnable 顺序来自 [board.yaml](../../project/cvm0146_evb/config/board.yaml)
的 `rte` 段，构建期生成 `Rte_Ports.h`、`Rte_Schedule.h`。

## 4 构建框架

### 4.1 角色链

| 角色 | 只回答 | 输入 | 输出 |
| --- | --- | --- | --- |
| Kconfig | 选了哪些功能/模块 | 根 `Kconfig` + `app.conf`/`boot.conf` + profile 片段 | `build/<树>/kconfig/autoconf.h`、`modules.env` |
| CMake | 编哪些源、什么选项、怎么链接 | 入库源 + Kconfig 产物 + `project.json` | `build.ninja` |
| Ninja | 什么过期了 | CMake 依赖图 + 时间戳 | 命令调度 |
| GCC | `.c/.S → .o → .elf` | 源 + 工具链文件 + 链接脚本 | `.exe`(ELF) / `.map` / `.s19` |
| VS Code | 人怎么触发 | `build.bat`、presets、`.clangd` | 不含路径推断 |

Kconfig 的白名单校验在 `likeas_kconfig()`：工程声明 `REQUIRE_FEATURES`、
`ALLOWED_FEATURES`、`ALLOWED_MODULES`，配置里多出白名单外的功能或模块即 `FATAL_ERROR`，
防止"配置和工程不匹配但碰巧编过"。

### 4.2 `project.json` 契约

[project.json](../../project/cvm0146_evb/project.json) 是镜像归属、构建目录和 profile 的唯一
事实源；脚本只经 [tools/common/project.py](../../tools/common/project.py) 读取，不自己拼路径。

```json
{
  "name": "cvm0146_evb",
  "platform": "cvm0146",
  "configDir": "config",
  "images": {
    "App":  { "project": "app",  "buildDir": "app/build/app_a", "conf": "app/app.conf" },
    "AppB": { "project": "app",  "buildDir": "app/build/app_b", "conf": "app/app.conf" },
    "Boot": { "project": "boot", "buildDir": "boot/build",     "conf": "boot/boot.conf" }
  },
  "profiles": {
    "no-shell": {
      "fragment": "app/profiles/no-shell.conf",
      "buildDirSuffix": "-no-shell",
      "images": ["App", "AppB"]
    }
  }
}
```

约束：路径一律相对项目根；链接脚本与源文件列表**不进契约**（属工程自身）；新增字段必须同时改
`tools/common/project.py` 与本节。`LIKEAS_PROJECT` 环境变量可覆盖项目名，构建与脚本使用同一变量。

### 4.3 镜像机制

[likeas_image.cmake](../../cmake/likeas_image.cmake) 用四个函数把"怎么编"收在一处：

| 函数 | 作用 |
| --- | --- |
| `likeas_kconfig` | 求值功能开关，校验功能/模块白名单，产出 `autoconf.h`、`modules.env` |
| `likeas_configuration` | 构建期生成 Board/Shell 到 `generated/`，建 `firmware_configuration` 目标；通信产物只读 |
| `likeas_image_begin` | 建可执行目标、统一 `-mthumb -mcpu=cortex-m4` 与 C 选项、挂 `autoconf.h` |
| `likeas_image_end` | 编译宏、链接选项、`.map`、`objcopy` 出 `.s19`、建 `<Target>Image` |

**保留可执行目标模型，不改成 OBJECT 库**：本仓库的 `likeas_image_sources` 依赖声明顺序决定
链接顺序，弱符号解析和中断向量落位依赖这个顺序。曾评估"工程只填库目标"的 Zephyr 模型，会打乱
顺序，故不采用。

### 4.4 入口与构建树

| 工程 | preset | 构建目录 |
| --- | --- | --- |
| app | `app_a` / `app_b` | `app/build/app_a` / `app_b` |
| app | `app_a-no-shell` / `app_b-no-shell` | 对应 `-no-shell` 后缀 |
| boot | `boot` | `boot/build` |

`build.bat` 与 `tools/build/build.py` 只是转调 `cmake --preset` + `cmake --build`；
两个 `CMakePresets.json` 只定义 configure preset，没有 buildPreset，构建命令用
`cmake --build <buildDir>`。每个构建树固定四层：

```text
<构建目录>/
├── kconfig/      autoconf.h、modules.env、resolved/
├── generated/    Board/Shell 生成物
├── obj/          中间目标
├── firmware/     .exe / .s19 / .map（唯一交付物）
└── CMake/Ninja 自有文件
```

### 4.5 工具链与可复现构建

- 工具链根目录**只**从 `ARMGCC` 读取，且只写在
  [arm-none-eabi.cmake](../../cmake/toolchain/arm-none-eabi.cmake)；未设置即 `FATAL_ERROR`，
  仓库不提供机器相关默认值。preset 用绝对路径传 `CMAKE_TOOLCHAIN_FILE`。
- 默认构建把 `__DATE__`/`__TIME__` 编进横幅，同一源码两次构建 payload 必不相同。发布与复验用
  `--reproducible --source-date-epoch 0` 固定时间戳，比较时剔除 `.s19` 的 `S0` 头再算 sha256。
  判定口径与基线见 [四镜像 payload 基线](../发布/四镜像payload基线.md)。
- 四镜像复现入口是 `tools/build/release_build.py --twice --clean`，要求构建目录空闲、无并发构建。

### 4.6 已知例外

边界规则不是 100% 机械执行，当前有三处需要知道：

1. `boot/CMakeLists.txt` 保留 `-Wl,--fatal-warnings`（Boot 对告警的额外要求），是工程里唯一的
   链接选项例外；
2. `tools/build/toolchain_check.py` 仍内置 `C:\app\GCC\10.3.1` 兜底，与"只认 ARMGCC"冲突；
   同时 `tool_boundary_check.py` 的 `SKIP_DIRS` 含 `build`，把整个 `tools/build/` 跳过了，所以
   B1 不会报它；
3. `build.py --gen` 是刻意保留的显式入口：它把通信同步当作链外动作触发，不属于普通构建。

## 5 工具分层与边界

`tools/` 按"何时跑、写哪里"分层，每层一个目录、一条边界、一份 README：

| 目录 | 职责 | 入口 |
| --- | --- | --- |
| `build/` | 构建链驱动：preset 映射、Kconfig 桥、Board/Shell 生成、可复现构建 | `tools/build/build.py` |
| `config/` | 链外配置：编排生成、门禁、对账、只读可视化 | `tools/config/config.py` |
| `new_config_tool/` | YAML→C 渲染库与 `tool.py` 七层生成命令，被 config/build/checks 调用 | `tools/new_config_tool/tool.py` |
| `checks/` | 只判断、不产出：回归、边界、生成物、通信表、许可 | `tools/checks/regress_comm.py` |
| `flash/` | 烧写与上板，依赖硬件 | `tools/flash/jlink_flash.py` |
| `bench/` | 台架验收用例 | `tools/bench/` |
| `host/` | 宿主业务用例构建 | `tools/host/host_build.py` |
| `common/` | `project.json` 契约与路径唯一来源 | `tools/common/project.py` |

### 5.1 五条工具边界

| 工具 | 只负责 | 不做什么 |
| --- | --- | --- |
| GCC | `.c → .o → .exe` | 不生成配置、不做代码生成、不做校验 |
| Ninja | 按文件依赖图调度 | 不表达逻辑依赖；不要用 `DEPENDS` 列脚本当指纹 |
| CMake | 把入库源翻译成 Ninja 依赖图 | 不生产配置、不校验、不烧录、不改写仓库 |
| 配置工具 | 生产**入库的**配置资产，显式触发 | 不进构建图；构建期只允许只读守门 |
| `tools/` | 按职责分层 | 不平铺、不混放 |

### 5.2 构建图准入三判据

同时满足才允许进构建图：**输入确定**（只读已跟踪文件）、**产物隔离**（只写构建目录）、
**幂等便宜**（逐字节可复现、秒级）。红线：任何会写仓库的步骤一律链外且必须显式。

### 5.3 边界断言

[tool_boundary_check.py](../../tools/checks/tool_boundary_check.py) 把规则变成六条可执行断言，
进静态回归：

| 编号 | 断言 |
| --- | --- |
| B1 | 工具链绝对路径只允许出现在 `cmake/toolchain/` |
| B2 | `tools/config/` 不得 import `tools/checks/` |
| B3 | CMake 不得同时出现 `config.py` 与 `sync`（构建期不写仓库） |
| B4 | 项目名字面量只允许在 `tools/common/project.py` |
| B5 | `.agents/skills/**/SKILL.md` 引用的仓库路径必须存在 |
| B6 | 活文档（根/工具/项目 README、`doc/README`）的本地链接必须可解析 |

历史快照（`doc/设计评审/`、`历史验收记录`）不参与 B6，允许保留当时的路径；活文档必须跟代码走。

## 6 配置生成

**一层配置 = 一份 YAML 真源 = 一个渲染器 = 一份入库产物。** JSON 不再是真源，也不再有 JSON
中间产物；客户 DBC 不随仓库分发、不在构建/生成输入清单里。通信产物是普通入库源码，构建期只读。

### 6.1 真源与产物

| 层 | 真源 | 产物 |
| --- | --- | --- |
| Board | `config/board.yaml` | 构建期生成 `Board_Cfg`、`IoHwAb_Cfg`、`Mux_Cfg`、`Rte_Ports.h`、`Rte_Schedule.h` |
| Can | `config/can.yaml` | `config/Can_Cfg.c` |
| CanTrcv | `config/cantrcv.yaml` | `config/CanTrcv_Cfg.c/h`（整文件） |
| CanIf | `config/canif.yaml` | `config/CanIf_Cfg.h`（整文件）、`CanIf_Cfg.c`（注入区块） |
| PduR | `config/pduR.yaml` | `config/PduR_Cfg.c/h` |
| CanTp | `config/cantp.yaml` | `config/CanTp_Cfg.h` + App/Boot 两份 `CanTp_Cfg.c` |
| CanSM | `config/cansm.yaml` | `app/config/CanSM_Cfg.c/h` |
| Com | `config/com.yaml` | `config/Com_Cfg.c/h` |
| Shell | `app/config/Shell/Shell.json` | 构建期生成 `Shell_Cfg.c/h` 与 `SH_DISABLE_CMD_*` |

配置目录分三处：项目共享 `project/cvm0146_evb/config/`、App 私有 `app/config/`、Boot 私有
`boot/config/`。Boot 的诊断路由（CanIf/CanTp/PduR/Dcm）独立，避免拉进 App 的路由表。

### 6.2 生成链与守门

`tools/config/config.py` 按固定顺序编排 `new_config_tool`：
**Can → CanTrcv → CanIf → PduR → CanTp → CanSM → Com**，生成后跑生成物断言与通信表对账。
改真源后显式运行 `config.py sync` 并把产物一起提交；`validate`、`import-dbc` 已随 DBC 退役，
只保留返回非零的入口，"退役 ≠ 通过"。

| 动作 | 语义 |
| --- | --- |
| `sync` | 重新渲染并写入入库产物；生成后做自检 |
| `sync --check` | 只读漂移判定：`OK` 退出 0；`UNKNOWN`（无状态文件，新克隆）退出 0 且不假绿；`DRIFT` 退出 2 |
| `check-pdu` | PDU 注册一致性对账 |

状态文件是 `project/cvm0146_evb/build/.genstate.json`（忽略入库），指纹覆盖 YAML、`Shell.json`、
`new_config_tool/**/*.py` 与 `config.py`。生成物带 `@generated` 头，不得手改；生成器不得写时间戳，
否则"重新生成无 diff"永远不成立。

### 6.3 为什么是 YAML

- 配置要给人读：JSON 不能写注释，历史上只能用 `_comment` 数据字段补，YAML 直接用 `#`；
- 信号、路由、调度天然是嵌套结构，TOML/INI 表达层级更啰嗦；
- 同类样板可以靠"缺省即默认"消掉，不必复制 16 个字段；
- 代价是缩进敏感，且当前**没有**用锚点/`ruamel`/GUI，CLI 是唯一入口。

Board 试点是这条判断的证据：换成 YAML 后清空构建重建，8 个生成文件逐字节相同——换格式没有改行为。

当前**没有**做、也不打算顺手做的事：把 `pduR.yaml`/`com.yaml` 合并成 `comm.yaml`（暂缓，等通信重写
进入下一阶段再评估）、Shell 迁移 YAML（CMake 仍用 `string(JSON)` 读 `disabledCmds`）、
配置 GUI（已退役，保留只读 HTML 面板 `config_view.py`）。

## 7 启动、调度与 A/B

### 7.1 启动顺序

```text
StackMon_Init → Platform_Init → PerfMon_Init → Platform_InitTick → RxMon_Init
→ BootApp_Init（链接地址对账、槽尾 meta 自注册）
→ FlashLoader_Init（锁定活动槽）
→ EcuM_Init（Zero 表 + One 表）
→ EcuM_StartupTwo（Two 表：NvM_ReadAll、启动计数、Dem_Init）
→ EcuM_RequestRUN + EcuM_MainFunction（进 RUN、启动总线）
→ BootApp_Confirm（此刻才写 CONFIRMED）
→ CanTest_Init → BcmSig_Init → IoHwAb_Init → AdcSampler_Init
→ BcmBiz_Init → LedBiz_Init → ShApp_Init
```

`EcuM_Init()` 先跑 Zero 表（Port → Can → CanTrcv → Adc → Pwm），再跑 One 表（CanIf、PduR、
CanTp、Dcm、`Storage_InitStack`、Nm/CanNm、Com、ComM、CanSM）。Two 表通过 `Storage_InitData()`
执行 NvM 回读、启动计数与 `Dem_Init`。初始化顺序由表保证，加模块只改表。

### 7.2 周期调度

主循环做 Shell、台架自测帧（默认关）、收帧打印、Bus-Off 观察；到 10 ms 节拍执行：

```text
EcuM_BswService()   CanSM → ComM → Com → Com_Fast → CanNm → Nm → CanTp → CanTp_Fast
                    → Dcm → NvM → Dem
Rte_MainFunction()  BcmSig → BcmBiz → LedBiz → ComApp → AdcSampler → IoHwAb（全 10 ms）
LedBench_MainFunction()
EcuM_MainFunction()
BootApp_MainFunction()
```

两条硬约束：

1. **BSW 主函数只在 `EcuM_DriverMainList` 注册、只在 `EcuM_BswService()` 调用一次。** 历史上
   `main.c` 又直调了 CanTp/Dcm/NvM/Dem，导致四个模块每拍跑两次、所有定时基准减半（S3 5 s 变
   2.5 s），而当时的台架只断言"掉没掉"、不断言"何时掉"，所以是绿的。这类错误要靠静态唯一性
   检查拦，不能靠台架。
2. **应用 runnable 排在 BSW 之后**：本拍解包的信号本拍就能用于决策，端到端少一拍；顺序反过来
   会多一拍。`Rte_MainFunction()` 的顺序与周期由 `board.yaml` 生成，不要在 `main.c` 里另写一份。

`PerfMon` 记录单拍 BSW 耗时与 SysTick 迟到量，可区分"被别人打断"和"自己太慢"；判断 10 ms 是否
稳定仍需同时记录任务启动间隔，并在串口输出、CAN 负载、存储擦除并发时实测。

### 7.3 A/B 启动与确认

Boot 读两槽元数据，按槽状态、镜像校验和尝试次数选槽；每个槽尾部有主备元数据，状态为
`EMPTY`、`TESTING`、`CONFIRMED`、`INVALID`。升级写入由 FlashLoader 与 Boot 侧诊断协作，新镜像
由 App 侧确认。

`BootApp_Confirm()` 在首次推进 RUN 之后调用，**早于** `IoHwAb_Init()`、`BcmSig_Init()` 和业务
初始化；它只检查 BootApp 是否初始化，然后委托 `BootMeta_Confirm()`。所以 `CONFIRMED` 的实际含义
是"RUN 已推进"，不是"业务已就绪"。要让回滚判据有意义，需先定义哪些本地健康条件算启动成功，
再用故障注入验证。

## 8 端到端链路

### 8.1 CAN 驱动与协议栈

```text
TX：应用/Com → PduR → CanIf_Transmit → Can_Write → HTH 查控制器/邮箱
    → CanAc_Transmit → FlexCAN 邮箱
RX：邮箱 ISR → CanAc_MbIsr → CanIf_RxIndication（软件匹配/路由）→ Com 或 CanTp
TX 完成 ISR → 归还邮箱占用 → CanIf_TxConfirmation → 上层确认
```

`Can.c` 持有逻辑控制器与收发器模式，模式切换调 `CanAc_*`；`CanAc` 把逻辑通道翻译成硬件邮箱，
首次 START 配控制器，STOP/SLEEP 只冻结、重启沿用邮箱配置。发送按 HTH 找控制器、邮箱、固定 ID
与 DLC，记录 `swPduHandle`，由完成中断归还；接收以物理邮箱、控制器和实际 CAN ID 上报，再由
CanIf 做软件过滤。跨层核对时分清五种标识：

| 标识 | 含义 |
| --- | --- |
| CAN ID | 帧上的标识与帧类型，用于过滤和报文匹配 |
| `ControllerId` | 软件看到的逻辑控制器，追到通道配置和实际平台资源 |
| HTH / HRH | 发送/接收硬件对象句柄，含义由驱动与 CanIf 配置约定 |
| `TxPduId` / `swPduHandle` | 发送配置索引与确认关联，追谁发起、谁收确认 |
| PduR 路径号 | 路由表索引，查源、目标和目标 PDU |

### 8.2 LED 产品链路与台架旁路

```text
产品：CAN1 0x18FEF121 CCVS.ParkingBrakeSwitch
  → CanIf/PduR/Com → BcmSig + RxMon → RTE LED_CTRL → LedBiz
  → RTE LED_R → IoHwAb → 平台 DIO
  → 模式/相位/故障/输出状态 → RTE/BcmSig → Com → CAN0 0x200（100 ms）

台架：CAN0 0x771 → LedBench_RxIndication → IoHwAb_DoutWrite 三路离散 LED
  → 回读 → CAN1 0x772
```

`BcmSig` 把 raw 信号转成业务语义，`RxMon` 提供接收年龄；RTE 区分有效、无效、超龄、从未收到。
`LedBiz` 分别处理有效控制、无效命令和失联，输出状态按平台写入成功后提交的逻辑状态上报，含义是
软件提交结果，不是引脚实测电平。`IoHwAb` 负责逻辑通道、反相、安全值、去抖和样本有效性。
台架 `LedBench` 与产品 `LedBiz` 可以写同一批通道，这是"输出所有权"待办的具体场景。

### 8.3 诊断与存储

CAN 诊断由 CanIf、PduR、CanTp、Dcm 协作：CanTp 管分段/重组/流控，Dcm 管会话与服务分派，Dem 管
故障事件。Boot 与 App 使用不同的服务集和路由配置。存储经 NvM 逻辑块、MemIf 到 Fee，再由平台
`FeeAc` 落到 DFlash；App 的存储接入分 `Storage_InitStack`（One 阶段）与 `Storage_InitData`
（Two 阶段），之后由 NvM 周期服务推进。应用请求是否提交成功看 API 返回，介质是否写完看作业结果，
两者不能混为一谈。

## 9 复用边界与上游对照

判断"能不能复用"的标准不是代码像不像，而是**换一份配置或后端后，接口行为是否仍能验证**。

### 9.1 哪些是项目私有

- `config/*.yaml` 里的车型信号、报文、调度顺序、引脚与逻辑 I/O；
- `bcm_sig_cfg.c` 的车型绑定；
- Flash 分区与链接脚本；
- Boot 的诊断服务集与路由；
- `CanAc` 的逻辑通道到硬件实例绑定。

这些留在项目侧。提取共享模块前先确认：公共接口和配置由谁维护、哪些状态归模块、哪些调用依赖
平台或项目，并用独立配置或第二个调用方验证复用条件。

### 9.2 四条审查约束（来自上游对照）

1. **先确认构建目标**：查库清单、配置注册和 `USE_*`，沿链接符号找到真实实现；只看头文件只能看到契约。
2. **再确认每份状态由谁拥有**：控制器模式、PDU 模式、待发送请求、恢复状态各有依据和更新者；
   定位问题先找哪个状态没按预期变化。
3. **把时序与回调一起核对**：对每个 Init、MainFunction、中断或轮询入口记录调用方、首调时机、
   周期、上下文和缓冲区有效期。
4. **区分配置一致性与运行证据**：跨层编号/宏一致只是静态必要条件；真实收发、定时和恢复条件
   仍需平台上的运行证据。

### 9.3 明确不做

多平台抽象（第二个平台出现前不做）、devicetree/overlay（板级事实已由 `board.yaml` 表达）、
`sysbuild` 式多镜像单次构建（Boot/App 独立烧写，A/B 是运行期行为）、`west` 式 meta-tool、
`find_package(Likeas)`（单仓库用 `include()` 更直接）。

## 10 验证

| 范围 | 入口 | 覆盖 | 最近状态 |
| --- | --- | --- | --- |
| 静态回归 | `python tools/checks/regress_comm.py` | 15 例：通信表、PDU、配置漂移、生成漂移、a4、gen_gate、RTE/IO 配置、许可、边界 | 15/15 |
| 工具边界 | `python tools/checks/tool_boundary_check.py` | B1~B6 | 6/6 |
| 配置守门 | `python tools/config/config.py sync --check` | 真源与入库产物一致（OK / UNKNOWN / DRIFT） | OK；另有 `tool.py drift` 16 项逐层比对 |
| 通信表 | `python tools/config/can_table_check.py` | 邮箱、HTH、CanIf TX 表、完成中断 | 68/68 |
| 生成物 | `tools/checks/a4_gen_check.py` | `@generated`、幂等、注入区块、无时间戳 | 静态通过 |
| 宿主 | `python tools/host/host_build.py` | Com/Det/NvM/CanTp/Dcm 等 standalone 用例 | 需宿主 C 编译器 |
| 可复现 | `python tools/build/release_build.py --twice --clean` | 四镜像 payload 两轮一致 | 发布前必跑 |
| 台架 | `tools/bench/` | LED 闭环、Bus-Off 恢复、CAN 重连、全量套件 | 需硬件，独占串行 |

已知缺口：`a1_sched_check.py`（BSW 主函数静态唯一性）已被删除且没有替代，§7.2 的教训目前只靠
约定和评审；没有 CI / pre-commit；`tools/build/` 被边界检查跳过；Host 用例依赖 Windows 宿主编译器。

## 11 当前优先级

| 顺序 | 待办 | 状态 | 验收判据 |
| --- | --- | --- | --- |
| 1 | 拆分 `can_test.c`、`com_app.c`、`storage_app.c` 的运行职责与台架职责 | 部分：命令已到 `bench/cmd/`，三个文件仍双职责 | App/AppB/Boot 构建、Host 与现有命令回归入口完整 |
| 2 | 定义输出所有权与启动就绪条件 | 未做：`LedBench` 与 `LedBiz` 可写同一通道；`BootApp_Confirm` 无本地健康判据 | 台架接管退出、初始化失败、选槽回退可复现 |
| 3 | 闭合 CAN 发送在途请求与故障恢复契约 | 部分：Bus-Off 恢复窗口已修（P6b-1），成功/取消/失败契约与取消 API 仍缺 | STOP/START、Bus-Off 恢复后首帧及确认 |
| 4 | 用第二个配置/项目验证共享模块 | 部分：有 `minimal_can.yaml` 合成示例与 RTE 变体，无第二个板级配置 | 交换通道或更换 RTE 端口绑定后接口行为不变 |
| 5 | P7 CanTp/Dcm 自研重构 | R0 回归安全网完成（CanTp/Dcm Host 用例），R1/R2 待做 | 见 [CanTp 与 Dcm 重构方案（CVA 参考）](<../设计评审/CanTp与Dcm重构方案（CVA参考）.md>) |
| 6 | 补回 BSW 调度静态唯一性检查 | 缺失 | 故意制造重复调度时检查返回非零 |

前四项是架构级待办，不应被 P6/P7 的完成状态掩盖；P6/P7 只覆盖了其中第 3、4 项的一部分。

## 12 附录：关键决策与踩坑

### 12.1 构建

- **可执行目标而非 OBJECT 库**：链接顺序参与弱符号与向量落位，OBJECT 库会打乱声明顺序。
- **preset 用 `version: 2`**：兼容 CMake 3.20，不为新语法抬高门槛；没有 buildPreset，统一用
  `cmake --build <dir>`，避免两个入口各记一份参数。
- **CMake 传参两个静默坑**：`cmake_parse_arguments` 的单值参数接不住含分号的串（改多值参数）；
  整串选项塞进一个 genex 不会按分号展开，`-ffunction-sections` 会静默丢失，导致
  `--gc-sections` 退化并暴露未定义符号。改完必须核对 `build.ninja` 的 `FLAGS` 与原版逐字一致。
- **`S0` 头含输出路径**：整文件比较必红，统一剔除 `S0` 后比 payload。
- **`__DATE__`/`__TIME__`**：三个镜像的横幅都编了编译时间，重建必变；发布用
  `SOURCE_DATE_EPOCH` 固定，开发构建不必。
- **工具链缺失即失败是故意的**：比默默用旧路径更安全；换机只改环境变量。
- **构建目录必须空闲**：并行构建/另一会话同时改树会互相踩，复现结论不可信。

### 12.2 配置

- **为什么换掉手写 C 表**：真实矩阵下手工抄字节偏移必然出错（M8 表序、M10 Motorola 位偏移、
  M14 硬件掩码），生成器能把"算错"变成"配不错"。
- **Board 试点先行**：它是唯一"构建期消费且可逐字节验证"的配置，先证明换格式不改行为，再推广。
- **生成物入库**：通信产物随代码走，新克隆无需 DBC 即可构建；代价是改真源后必须重跑 `sync`
  并提交产物，由 `sync --check` 守门。
- **JSON 退场**：旧 JSON 真源已删；`config_source.load()` 只留给校验/可视化读 YAML，
  `materialize()` 已无消费方。**不要**再引入 JSON 中间层。
- **DBC 退场**：客户资料不随仓库分发，DBC 导入器随旧生成器删除；需要导入时另立任务并先过许可评审。
- **未用锚点**：YAML 的锚点方案评估过但未采用，样板靠"缺省即默认"消；不要按旧文档去找
  `comm.yaml`、`shell.yaml` 或 `ruamel`。

### 12.3 工具与文档

- **SCons 已整体移除**，旧《tools 分层》五阶段计划只有"目录分层/边界/lint"部分落地；
  `config.py` 拆包、校验输出统一未做，也不再作为目标。
- **旧生成器目录已删除**（AS 派生，P4-3），`tools/generator/` 不存在；生成器只在
  `tools/new_config_tool/`。
- **边界规则要可执行**：只写在文档里会随重构重新长出重复定义，所以每条规则都配 B1~B6；
  文档路径漂移同理，活文档链接由 B6 守。
- **历史快照不追改**：设计评审、历史验收记录保留当时路径与结论；不要拿它们当现状。

### 12.4 本次合并删除的文档

| 原文档 | 处理 |
| --- | --- |
| `like_as 架构设计与复用边界.md` | 架构事实并入 §1~§11，失效路径/旧命令删除 |
| `构建框架设计方案.md` | P0~P5 过程记录删除；规则、契约、踩坑并入 §4、§5、§12 |
| `tools分层与职责重构方案.md` | 已被现行工具分层取代；只保留边界与准入判据（§5） |
| `配置组织与YAML迁移.md` | 分期计划与 Board 试点过程删除；结论并入 §6、§12 |
| `AS-master 原版架构设计参考.md` | 上游细节不再作为工作参照；血统与四条审查约束并入 §1.3、§9 |

原文可在 git 历史中找回：`git show addd8aa:"doc/架构设计/<文件名>"`。
