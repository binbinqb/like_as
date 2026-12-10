# CAN 协议栈规范符合性与重构方案（扩展：通信全链路 + 配置工具）

> 2026-12-10 ｜ 基线 `main` @ `57bc999` ｜ 状态：**阶段 0 完成，阶段 1 待启动**
>
> 判据（契约）：
> [SWS_CANDriver](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANDriver.pdf)、
> [SWS_CANInterface](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANInterface.pdf)、
> [SWS_CANTransportLayer](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANTransportLayer.pdf)、
> [SWS_CANTransceiverDriver](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf)、
> [SWS_PDURouter](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_PDURouter.pdf)、
> [SWS_COM](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_COM.pdf)、
> [SWS_RTE](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_RTE.pdf)、
> [RS_CAN](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_RS_CAN.pdf)
>
> 概念索引：`doc/AUTOSAR 学习文档/`（04-通信、06-配置与变体、08-落地BCM）
> 行为参照：[开源小满 XMen](https://atomgit.com/easyxmen/XMen)（LGPL-2.1，**只读参照，不复制代码**）

---

## 0 一句话结论

1. **底层已经不是主要矛盾。** Can / CanTrcv / CanIf 已按规范自研，三层配置（`can.yaml`/`cantrcv.yaml`/`canif.yaml`）由 `tools/new_config_tool` 接管，漂移断言进了回归。
2. **现在卡住可读性与规范性的，是配置真源分散。** 同一事实同时存在于 4 份 JSON、3 份 YAML、3 个旧脚本和一堆生成器约定里——读一层代码要先读脚本。
3. **所以顺序是：先收配置，再改实现；实现按调用链自下而上。** 先做阶段 1（配置收口：CanIf_Cfg.h 宏 → CanTp/CanSM/CanNm → Com 输入契约（冻结）→ PduR 路由 → 诊断链（Dcm）），再按 Can → CanIf → PduR → CanTp/CanNm/CanSM → Com → RTE 的顺序重构；DBC 接入与 GUI 放最后。

## 1 范围与三份资料的使用边界

本文档原来只答"CAN 栈要不要重写"。现在的范围是**一条完整线路**：

```
DBC/矩阵 → 配置真源(YAML) → 渲染器 → 各层 xxx_Cfg.c/h → BSW 栈运行期 → RTE → 应用信号
```

三份资料各管一段，不能互相替代：

| 资料 | 用途 | 边界（明确不做的事） |
|---|---|---|
| 官方 SWS（R25-11） | **契约判据**：API 语义、回调、DET、配置类 | 不拿 XMen 的实现反推"规范应该是什么" |
| `doc/AUTOSAR 学习文档/` | **概念对齐与索引**：分层/PDU/RTE/配置三态/DBC 的角色 | 不当作条款依据；条款一律回 SWS |
| XMen 源码 | **行为参照与规模标尺**：同模块怎么组织、补哪些缺口 | LGPL 红线：不复制代码；结构参考在提交说明注明来源 |

冲突时的裁决顺序：**SWS > 台架证据 > XMen 行为**。SWS 未定义、XMen 有而我们需要的行为，按"登记偏差 + 台架验证"处理。

## 2 现状盘点（只写事实）

### 2.1 实现归属与规模

| 层 | 文件 | 行数 | 归属 | 配置 |
|---|---|---|---|---|
| Can 驱动 | `Can.c` / `CanAc.c` / `CanAcDbg.c` | 323 / 725 / 219 | **自研** | `Can_Cfg.c` 整文件生成 |
| CanTrcv | `CanTrcv.c` | 117 | **自研** | `CanTrcv_Cfg.c/h` 整文件生成 |
| CanIf | `CanIf.c` + `CanIf_Trcv.c` | 619 + 38 | **自研** | `CanIf_Cfg.c` 生成块 + 手写壳 |
| CanTp | `CanTp.c` | 1114 | AS 上游 | `cantp.yaml` 生成（头共享 + app/boot 两份 C） |
| CanNm | `CanNm.c` | 1066 | AS 上游 | 手写 148/98 行 |
| CanSM | `CanSM.c` | 645 | AS 上游（已改 1 处） | 手写 115/38 行 |
| PduR | `PduR.c` + 4 个 shim | 357 + 130 | AS 上游 | `PduR_Cfg.c` 776 行（注入） |
| Com | `Com.c` / `Com_Cfg.c` | 1035 / **16534** | AS 上游 + AS 生成器 | `Com.json` → 生成 |
| ComM/Nm | `ComM.c` / `Nm.c` | 616 / 177 | AS 上游 | 手写 |
| Dcm（诊断） | `Dcm_Dsp.c` 等 | 19 / 165 / 376 / 2119 | AS 上游 | `Dcm_Cfg.c/h` 手写（app 618 / boot 349） |
| RTE/信号 | `rte*.c` / `bcm_sig*.c` | 243 / 196 / 117 | 项目侧 | `Board.json` → 生成 + 手写绑定 |

XMen 同模块规模（只作标尺，说明为什么"保留 AS 实现"）：

| 模块 | XMen | 我们 | 我们/XMen |
|---|---|---|---|
| CanIf | 4966 行 / 3 文件 | 657 行 | 0.13× |
| PduR | 3447 行 / 4 文件 | 357 行 | 0.10× |
| CanTp | 3851 行 / 2 文件 | 1114 行 | 0.29× |
| CanNm | 2878 行 | 1066 行 | 0.37× |
| CanSM | 4397 行 | 645 行 | 0.15× |
| Com | 14045 行 / 5 文件 | 1035 行 | 0.07× |

**判断**：整体重写 BSW 是另一个项目。我们只重写"拥有且必须拥有"的 Can/CanTrcv/CanIf；上层保留 AS 实现，但**可读性改造与配置收口照做**。

### 2.2 配置与生成链现状

| 层 | 真源 | 生成方式 | 生成物 | 入口 |
|---|---|---|---|---|
| Can | `can.yaml` | 新工具整文件渲染 | `Can_Cfg.c` | `sync_can.py`（薄桥） |
| CanTrcv | `cantrcv.yaml` | 新工具整文件渲染 | `CanTrcv_Cfg.c/h` | 无旧脚本 |
| CanIf | `canif.yaml` | 新工具：C 文件 3 个注入块 + 头文件整文件生成 | `CanIf_Cfg.c`（861 行）/ `CanIf_Cfg.h`（216 行） | `sync_canif.py`（薄桥） |
| CanTp | `cantp.yaml` | 新工具：共享头 + app/boot 两份 C | `CanTp_Cfg.h` / 两份 `CanTp_Cfg.c` | 无旧脚本 |
| CanSM | `cansm.yaml` | 新工具整文件生成 | `app/config/CanSM_Cfg.c/h` | 无旧脚本 |
| CanNm | 无（手写） | — | `app/config/CanNm_Cfg.c/h` | — |
| PduR | `PduR.json` | `sync_pdur.py` 注入 | `PduR_Cfg.c` 776 行 | `sync_pdur.py` |
| Com | `Com.json`（CAN1 网络 `use_dbc: true`，消息从 DBC 来） | AS `Com.py` 生成 | `Com_Cfg.c` 16534 行 | `config.py` 生成步（DBC 门禁） |
| RTE | `Board.json` | AS `BcmRte.py` 生成 | `rte_cfg.c` 26 行 | 生成步 |
| 信号绑定 | 无（手写） | — | `bcm_sig_cfg.c` 117 行 | — |
| Dcm | 无（手写，app/boot 各一份） | — | `Dcm_Cfg.c` app 618 行 / boot 349 行 | — |
| DBC | **缺失** | — | — | `CanIf.json`/`Com.json` 引用的 `../dbc/can1.dbc` 不在库 |

**配置目录分三处，工具必须按镜像处理**（评审核对补充）：

| 位置 | 内容 | 归属镜像 |
|---|---|---|
| `project/cvm0146_evb/config/` | Can/CanIf/CanTrcv/CanTp/PduR/Com 等共享配置 | App/AppB/Boot 共享 |
| `project/cvm0146_evb/app/config/` | Dcm/Dem/Nm/CanNm/CanSM/ComM/Adc/Pwm | App/AppB |
| `project/cvm0146_evb/boot/config/` | boot 专用 CanIf/CanTp/PduR/Dcm 路由 | Boot |

#### 2.2.1 生成链的两条硬约束（评审核对补充）

1. `config.py generate` 仍是五步旧链（`CanIf.json`/`PduR.json`/`Com.json`），由 `gen_gate.py` 做 DBC 门禁：缺 DBC 且输入变化 → `blocked`；缺 DBC 且产物漂移 → `skip` + 告警。**当前缺 DBC，旧生成/同步链整条不可用，新工具是唯一可用路径。**
2. `Com.json` 的 CAN1 网络是 `use_dbc: true`、`messages: []`。**DBC 缺失时重跑 Com 生成会把 CAN1 消息归零**——只能经 `config.py` 门禁，禁止直接调用 `Com.py`。

### 2.3 工具与验证资产

- 新配置工具：`check` / `migrate` / `compare` / `generate` / `drift`，Can、CanIf、CanTrcv 三层已试点；生成物漂移进回归。
- 旧链路：`tools/generator/`（AS 上游 40+ 个生成器）、`sync_can`/`sync_canif`/`sync_pdur`、`config.py`（M1–M22 门禁）。
- 静态回归 14 例（原旧 GUI 自检用例随 `tools/config/tool.py` 退役删除）；台架 `m2 39/39`、`m8 11/11`、`m10 22/22`、`m12 15/15`、`m14 0% 丢帧`、`m19 34/34`、`can_restart 9/9`。
- "四镜像 payload 可复现"是 P1–P5 基线（`SOURCE_DATE_EPOCH` 机制在），最近多次变更后未逐次复核。
- 边界断言 6 项（B1–B6），尚无"配置所有权"断言。

### 2.4 缺口清单（事实，不排期）

1. 配置真源 **4 份 JSON + 3 份 YAML**，没有统一的 schema 版本、单位约定与所有权表。
2. CanIf 的手写壳已清空（头文件整文件生成）；PduR/Dcm 的配置结构仍是手写，属后续阶段。
3. `PduR`/`Com` 仍依赖旧脚本与 AS 生成器，其"编号约定"（`hoh` 同号、`pathId` 两套编号、`txPduId` 连续）只写在脚本注释里。
4. RTE 与 Com 的绑定靠命名对齐（`COM_CAN1_<MSG>_RX` ↔ `PDUR_CAN1_<MSG>_RX`），没有机器断言。
5. DBC 缺失：CanIf/Com 的矩阵更新无法重生成，只能语义等价验证。
6. 旧生成器 40+ 文件仍在仓库里，哪些还用、哪些已死，没有清单。
7. 旧交互 GUI 已按 2026-12-10 决策删除（`tools/config/tool.py`）；GUI 只保留 `tools/new_config_tool/` 一套，阶段 4 前先用 CLI。
8. Dcm 配置手写且 app/boot 两份独立（app 618 行、boot 349 行），服务集与编号靠人肉对齐，无机器断言。
9. `config.py` 生成步仍包含 CanIf GEN（DBC 门禁），与新薄桥并存，所有权未声明。
10. 配置目录分三处（共享 / app / boot），工具还没有"按镜像渲染"的模型。
11. 阶段 1 的先后顺序原稿有误：PduR 路由表引用 Com 的 PDU 宏，Com 契约必须先冻结（见 §6.2 已修正）。

## 3 主要矛盾

把现象和原因分开看：

| 现象 | 直接原因 |
|---|---|
| 读一层配置要同时看 YAML、JSON、脚本、生成物 | 生成契约只在脚本注释里，没有机器可读的单一真源 |
| 改一个字段跨 3 个文件（宏、结构体、引用方） | 编号/命名约定分散在 3 个地方 |
| 生成物和手写代码混在一个文件 | 没有"生成块/手写壳"的强制边界 |
| 新人改配置怕错 | 编号基址、`hoh` 同号、`pathId` 映射这些规则没有断言保护 |

**主要矛盾：配置真源与生成契约没有统一载体。** 不是"模块实现不够规范"——驱动层已经重写干净，台架也全绿；上层实现保持 AS 原样反而风险更低。

**次要矛盾：上层实现（PduR/Com）的规模与风格。** 它们迟早要读、要改，但改它们的前提是配置先稳定。

**矛盾会转化。** 配置真源统一 + 漂移/跨层断言之后，实现重构才有稳定基线；反过来先重写 PduR/Com，等配置一变又要再改一遍——这是"改两次"的路。

本项目语境下，**可读性**具体指两句话：

> 读一层配置，只需要看"一份 YAML + 一个渲染器 + 生成的 C"；
> 读一层实现，只需要看"一个模块 + 一个 `_Cfg` 结构体 + 明确的上下层契约"。

## 4 目标架构：一条完整线路

### 4.1 数据流

```
board.yaml（板级唯一真源：引脚/波特率/时钟）
      │
      ├──> can.yaml ──────┐
      ├──> cantrcv.yaml ──┤
DBC/矩阵 ──(导入器)──> canif.yaml ──┤──> tools/new_config_tool ──> 各层 *_Cfg.c/h ──> BSW 栈
      │                cantp.yaml ──┤        （校验/渲染/漂移）
      │                cansm.yaml ──┤
      │                cannm.yaml ──┤
      └──> com.yaml ──┐ pdur.yaml ──┘
                      │
                      └──> rte.yaml（项目信号绑定）──> Rte/BcmSig 生成
```

要点：
- **DBC/矩阵是上游输入，不是代码**。它进工具后先变成评审过的人工真源 YAML，再进渲染器；不把 DBC 直接生成到 C（字段顺序/命名/默认值/业务策略都不可信）。
- **`board.yaml` 是硬件唯一真源**（引脚、时钟、波特率）；`can.yaml` 只引用，不重复定义。
- 生成物一律是"可读的 C 表 + 注释"，不是压缩过的初始化数据块。

### 4.2 分层职责与契约

| 层 | 拥有什么状态 | 配置里允许出现 | 上调用的方向 | 生成物 |
|---|---|---|---|---|
| Can | 控制器状态机、邮箱/HTH、诊断计数 | 通道号、波特率引用、邮箱 ID/掩码、HTH、中断 | → CanIf 回调 | `Can_Cfg.c` |
| CanTrcv | 收发器模式、STB 引脚 | Dio 通道宏、正常态电平 | → CanIf 回调 | `CanTrcv_Cfg.c/h` |
| CanIf | PDU 过滤/路由、TX 池、PDU 模式 | RX/TX PDU 表、`hoh`、上层回调或 shim | → PduR 回调 | `CanIf_Cfg.c/h` |
| CanTp | 分段/重组、N_As/N_Bs/N_Cr | 通道、定时、填充字节 | → PduR | `CanTp_Cfg.c/h` |
| CanNm | NM 状态机、定时 | 节点号、周期、超时 | → PduR/CanSM | `CanNm_Cfg.c/h` |
| CanSM | 网络状态机、bus-off 恢复 | 恢复时间、重复次数 | → CanIf | `CanSM_Cfg.c/h` |
| PduR | 路由路径与缓冲区 | 路由表（src/dst PDU、方向、类型） | → Com/CanTp/Dcm/CanNm | `PduR_Cfg.c/h` |
| 诊断链（Dcm/CanTp） | 会话/安全/服务、分段重组 | Dcm 路由、CanTp 通道与定时 | CanIf → CanTp → PduR → Dcm | `Dcm_Cfg.c/h` 手写（app 618 / boot 349）+ `CanTp_Cfg` |
| ComM/Nm | 网络请求、总线模式协调 | 通道映射、定时参数 | ComM ↔ CanSM、Nm ↔ CanIf | 手写/生成（阶段 2 定） |
| Com | 信号打包/解包、周期、超时 | 信号布局、PDU、周期、超时 | → RTE | `Com_Cfg.c/h` |
| RTE | 端口/信号映射、调度 | 端口 ↔ 信号、周期 | → 应用 | `Rte_Cfg` / `BcmSig_Cfg` |

**配置规则**（沿用现有边界约定，新增两条）：
1. `_Cfg` 里只出现中性类型，不出现 FlexCan/寄存器/中断号（已有）。
2. **编号只在一处定义**：`hoh` 只在 `canif.yaml` 与 `can.yaml` 的 HTH 表之间做交叉断言；`pathId` 只在 `pdur.yaml` 与上层 `_Cfg` 之间断言；`txPduId == hoh` 这类约定写成工具校验，不写成注释。
3. **业务策略不进 DBC/生成层**（学习文档 04-通信/08 的结论）：超时、默认值、报文停顿判据属于 Com 配置或应用，不塞给矩阵导入器。

**范围声明**：本方案的"完整线路"= 通信链（Can→CanIf→PduR→Com→RTE）+ 诊断链（CanIf→CanTp→PduR→Dcm）两条并行路径；E2E、SecOC、J1939Tp、CAN XL 明确不在本轮范围。

### 4.3 生成物与手写边界

| 类别 | 处理 | 保护手段 |
|---|---|---|
| 整文件生成（Can/CanTrcv/Com 等） | 头部写明真源与生成命令 | 漂移断言 `tool.py drift` |
| 注入块（CanIf/PduR） | `@generated BEGIN/END` 成对、非空 | a4 C5 + 漂移断言 |
| 手写壳 | 只留：extern 声明、控制器配置结构、自检函数 | 手写壳清单进 README；新增手写壳需在评审说明理由 |

手写壳不是"漏洞"，是"还没到该生成的时候"；它必须**显式分区**，不能和生成内容混排。

### 4.4 真源分组原则

按**所有权**分组，不按文件类型：

| 组 | 真源 | 所有者 | 变更频率 |
|---|---|---|---|
| 板级 | `board.yaml` | 硬件/平台 | 低 |
| 控制器/收发器 | `can.yaml`、`cantrcv.yaml` | 通信平台 | 低 |
| 路由 | `canif.yaml`、`pdur.yaml` | 通信平台 | 中 |
| 协议参数 | `cantp.yaml`、`cansm.yaml`、`cannm.yaml` | 通信平台 | 低 |
| 信号布局 | `com.yaml`（输入契约；当前由 `Com.json` 兼任） | 通信矩阵 | 高 |
| 项目绑定 | `rte.yaml`（信号 ↔ 端口 ↔ 调度） | 项目/应用 | 高 |

项目侧只放"车型绑定"，不放下层协议细节——这条守住，项目复用才有意义。

两条边界（评审补充）：
- `board.yaml` 仍由旧 `Board.py` 生成 `Board_Cfg.h`；新工具当前只**读**它做校验（阶段 1 增加"can.yaml 波特率 ↔ board.yaml"断言），Board 生成器迁移不在本轮。
- 工具通过 `tools.common.project.project_dir()` 取项目路径（`project.json` 决定），GUI 与生成器都不得写死项目名（B4 已约束）。

**按镜像分组**（评审核对补充）：共享配置在 `project/.../config`；App/AppB 用 `app/config`（Dcm/Dem/Nm/CanNm/CanSM/ComM/Adc/Pwm）；Boot 用 `boot/config`（CanIf/CanTp/PduR/Dcm 路由）。工具必须支持"一份真源、多个镜像变体"：App 与 AppB 共享一份，Boot 单独一份；渲染器按 image 决定输出集合，不允许把 boot 服务集渲染进 app。

## 5 系统配置工具应该长成什么样

### 5.1 定位

它不是"画界面的配置器"，而是**通信配置的单一真源与生成流水线**：
**YAML 真源 + 分层模型 + 校验器 + 渲染器 + 迁移期反向提取器；GUI 只是可替换的外壳。**

判断工具好坏的标准只有一个：**新人能不能只读 YAML 和渲染器就说出生成的 C 长什么样。**

### 5.2 形态与目录

```
tools/new_config_tool/
├── tool.py                 # 唯一 CLI 入口（check/migrate/compare/generate/drift/import-dbc）
├── model.py                # Can 层模型与校验
├── model_canif.py          # CanIf 层（含跨层 HTH 断言）
├── model_cantrcv.py        # CanTrcv 层
├── model_cantp.py          # 规划：CanTp
├── model_cansm.py          # 规划：CanSM
├── model_cannm.py          # 规划：CanNm
├── model_pdur.py           # 规划：PduR 路由表
├── model_com.py            # 规划：Com 输入契约（DBC 不到位时先做"语义等价"）
├── model_rte.py            # 规划：信号绑定
├── render_*.py             # 每层一个渲染器（与 model 一一对应）
├── *_legacy.py             # 迁移期反向提取器（只读；迁移完成即删）
└── README.md               # 每层的命令、断言、迁移状态
```

项目侧：

```
project/cvm0146_evb/
├── config/              # 共享：board/can/cantrcv/canif/cantp/cansm/cannm/pdur/com + 生成物
├── app/config/          # App/AppB：dcm/dem/nm/cannm/cansm/comm/adc/pwm + 生成物
└── boot/config/         # Boot：canif/cantp/pdur/dcm 路由 + 生成物
```

工具入口按镜像区分：`--image app|appb|boot` 决定渲染哪些层；共享层只渲染一次，镜像层分别渲染。

### 5.3 命令面

| 命令 | 作用 | 现在的状态 |
|---|---|---|
| `check` | 层内约束 + 跨层断言 | 三层已用 |
| `migrate` | 从入库配置反向提取成 YAML（迁移期） | 三层已用 |
| `compare` | YAML 与旧真源/旧生成物逐字段比对 | 三层已用 |
| `generate --write` | 渲染并落盘（注入块保持幂等） | 三层已用 |
| `drift` | 生成物必须等于"真源重渲染"结果 | Can/CanIf/CanTrcv 已进回归（CanIf 头文件整文件比对） |
| `import-dbc` | DBC → 各层 YAML 草稿（只产草稿，人工评审） | 阶段 3 |
| `schema` | 输出字段说明/单位/默认值 | 阶段 4 |

### 5.4 数据模型与校验分层

| 层 | 校验内容 | 失败表现 |
|---|---|---|
| L0 | YAML 语法、字段类型、必填项 | 解析即报错 |
| L1 | 层内约束（编号连续/唯一、ID 范围、掩码自洽、表按 canid 升序） | `check` 失败 |
| L2 | 跨层引用（`hoh` ↔ HTH、`txPduId` ↔ `pathId`、信号 ↔ PDU） | `check` 失败 |
| L3 | 生成物漂移（生成物 == 重渲染） | `drift` 失败 |
| L4 | 台架语义（m2/m8/m10/m12/m14/m19 等） | 回归失败 |

L0–L3 必须进静态回归；L4 按层挂对应台架用例。**校验放在模型里，渲染器不做兜底猜测**——这条是"可读性"在工具里的落点。

**Schema 约定（评审补充）**：
- 键名 lowerCamelCase，与 C 字段名对齐；ID/掩码用 `0x%08X` 十六进制字面量（十进制误读的代价太高）；
- 时间/计数在键名里带单位（`...Ms`/`...Ticks`），不写裸数字；
- 可选字段缺省 = 代码默认值，默认值必须写在 README，不允许渲染器隐式兜底；
- 每份 YAML 顶层加 `schema: 1` 版本号（阶段 1 引入，迁移时补）；
- 渲染格式一次定死（列对齐/注释规则），diff 只应来自数据变化。

### 5.5 GUI 只有一套（2026-12-10 决策）

- **唯一 GUI = `tools/new_config_tool/`**；旧 `tools/config/tool.py` 已删除，不再保留过渡入口。
- 阶段 4 之前先用 CLI（`tool.py check/generate/drift`），GUI 落地后只做同一套模型的编辑/校验/生成，不新开第二套逻辑。
- 定位：**YAML 的可视化编辑与校验面板**（表格编辑、下拉枚举、错误定位、生成按钮），不是自由画线图。
- 与 `kconfig_gui.py` 分家：**功能开关**（Kconfig）和**通信配置**（YAML）是两种东西，不合并。

### 5.6 工具所有权与退役

| 规则 | 内容 |
|---|---|
| 每层一个生成入口 | `sync_*.py` 只做"校验 + 转调新工具"，不实现渲染 |
| 旧脚本退役条件 | 该层 YAML 迁移完成 + 漂移断言进回归 + 一次台架复验 |
| 新增断言（B7） | "每个 `*_Cfg` 生成物只有一个生成入口"——防止新旧两套脚本同时写一个文件 |
| 旧生成器 | `tools/generator/` 保留 Com/Board/RTE 仍在用的部分；其余标"遗产"并在阶段 4 清理 |
| 旧交互 GUI | `tools/config/tool.py` 已删除（2026-12-10 决策）；GUI 统一到 `tools/new_config_tool/`，阶段 4 落地前先用 CLI |

### 5.7 反过度设计

不做：数据库、通用代码生成框架、C 类型 DSL、自动连线画布、把 YAML 变成编程语言。
够用即止：YAML + dataclass + 每层一个渲染器；规则写成断言而不是注释。

## 6 重构顺序

### 6.1 三条排序原则

1. **配置先行、实现后动。** 配置没稳定就重构实现，等于改两次。
2. **实现自下而上改。** 下层是上层的真源：Can → CanIf → PduR → CanTp/CanNm/CanSM → Com → RTE。
3. **每步可独立验证、可独立回退。** 一步一次提交；配置与实现同批提交，避免"配置新、实现旧"。

### 6.2 阶段表

| 阶段 | 目的 | 内容 | 验收门禁 | 状态 |
|---|---|---|---|---|
| **0** | 底层自研 + 配置工具试点 | Can/CanTrcv/CanIf 自研；`can/cantrcv/canif.yaml` 接管；薄桥；drift 进回归 | 构建三镜像、静态回归 14/14、drift、台架 m2/m8/m10/m12/m14/m19 | **完成** |
| **1a** | 清掉最后一个手写壳 | `CanIf_Cfg.h` 整文件生成：21 个 RX 宏（含文档）、34 个 CAN1 宏、13 个 TX 宏、池/周期/开关、自检声明；`canif.yaml` 增 `rxMacros/options/doc/note`；a4 注入清单去掉该头文件 | `canif.yaml` 单真源；drift 覆盖头文件整文件；构建 + m2/m10/m14/m19 | **完成** |
| **1b-1** | CanTp 收口 | `cantp.yaml` 生成共享头 + app/boot 两份 C（PDU 编号按镜像解析）；跨层断言 CanIf TX PDU 与 PduR 路径宏；行为开关（TX 确认/临界区） | `cantp-compare` 无损；`drift`；m3/m6/m7 UDS 台架 | **完成** |
| **1b-2** | CanSM 收口 | `cansm.yaml` 生成 `app/config/CanSM_Cfg.c/h`；两级 bus-off 参数毫秒→拍数；跨层断言控制器/收发器号 | `cansm-compare` + `drift`；m12/m2 台架 | **完成** |
| **1b-3** | CanNm 收口 | `cannm.yaml` 生成 `app/config/CanNm_Cfg.c/h`；时间参数毫秒→周期数；跨层断言 NM TX PDU | `cannm-compare` + `drift`；m9 NM 台架 | 待启动 |
| **1c** | Com 输入契约（冻结） | 保持 AS `Com.py` 为渲染后端，把 `Com.json` 字段契约写进 `com.yaml` 文档与校验；DBC 不到位则冻结现状，并记 `Com_Cfg.c` 内容哈希（机制见 §6.2.1） | 禁止无 DBC 重生成；`Com_Cfg.c` 哈希不变；信号台架 m10 复验 | 待启动 |
| **1d** | 路由层收口 | `pdur.yaml` 接管路由表，退役 `sync_pdur.py` 注入；`pathId` 与上游 PDU 宏（CanTp/CanNm/Com）交叉断言 | 路由表 compare 无损；m10/m19/诊断台架复验 | 待启动 |
| **1e** | 诊断链配置收口 | `dcm.yaml` 接管 app/boot 两份 `Dcm_Cfg.c/h`（服务/会话/安全/DID/routine/路由）；诊断路由与 1d 的 PduR 表交叉断言；CanTp 已在 1b | `Dcm_Cfg` 反向提取 compare 无损；`m3`/`m6`/`m7` UDS 台架 + Boot 刷写冒烟 | 待启动 |
| **2a** | PduR 可读性重构 | 参考 XMen（3447 行/4 文件）按 `Route/Internal/Buffer` 拆职责，补齐取消/多播缺口；API 不变 | 路由/缓冲/取消行为台架；UDS 多帧与诊断路径 | 待启动 |
| **2b** | CanTp/CanNm/CanSM 诊治 | 不重写；补文件边界注释、偏差登记、把 `_Cfg` 结构与 YAML 对齐 | 静态回归 + 对应台架 | 待启动 |
| **2c** | Com 边界整治 | **不重写 Com 实现**；把生成物与手写注释分区、配置来源统一、`Com.json` 契约文档化 | `Com_Cfg` 不被手改；信号台架 | 待启动 |
| **2d** | RTE/信号绑定 | `rte.yaml` 生成 `BcmSig_Cfg`；信号 ↔ PDU ↔ 端口机器断言 | 信号台架 + 端口映射静态断言 | 待启动 |
| **3** | DBC 接入 | DBC 解析 → `canif/com` YAML 草稿 → 人工评审 → 语义等价验证 | 草稿与现网配置逐字段等价；不自动落盘 | 待启动 |
| **4** | 工具收尾 | GUI（编辑/校验/生成）；B7 所有权断言；旧生成器清理 | B7 进回归；GUI 空转不改变文件 | 待启动 |

### 6.2.1 Com 冻结基线：为什么用生成物内容哈希

阶段 1c 的"冻结"门禁不是"再生成一遍比对"——DBC 缺失时生成器根本跑不了。做法：

- `com.yaml` 记录 `frozenSha256: <Com_Cfg.c 的 sha256>`（或独立 `config/com.lock`）；
- `drift` 计算当前文件 sha256，与记录值不一致即失败，**无论文件是否已提交**；
- 解除冻结点：DBC 到位后删掉该字段，恢复"生成器重跑 + 对照"。

不用 git hash 的原因：git 对象 id 依赖 `blob <len>\0 + 内容` 的打包方式与 SHA-1 配置，只有 git 命令能算；内容 sha256 与算法/工具无关，Python 校验器直接可算，且能覆盖"已提交但本地被手改"的场景。两者本质都是内容指纹，但后者更简单、更适合进 `drift`。

### 6.3 为什么不是反过来

先重写 PduR/Com、再收配置的路，会在三个地方付代价：

- **改两次**：配置契约一变，刚重构好的实现要跟着改；
- **基线不稳**：没有漂移断言和跨层断言，重构期间的"回归全绿"不能证明行为没变；
- **无法回退**：没有"配置真源 ↔ 生成物"的对应关系，回退只能整批 revert。

## 7 可读性优先的具体规则

| 规则 | 反例（现状里的痛） | 检查手段 |
|---|---|---|
| 一层一真源、一渲染器、一生成物 | 同一字段在 JSON、脚本常量、手写宏三处 | `drift` + 所有权断言 |
| 手写壳最小化并显式分区 | `CanIf_Cfg.c` 里 shim 与生成表混排 | 生成块 marker + 评审清单 |
| 文件职责单一（超过 ~800 行先拆职责） | `Com_Cfg.c` 16534 行不可读 | 生成物不按行数论；手写实现按职责拆 |
| 命名/注释/风格统一 | 自研与 AS 文件风格混杂 | `like-as-c-style` 评审 |
| 生成物头写"真源 + 命令" | 看到 C 不知道从哪改 | 文件头模板 |
| 编号约定写成断言 | `hoh` 同号、`pathId` 两套编号只在注释里 | L2 跨层校验 |
| 配置里不出现平台细节 | 配置里出现寄存器/中断号 | 边界 lint（B1–B6 扩展） |
| 一步一提交，配置与实现同批 | 配置先提交、实现后跟，中间态不可用 | 提交说明模板 |
| 生成器只走门禁入口 | 缺 DBC 直跑 `Com.py`，CAN1 消息会归零 | 入口收敛到 `config.py`/新工具；文档警告 |

**PR 自查（新增 6 条）**：
1. 改的是真源还是生成物？生成物被手改了吗？
2. 新的编号/命名约定写进断言了吗，还是只写在注释里？
3. 手写壳有没有变大？能不能靠模型表达？
4. `drift` 和静态回归过了吗？
5. 对应台架用例跑了吗，结果贴了吗？
6. 这个改动让"读代码要读几个文件"变少了吗？

## 8 验收矩阵

| 层/对象 | 台架 | 静态/工具 |
|---|---|---|
| Can 驱动 | `m2`（基础收发）、`m12`（bus-off 恢复）、`m14`（段掩码）、`m19`（CAN1 矩阵）、`can_restart` | `drift`；新增 host UT（模拟 FlexCan）待排 |
| CanTrcv | 收发器模式切换（STB 电平） | `cantrcv-compare` + `drift` |
| CanIf | UDS 多帧、`com_retry`、`m19` 34 项 | 回调声明/实现一致性；`CanIf_Cfg.h` 整文件 `drift` |
| PduR | 路由/缓冲/取消 | 阶段 1c 新增 cross-assert |
| Com/RTE | `m10` 信号、周期、超时 | 阶段 2d 新增信号映射断言 |
| CanTp | `m3`（PduR+CanTp+Dcm 最小集）、`m6`（0x19/0x14）、`m7`（0x27/0x2E） | `cantp-compare` + `drift`（app/boot 两份） |
| 诊断链（Dcm） | 同上 | `Dcm_Cfg` compare + drift（阶段 1e） |
| 三镜像 | App / AppB / Boot 构建；Boot 刷写冒烟（`--flash`） | 构建目录与 payload 记录 |
| Com 冻结 | — | `Com_Cfg.c` 基线哈希 + 禁止无 DBC 重生成 |
| 全栈 | `regress_comm` 14 例、`drift`、薄桥幂等 | 边界 lint 6 项（B1–B6） |

## 9 风险与回滚

| 风险 | 影响 | 缓解 | 回退 |
|---|---|---|---|
| DBC 缺失 | CanIf/Com 无法从矩阵重生成 | 冻结现状；阶段 3 只产草稿、人工评审 | 保留现有 `Can.json`/`Com.json` |
| Com 16534 行生成物 | 不可手改、不可读 | 不重写实现；契约文档化；生成器输出不变 | `Com.json` + AS 生成器可回滚 |
| XMen 许可 | 法律风险 | 只读参照、不复制；结构参考在提交说明注明 | — |
| 新旧工具双写 | 生成物互相覆盖 | 每层一个入口；阶段 4 加 B7 断言 | 单入口回滚到旧脚本 |
| GUI 范围蔓延 | 工期失控 | GUI 只做 YAML 编辑/校验/生成，阶段 4 才做 | GUI 与核心解耦，可单独下线 |
| AS 上游修改边界 | CanSM 已改 1 处，后续可能更多 | 每次改 AS 文件在实施记录登记原因 | 单文件 revert |
| 编辑入口空窗 | 旧 GUI 已删，PduR/Com/Shell 暂时只能直接改 JSON | README 标明允许直接编辑的文件；门禁兜底 | 恢复旧 GUI（git revert） |
| 缺 DBC 直跑 Com 生成器 | CAN1 消息归零、配置与代码不一致 | 只保留门禁入口；阶段 1c 记基线哈希 | `git checkout Com_Cfg.c` |

## 10 明确暂缓（本轮不实施）

| 项 | 为什么暂缓 | 启动条件 |
|---|---|---|
| `comm.yaml` 合并 | 受 OEM DBC 缺失约束，只能语义等价验证 | DBC 到位且阶段 3 草稿评审通过 |
| `CanIf_Cfg.h` 宏生成 | 属阶段 1a，先于上层配置 | 阶段 1 启动 |
| Board/Port/Dio 进新工具 | 板级真源 schema 未定；先保证通信链 | 阶段 1d 完成后评估 |
| 业务过渡文件拆分（`can_test.c` 607 行等） | 属应用层，通信链稳定后再动 | 阶段 2 完成后 |
| Shell 裁剪配置（`Shell.json`） | 属构建/裁剪，与通信链无关 | 阶段 4 工具收尾时评估 |
| E2E/SecOC/J1939Tp/CAN XL | 不在本轮范围 | 有实际需求时单独立项 |
| Board 生成器迁移 | `Board.py` 仍可用，迁移收益低 | 阶段 2 之后评估 |

## 11 实施记录

| 日期 | 内容 | 状态 |
|---|---|---|
| 2026-12-09 | §8 步骤 1–3：自研 `Can.c`（状态机 + 11 API + HTH 校验 + `CAND_CHECK`）；`Can_Write` 迁回驱动；`Can.h`/`Can_Priv.h` 按自研契约重写；`Can_Cfg.c` 改指定初始化 | 完成 |
| 2026-12-09 | 上板：`m2` 39/39、`m12` 15/15、`m19` 34/34 | 完成 |
| 2026-12-09 | 既有 bug 修复：生成器标准帧掩码未左移 18 位，邮箱 7 变全收、截走 0x100/0x110 段（`m14` 失败）。修 `mask_of()` 并复用同一规则到 `can_table_check` | 完成 |
| 2026-12-09 | DET 服务号按 R25-11 对齐；补 `CAN_SET_BAUDRATE_API`/`CAN_VERSION_INFO_API` Kconfig 开关并对齐 ECUC 参数 | 完成 |
| 2026-12-09 | CanAc 重写（单文件 1549→725 行）+ 调试拆出 `CanAcDbg.c`；平台扩展头按职责拆 `CanAc.h`/`CanAc_Dbg.h`/`CanAc_Priv.h` | 完成 |
| 2026-12-09 | CanTrcv 模块落地；`CanIf_Trcv.c` 按 SWS_CANIF_00358 转调；`CanAc.c` 移除收发器实现与 STB 字段 | 完成 |
| 2026-12-09 | CanIf 重写（AS 559 → 自研 619 行）：RX 二分、TX 池、TX 超时、模式、镜像；修 TX 池条件编译 bug；补 4 回调 + 2 查询 API；驱动调用 `ControllerModeIndication` | 完成 |
| 2026-12-10 | `CanSM_ControllerModeIndication` 补齐（校验 + 记录模式，不驱动状态机）；Boot 侧补桩 | 完成 |
| 2026-12-09 | 新配置工具第一纵切：`can.yaml` → `Can_Cfg.c`；`sync_can` 改薄桥；数据级比对 31 邮箱 + 13 HTH 一致 | 完成 |
| 2026-12-09 | 第二纵切：`canif.yaml` 接管 CanIf（CAN1 34 RX + 13 TX）；因 `can1.dbc` 不在库，从入库配置反向提取；`sync_canif` 改薄桥 | 完成 |
| 2026-12-10 | 第三纵切：`cantrcv.yaml` → `CanTrcv_Cfg.c/h` 整文件生成；跨层断言（通道数、Dio 宏） | 完成 |
| 2026-12-10 | CAN0 21 条 RX 与 6 个 PduR shim 迁入 `canif.yaml`；`CanIf_Cfg.c` 只剩 extern/配置结构/自检函数手写 | 完成 |
| 2026-12-10 | `drift` 漂移断言接入回归（15 例），反向验证手改生成物会报红 | 完成 |
| 待办 | Dem 接线（`ControllerErrorStatePassive` / `ErrorNotification` 事件消费者） | 未开始 |
| 2026-12-10 | 阶段 1a：`CanIf_Cfg.h` 整文件生成（编号宏含文档、池/周期/开关、自检声明）；迁移器提取宏文档与编译期参数；a4 注入清单去掉该头文件 | 完成，构建 + m2/m10/m14/m19 通过 |
| 2026-12-10 | 阶段 1b-1：`cantp.yaml` 生成共享 `CanTp_Cfg.h` + app/boot 两份 `CanTp_Cfg.c`（PDU 编号按镜像解析）；跨层断言 CanIf TX PDU / PduR 路径宏；时间参数毫秒→周期数 | 完成，构建 + m3 18/18、m6 23/23、m7 16/16 |
| 2026-12-10 | 阶段 1b-2：`cansm.yaml` 生成 `app/config/CanSM_Cfg.c/h`（两级 bus-off 参数、模式请求重发）；跨层断言 ControllerId/TransceiverId | 完成，构建 + m12 15/15、m2 39/39 |
| 2026-12-10 | GUI 收敛：删除 `tools/config/tool.py`；回归去掉旧 GUI 自检用例（15→14）；文档统一指向 `tools/new_config_tool/` | 完成 |
| 2026-12-10 | 用户决策：GUI 单一入口；Com 冻结用生成物 sha256；诊断链纳入阶段 1（新增 1e） | 完成（文档） |

## 12 本次自评审记录（2026-12-10）

| # | 发现 | 性质 | 处置 |
|---|---|---|---|
| 1 | 阶段 1 把 PduR 排在 Com 之前，但路由表引用 Com 的 PDU 宏 | 顺序错误 | 已调换为：1c Com 契约冻结 → 1d PduR 路由 |
| 2 | 旧交互 GUI 仍编辑已迁移的 `Can.json`/`CanIf.json` | 双真源风险 | §2.4 登记；§5.6 定退役路径；阶段 1 收回编辑入口 |
| 3 | 缺 DBC 时旧生成链整条不可用；直跑 `Com.py` 会把 CAN1 消息归零 | 事实遗漏 | §2.2.1 写明门禁与禁止项；阶段 1c 记基线哈希 |
| 4 | `config.py` 仍含 CanIf GEN 步骤，与新薄桥并存 | 所有权未声明 | §2.4 #8 登记；阶段 1 一并清理 |
| 5 | 原稿只写通信链，诊断链（Dcm/CanTp）未纳入 | 范围遗漏 | §4.2 增补诊断链与 ComM/Nm；§4.2 加范围声明 |
| 6 | 缺 YAML schema 约定（单位/十六进制/默认值/版本） | 设计缺口 | §5.4 增补 Schema 约定 |
| 7 | "四镜像 payload 可复现"最近未复核 | 声明过期 | §2.3 收敛为 P1–P5 基线 + 未逐次复核 |
| 8 | 缺 Board/多项目边界与三镜像验收 | 边界遗漏 | §4.4、§8 补 Board 只读边界与三镜像 gate |

> 结论：主要矛盾与阶段顺序的判断不变；以上为事实校正与边界补全，不影响阶段 0 的已完成结论。

### 12.1 评审后的决策（2026-12-10）

| # | 决策 | 落点 |
|---|---|---|
| 1 | GUI 只保留一套：`tools/new_config_tool/` 为准；旧 `tools/config/tool.py` 直接舍弃 | §5.5/§5.6；本轮已删除 |
| 2 | Com 冻结用"生成物内容哈希（sha256）"进 drift，不用 git hash | §6.2.1 设计；阶段 1c 实现 |
| 3 | 诊断链纳入本轮配置收口（属于 CAN 协议栈的一部分） | §4.2；§6.2 新增 1e |

## 附录 A 三方资料对照索引

| 层 | SWS 文档 | 学习文档章节 | XMen 位置（规模） |
|---|---|---|---|
| 分层总览 | — | `02-架构/01-分层架构总览`、`08-三种接口类型` | — |
| Can 驱动 | `SWS_CANDriver` + `SWS_CANTransceiverDriver` | `04-通信/05-CanIf与CanDrv` | XMen 无 MCAL 驱动（只有 CanIf 接口参照） |
| CanIf | `SWS_CANInterface` | `04-通信/05-CanIf与CanDrv` | `BSWCode/CanIf` 4966 行 |
| CanTp | `SWS_CANTransportLayer` | `04-通信/06-CanTp传输协议` | `BSWCode/CanTp` 3851 行/2 文件 |
| CanNm/CanSM | `SWS_CANNetworkManagement`、`SWS_CANStateManager` | `04-通信/07-网络管理NM与ComM` | `BSWCode/CanNm` 2878 / `CanSM` 4397 |
| PduR | `SWS_PDURouter` | `04-通信/04-PduR路由` | `BSWCode/PduR` 3447 行/4 文件（`Route/Internal/Buffer`） |
| Com | `SWS_COM` | `04-通信/03-COM信号处理` | `BSWCode/Com` 14045 行/5 文件 |
| RTE | `SWS_RTE` | `02-架构/05-RTE运行时环境` | `RTOS/` + `Examples/` |
| DBC/矩阵 | — | `04-通信/08-通信矩阵与DBC` | 无（XMen 自带静态配置，不含矩阵工具） |
| 诊断链 | `SWS_DiagnosticCommunicationManager` + `SWS_CANTransportLayer` | `04-通信/06-CanTp传输协议` | `BSWCode/Dcm`、`BSWCode/CanTp` |
| ComM/NM | `SWS_COMManager` + `SWS_CANNetworkManagement` | `04-通信/07-网络管理NM与ComM` | `BSWCode/ComM`、`BSWCode/Nm` |
| 配置三态 | `TPS_ECUConfiguration` | `06-配置与变体/01-配置三态` | — |

## 附录 B 配置真源与生成物清单（现状 → 目标）

| 层 | 现状真源 | 现状生成物 | 目标真源 | 目标生成物 |
|---|---|---|---|---|
| Can | `can.yaml` | `Can_Cfg.c` | 同左 | 同左 |
| CanTrcv | `cantrcv.yaml` | `CanTrcv_Cfg.c/h` | 同左 | 同左 |
| CanIf | `canif.yaml` | `CanIf_Cfg.c`（3 块）+ 手写壳 | 同左 | `CanIf_Cfg.c/h` 整文件 |
| CanTp | 手写 | `CanTp_Cfg.c/h` | `cantp.yaml` | 整文件 |
| CanSM | 手写 | `CanSM_Cfg.c/h` | `cansm.yaml` | 整文件 |
| CanNm | 手写 | `CanNm_Cfg.c/h` | `cannm.yaml` | 整文件 |
| PduR | `PduR.json` + 注入 | `PduR_Cfg.c/h` | `pdur.yaml` | 整文件 |
| Com | `Com.json` → AS 生成器 | `Com_Cfg.c/h` | `com.yaml`（契约）+ 冻结生成器 | 生成器输出不变 |
| RTE/信号 | `Board.json` + 手写 | `rte_cfg.c` / `bcm_sig_cfg.c` | `rte.yaml` | 整文件 |
