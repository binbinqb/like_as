# CAN 协议栈规范符合性与重构方案（许可自主化 + 全栈自研）

> 2026-12-10（第二版：目标升级）｜ 基线 `main` @ `a8420d4` ｜ 状态：**P0–P5 全部完成**（AS 账本 141→0；四镜像可复现；全量台架通过）
>
> **第一目标：许可自主化。** 上游 AS 是 GPLv3 + 商业双许可；本仓库要把 AS 派生代码
> 全部替换为自有实现，最终不再承担 AS 的开源义务。
> **第二目标：可读性、规范性、框架适配。** 自有代码按 `like-as-c-style` 重写，
> 每一层只读"一份 YAML + 一个渲染器 + 生成的 C"。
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
> 行为参照：[开源小满 XMen](https://atomgit.com/easyxmen/XMen)（**LGPL-2.1**，只读参照，禁止复制/派生）
>
> @note 本文件是"活文档"：目标、顺序、清单变化时同步更新。

---

## 0 一句话结论

1. **第一目标变了：许可自主化。** 不再"保留 AS 实现、只重写 CAN 层"——所有 AS 派生代码
   （实现 + 生成器脚本）都要替换为自有代码，最终仓库不承担 AS 的 GPLv3 义务。
2. **现状量级：** P1a 替换 PduR 后，AS 派生文件剩 **122 个（src 71 + 生成器 51）**；
   根 `LICENSE`（MIT）已落；PduR 已全自有实现。
3. **策略是"先删、再换、最后清账"：** 先删掉没进构建图的 AS 模块（零风险、去大头），
   再按调用链自下而上重写在用模块，最后用自有配置工具替换 AS 生成器。
4. **配置真源先行仍然成立**：配置工具已接管 Can/CanIf/CanTrcv/CanTp/CanSM，
   它既是当前 AS 实现的输入，也是未来自有实现的输入——先把"数据和代码形态"分开，
   重写时只换实现、不动配置。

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

冲突时的裁决顺序：**SWS > 台架证据 > XMen 行为**。

### 1.1 许可边界（2026-12-10 新增，优先级最高）

| 资料 | 许可/性质 | 允许 | 禁止 |
|---|---|---|---|
| 上游 AS 代码与生成器 | GPLv3 + 商业双许可 | 仅作"待删除对象"研究 | **新增依赖、复制、改写后继续使用** |
| XMen | LGPL-2.1 | 行为对照（跑通/输出/时序） | 复制或逐行改写代码；把其文件结构照搬进仓库 |
| AUTOSAR SWS/RS | 规范文本 | 按条款独立实现 | 直接把规范示例代码贴入仓库 |
| `doc/AUTOSAR 学习文档/` | 本项目整理 | 概念索引、评审依据 | 作为条款依据（条款回 SWS） |
| 自有代码 | 本项目所有 | 任意修改 | 在文件头冒充上游版权 |

**原则：规范说"做什么"，台架证明"做对了"，代码由我们自己写。** 每个替换提交在
commit message 里注明参照的 SWS 条款与台架用例；不写"参考 XMen 实现"这类无法自证的描述。

SWS 未定义、XMen 有而我们需要的行为，按"登记偏差 + 台架验证"处理。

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

XMen 同模块规模（只作量级标尺：自研替换后代码量大概在什么范围）：

| 模块 | XMen | 我们 | 我们/XMen |
|---|---|---|---|
| CanIf | 4966 行 / 3 文件 | 657 行 | 0.13× |
| PduR | 3447 行 / 4 文件 | 357 行 | 0.10× |
| CanTp | 3851 行 / 2 文件 | 1114 行 | 0.29× |
| CanNm | 2878 行 | 1066 行 | 0.37× |
| CanSM | 4397 行 | 645 行 | 0.15× |
| Com | 14045 行 / 5 文件 | 1035 行 | 0.07× |

**判断**：整体重写 BSW 是很大的工程量，但许可目标要求全部自有，不能不写。
因此按 §6 分阶段替换：先删未使用模块止血，再按调用链在用的模块逐个替换；
顺序看"链路依赖 + 台架完备度"，不按代码行数。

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

### 2.5 许可盘点（2026-12-10）

**结论：仓库当前是 GPL 派生代码与自有代码混存，必须先止血再替换。**

| 类别 | 事实 | 影响 |
|---|---|---|
| 根许可 | **已落 MIT `LICENSE` + `THIRD_PARTY_NOTICES.md`**（2026-12-10）；README 同步过渡期声明 | 自有代码许可清晰；AS 派生文件单独登记 |
| AS 派生实现 | P1a 后剩 **122 个**（src 71 + 生成器 51；清单 `tools/checks/as_legacy_allowlist.txt`）；P0 删 44 个未使用文件，P1a 替换 PduR 17 个文件 | 剩余集中在通信上层/诊断/系统基础；`license_check.py` 已看住"不许新增" |
| AS 生成器 | `tools/generator/` 49 个脚本中 42 个带 AS 头（含 `asar.py`） | 构建/配置链路同样受 GPL 约束 |
| 自有实现 | Can、CanTrcv、CanIf、平台层、应用、Shell、memory/vendor、Adc/Pwm、FlashLoader | 已是自有代码，继续按规范维护 |

**在用的 AS 模块（App/Boot 构建图内，需逐个替换）：**

| 模块 | 文件/行数（约） | 用在 | 替换优先级 |
|---|---|---|---|
| ~~PduR~~ | ~~17 / 1103~~ | App、Boot | **已替换（P1a-1）**：自研 5 个 .c + 6 个头，共约 520 行 |
| CanTp | 3 / 1428 | App、Boot | P1 |
| CanSM | 4 / 949 | App | P1 |
| CanNm | 3 / 1389 | App | P1 |
| ComM | 3 / 919 | App | P1 |
| Nm | 3 / 331 | App | P1 |
| Com | 3 / 1509（+ 16534 行生成物） | App | P1（最大，最后） |
| Dcm | 0 / 0（6 文件已自研替换） | App、Boot | P2 完成 |
| Dem | 0 / 0（Dem.c 本为自有；Dem.h 已自研） | App | P2 完成 |
| NvM | 3 / 739 | App、Boot | P3 |
| EcuM | 4 / 333 | App | P3 |
| Det / Std_Timer | 2 / 205、2 / 287 | App | P3 |
| Dio / Port | 3 / 142、3 / 149 | App、Boot | P3（平台已有实现，需确认 API 头来源） |
| ara / crc / mempool / stdbit / factory | 21 / 3939 等 | 待编译图确认 | P3（能删则删） |

**P0 已删除（2026-12-10，未进构建图，零功能风险）：**
CanTSyn、DoIP、E2E、J1939Tp、LinIf、Sd、SecOC、SoAd、SomeIp/SomeIpXf、TLS、TcpIp、
Xcp、Csm、factory、Eep、Fls、Lin(Slave)、Mcu、RoD、Os、Rte、StbM、trace、ara（共 44 个文件）。

**暂留待随实现替换删除：** LinTp/OsekNm/UdpNm（被 AS 的 Nm/PduR 代码 include）、
Mirror（CanIf 条件编译）、BswM/topic/Ea/Fee/MemIf（被在用的 AS 模块 include）。

**已决策（2026-12-10）：** 自有代码用 **MIT**，仓库**公开**；AS 派生文件过渡期仍按 GPLv3 登记，替换后删除。

## 3 主要矛盾

目标升级后，矛盾的主次变了：

| 层面 | 之前的判断 | 2026-12-10 修订 |
|---|---|---|
| 主要矛盾 | 配置真源与生成契约没有统一载体 | **许可自主化：在用 AS 代码必须全部换成自有实现** |
| 次要矛盾 | 上层实现规模与风格 | 可读性/规范性/框架适配（自有化的质量要求） |
| 方法不变 | 先收配置、再改实现、自下而上 | 仍然成立：配置是我们的，实现要换 |

**为什么"先删再换"是对的：**
- 未链接的 AS 模块占比很大（通信里十多个协议族），删除是**零功能风险**的止血，
  先把暴露面从 134 个文件砍到"在用的十几个模块"；
- 在用模块按调用链自下而上替换，每换一层都跑对应台架，**替换期不搞双实现共存**——
  旧实现只有在"新实现通过台架"那一刻才删，避免两个实现互相干扰；
- 配置工具已经证明"数据与代码形态分离"可行，重写实现时配置不用重做第二遍。

**可读性的位置：** 它不再是第一目标，但决定了"替换完之后能不能长期维护"。
所以自有实现必须满足：一层一个模块、一个 `_Cfg`、一套 Doxygen 契约、
超过 ~800 行先拆职责、生成物必须能被 `drift` 复现。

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

**实现归属（2026-12-10 目标）**：Can/CanTrcv/CanIf 与平台层已是自有实现；
PduR、CanTp、CanSM、CanNm、ComM、Nm、Com、Dcm、Dem、NvM、EcuM、Det、Std_Timer、
Dio/Port（API）及 AS 生成器全部列入替换清单，顺序见 §6.2。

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
- `board.yaml` 仍由 AS `Board.py` 生成 `Board_Cfg.h`（**这也是 AS 派生生成器**）；
  最终要由自有工具替换，排在 P4；过渡期新工具只**读**它做校验（阶段 1 增加"can.yaml 波特率 ↔ board.yaml"断言）。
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
| 旧生成器 | `tools/generator/`（42/49 脚本带 AS 头）是 AS 许可的一部分；P4 用 `new_config_tool` 替换后整目录删除 |
| 旧交互 GUI | `tools/config/tool.py` 已删除（2026-12-10 决策）；GUI 统一到 `tools/new_config_tool/`，阶段 4 落地前先用 CLI |

### 5.7 反过度设计

不做：数据库、通用代码生成框架、C 类型 DSL、自动连线画布、把 YAML 变成编程语言。
够用即止：YAML + dataclass + 每层一个渲染器；规则写成断言而不是注释。

## 6 重构顺序（许可自主化版）

### 6.1 四条原则

1. **先删后换。** 没进构建图的 AS 模块先删（零功能风险、去掉大部分暴露面），
   在用的模块再逐个替换。
2. **替换不共存。** 新实现通过台架的那一提交里删掉旧实现/旧生成器；
   不允许"旧代码留着做备份"——留着就等于继续承担许可义务。
3. **自下而上。** 下层是上层真源：Can → CanIf → PduR → CanTp → Com → Dcm；
   每层替换完跑对应台架，再动上一层。
4. **配置与替换同批。** 已完成配置的层（Can/CanIf/CanTrcv/CanTp/CanSM）保持不动，
   重写实现只换实现、不动 YAML 与生成物；尚未做配置的层（CanNm/PduR/Com/Dcm）
   把"配置真源 + 自有实现"放在同一阶段做，避免先写配置再换实现、改两次。

### 6.2 阶段表

| 阶段 | 目标 | 内容 | 门禁 |
|---|---|---|---|
| **P0** | 许可止血（无功能改动） | ✅ MIT `LICENSE` + `THIRD_PARTY_NOTICES.md` + README 过渡期声明；✅ `license_check.py`（141 个 AS 文件账本，禁止新增）；✅ 删除 44 个未使用模块文件 + ara 残留；构建/回归/台架不变 | **完成**（三镜像、回归 15/15、m2/m14 通过） |
| **P1a-1** | PduR 实现自研 | 自研路由引擎（PduR.c 191 行）+ 4 个适配入口 + 6 个头；配置表沿用现有 `PduR_Cfg.c/h`（未改结构）；删除 17 个 AS 文件 | **完成**：m2 39/39、m3 18/18、m6/m7 通过、m10 22/22、m19 34/34 |
| **P1a-2** | PduR 配置生成 | `pduR.yaml` 接管 50 条路由（手工 8 + 矩阵 42），生成 `PduR_Cfg.c/h`；`sync_pdur` 改薄桥；`config.py`/a4 移除 PduR.json 生成与注入 | **完成**：compare/drift/pdu_route 8 项、回归 15/15、台架全过 |
| **P1b** | CanTp 自研 | 自写 ISO-TP：SF/FF/CF/FC、N_As/N_Bs/N_Cr、STmin/BS/WFTmax、TX 确认驱动；替换 3 文件/1428 行 | **完成**：m3 18/18、m6 23/23、m7 16/16，构建通过 |
| **P1c-1** | CanSM 自研 | 自写状态机（NOCOM/PRE_FULLCOM/FULLCOM/SILENTCOM/BOR），同步步骤在一次调用内顺序推进；bus-off 两级退避；替换 4 文件 | **完成**：m9 26/26、m2 39/39、m12 15/15 |
| **P1c-2** | CanNm 自研 | 自写 NM 状态机（BusSleep/RepeatMessage/NormalOperation/ReadySleep/PrepareBusSleep）+ 定时器 + CBV/NID/主动唤醒位/重复报文请求位 | **完成**：m9 26/26、m2 39/39、m12 15/15 |
| **P1c-3** | ComM + Nm 自研 | ComM 5 状态通道机（用户请求汇总、NM 标志仲裁、BusSM 查询）；Nm 按总线类型分发 + 上报 ComM | **完成**：m2 39/39、m9 26/26、m12 15/15 |
| **P1d** | Com 自研（最大） | 自写 Com 运行期（收发/打包/超时/通知）；同时把 AS Com 生成器换成 `com.yaml` → 自有渲染器；替换 1509 + 16534 行 | m10、m19、回归全量 |
| **P2a** | Dcm 自研 | 按 `Dsl`（会话/安全）、`Dsd`（分发）、`Dsp`（服务）重写；保留 App/Boot 现有 UDS 服务集；配置契约冻结（P4 再对齐 SWS ECUC 容器） | **完成**：m3 18/18、m6 23/23、m7 16/16；Boot UDS 刷写 7 阶段通过 |
| **P2b** | Dem 接口头自研 | 简化 Dem 实现已存在；本次自研 `Dem.h`（API 兼容），并清理 8 个无引用 AS 头 | **完成**：构建 + m6 23/23；AS 账本 106→91 |
| **P3** | 系统基础自研 | 公共类型头、Det、Std_Timer、Dio/Port、EcuM、NvM/MemIf（vendor 引擎保留）、Crc/mempool | **完成**：三镜像 + 回归 15/15；m2/m3/m4/m5/m6/m7/m11/m12 全过；账本 91→57 |
| **P3.5** | Com 自研 | Com.c/Com_Priv.h/Com.h 重写（配置 ABI 冻结）；删除 shell.h/Std_Bit | **完成**：m10 22/22、m23 24/24、a9 18/18、can_tx_all 12/12、com_retry 5/5、m9/m2；账本 57→51 |
| **P4** | 生成器替换 | `new_config_tool` 接管 Com 生成 + Board/Shell 构建期生成；校验器/门禁切换；删除 `tools/generator/` | **完成**：drift 16/16、a4 6/6、gen_gate 15/15、三镜像；账本 51→0 |
| **P5** | 清账 | 0 AS 头；许可审计进回归；第三方声明完整；四镜像可复现 | **完成**：账本 0、license 3/3、四镜像 payload 两轮一致、全量台架通过 |

### 6.3 每层替换的固定动作

1. 写自有头（契约 + Doxygen）与实现，文件头用本项目版权；
2. 用现有配置直接编译（配置不动，验证接口兼容）；
3. 跑该层台架 + 上游链路台架（如替换 PduR 要跑诊断链和 Com）；
4. **同一提交删除旧文件**，并在 commit message 写"参照 SWS 条款 + 台架用例"；
5. 更新本文件的实施记录与许可清单。

### 6.4 为什么不是"一次性全删重写"

- 一次全删会让构建/台架同时失效，问题不可二分定位；
- 分层替换的每一步都有可回退点（`git revert` 单层），许可暴露面逐步下降；
- Com/Dcm 是几千行量级，需要独立的实现周期，不能和驱动层混在一批。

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
| PduR | m2/m3/m6/m7/m10/m19 全过（自研路由引擎） | 配置生成 `pduR.yaml` + drift（P1a-2） |
| Com/RTE | `m10` 信号、周期、超时 | 阶段 2d 新增信号映射断言 |
| CanTp | `m3`（PduR+CanTp+Dcm 最小集）、`m6`（0x19/0x14）、`m7`（0x27/0x2E） | `cantp-compare` + `drift`（app/boot 两份） |
| 诊断链（Dcm） | 同上 | `Dcm_Cfg` compare + drift（阶段 1e） |
| 三镜像 | App / AppB / Boot 构建；Boot 刷写冒烟（`--flash`） | 构建目录与 payload 记录 |
| Com 冻结 | — | `Com_Cfg.c` 基线哈希 + 禁止无 DBC 重生成 |
| 全栈 | `regress_comm` 14 例、`drift`、薄桥幂等 | 边界 lint 6 项（B1–B6） |
| 许可（P0 起） | — | `src/` 下无新增 AS 版权头；许可审计脚本通过；第三方声明完整 |
| 链路替换（P1/P2） | 每层替换后跑该层 + 上游链路台架（见 §6.2） | 旧文件已删除；新实现文件头为本项目版权 |

## 9 风险与回滚

| 风险 | 影响 | 缓解 | 回退 |
|---|---|---|---|
| DBC 缺失 | CanIf/Com 无法从矩阵重生成 | 冻结现状；阶段 3 只产草稿、人工评审 | 保留现有 `Can.json`/`Com.json` |
| Com 16534 行生成物 | 不可手改、不可读 | P1d 自研替换（运行期 + 生成器）；替换前冻结并记内容哈希 | `git checkout Com_Cfg.c` + 旧生成器（替换前） |
| XMen 许可 | 法律风险 | 只读参照、不复制；结构参考在提交说明注明 | — |
| 新旧工具双写 | 生成物互相覆盖 | 每层一个入口；阶段 4 加 B7 断言 | 单入口回滚到旧脚本 |
| GUI 范围蔓延 | 工期失控 | GUI 只做 YAML 编辑/校验/生成，阶段 4 才做 | GUI 与核心解耦，可单独下线 |
| AS 上游修改边界 | CanSM 已改 1 处，后续可能更多 | 每次改 AS 文件在实施记录登记原因 | 单文件 revert |
| 编辑入口空窗 | 旧 GUI 已删，PduR/Com/Shell 暂时只能直接改 JSON | README 标明允许直接编辑的文件；门禁兜底 | 恢复旧 GUI（git revert） |
| 缺 DBC 直跑 Com 生成器 | CAN1 消息归零、配置与代码不一致 | 只保留门禁入口；阶段 1c 记基线哈希 | `git checkout Com_Cfg.c` |
| **GPL 义务** | 分发含 AS 派生代码的固件/仓库触发 GPLv3 义务 | P0 先删未用模块；在用模块逐个替换；根 LICENSE/第三方声明 | 替换前不对外分发；发现遗漏立即删除 |
| **clean-room 违规** | 复制/逐行改写 XMen 或 AS 代码，仍构成派生作品 | 只按 SWS 条款与台架行为实现；不把上游文件结构照搬；提交说明可自证 | 代码审查 + 来源声明 |
| 替换期双实现 | 旧实现未删，许可义务继续 | "替换不共存"原则；旧文件同提交删除 | 单层 revert |
| Com/Dcm 体量 | 替换周期长，期间仍带 AS 代码 | 排在链路后段；自有配置/生成器同步推进 | 分文件替换（Com 运行期 / 生成器分开） |
| 许可选择未定 | 根 LICENSE 迟迟不落，分发不完整 | P0 内先落第三方声明与过渡期说明 | 待用户决策 |

| 配置与替换脱节 | 未做配置的层先写配置、后换实现，会改两次 | 尚未配置的层（CanNm/PduR/Com/Dcm）与替换同批；已完成层（Can/CanIf/CanTrcv/CanTp/CanSM）保持 | 单层 revert |

## 10 明确暂缓（本轮不实施）

| 项 | 为什么暂缓 | 启动条件 |
|---|---|---|
| `comm.yaml` 合并 | 受 OEM DBC 缺失约束，只能语义等价验证 | DBC 到位且阶段 3 草稿评审通过 |
| `CanIf_Cfg.h` 宏生成 | 属阶段 1a，先于上层配置 | 阶段 1 启动 |
| Board/Port/Dio 进新工具 | 板级真源 schema 未定；先保证通信链 | 阶段 1d 完成后评估 |
| 业务过渡文件拆分（`can_test.c` 607 行等） | 属应用层，通信链稳定后再动 | 阶段 2 完成后 |
| Shell 裁剪配置（`Shell.json`） | 属构建/裁剪，与通信链无关 | 阶段 4 工具收尾时评估 |
| E2E/SecOC/J1939Tp/CAN XL | 不在本轮范围 | 有实际需求时单独立项 |
| AS 模块批量删除（P0 剩余部分） | 需先核对编译图，避免误删在用代码 | P0 收尾；每条删除清单进提交说明 |
| GUI（可视化编辑） | 核心是 CLI + 模型；GUI 只是外壳 | P5 之后 |
| 未使用的 AS 模块删除 | 属于 P0，但需要先核对编译图 | P0 启动即做 |
| CanNm 配置生成（原 1b-3） | 实现即将在 P1c 替换，配置与实现同批做 | P1c |
| Board/RTE 生成器替换（AS `Board.py`/`BcmRte.py`） | 属 P4，依赖通信链先稳定 | P4 |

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
| 2026-12-10 | **P3-1 公共类型头**：Std_Types/ComStack_Types/Std_Compiler/Std_Critical/Std_Debug/Std_Flag/Modules/NmStack_Types/Rte_ComM_Type/Can_GeneralTypes 重写（API/ABI 等价）；账本 91→81 | 完成，三镜像 + 回归 15/15 + m2/m3 |
| 2026-12-10 | **P3-2/P3-3 Det、Std_Timer、Dio、Port**：接口头/驱动实现重写；Dio/Port 保留平台 DioAc/PortAc 映射并补齐原缺 API；账本 81→73 | 完成，m2 39/39、led_loop |
| 2026-12-10 | **P3-4 EcuM**：4 文件重写，保留 `EcuM_Config`/三张初始化表/AL callout 与 RUN/POST_RUN 状态机；账本 73→69 | 完成，m11 18/18、m12 15/15、m2 39/39 |
| 2026-12-10 | **P3-5 NvM/MemIf 外观**：NvM.h/MemIf.h 自研，删除 Ea/Fee 无引用遗留头；vendor NvM/FEE 引擎与包装层保留；账本 69→65 | 完成，m4 23/23、m5 24/24、m6/m7 |
| 2026-12-10 | **P4 生成器替换**：Com 生成反向迁移 `com.yaml` + 新工具渲染（正文与旧产物逐字节一致）；Board/Shell 生成迁入 `boardgen`；`config.py`/a4/gen_gate/检查器切换；删除 `tools/generator` 73 文件；账本 51→0 | 完成：drift 16/16、a4 6/6、gen_gate 15/15、三镜像、m10/m23/com_retry 全过 |
| 2026-12-10 | **P5 清账与可复现**：账本清空、许可审计进回归、`--reproducible`（SOURCE_DATE_EPOCH）+ `s19_payload_hash.py` 验证四镜像两轮 payload 一致、第三方声明补全、全量台架 | 完成：静态回归 15/15、Host 10/10、四镜像 SAME、全量台架通过 |
| 2026-12-10 | **P3.5 Com 自研**：Com 三件套重写（位打包自实现、发送重试/组/超时/DCM 语义保持），删 shell.h 与 stdbit 模块；账本 57→51 | 完成，m10/m23/a9/can_tx_all/com_retry/m9/m2 全绿 |
| 2026-12-10 | **P3-6 CRC/mempool 库**：Crc.h+5 实现重写（CRC32 与 zlib 逐字节一致，含流式）、mempool 重写；账本 65→57 | 完成，三镜像、Boot/App 重刷、m4/m5 |
| 2026-12-10 | **P2 诊断链自主**：自研 Dcm 4 个 `.c` + `Dcm.h/Dcm_Priv.h`（配置契约冻结），替换 6 个 AS 文件；`Dem.h` 自研化；删除 8 个无引用 AS 头（LinTp/OsekNm/UdpNm/Mirror/BswM_ComM/Std_Topic/Crypto_GeneralTypes/Lin.h） | 完成：三镜像构建；静态回归 15/15；a4 7/7；m3 18/18、m6 23/23、m7 16/16；`uds_flash` AppB→slot B 七阶段 + CRC 校验通过；AS 账本 106→91 |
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
| 2026-12-10 | **目标升级**：上游 AS 为 GPLv3+商业双许可，决定全栈自研、移除 AS 派生代码；许可盘点了 134 个 AS 头文件、42 个 AS 生成器；方案改为"先删、再换、最后清账" | 完成（本文件第二版） |
| 2026-12-10 | **P0 执行**：MIT LICENSE + 第三方声明 + `license_check`（141 个 AS 文件账本，进回归）；删除 44 个未链接模块文件与 ara 残留；三镜像构建、回归 15/15、m2/m14 台架不变 | 完成 |
| 2026-12-10 | **P1c-3 ComM + Nm 自研**：自写 ComM 通道状态机与 Nm 分发层；ComM.h/Priv、Nm.h/Priv 重写；删除 6 个 AS 文件 | 完成，m2/m9/m12 全过 |
| 2026-12-10 | **P1c-2 CanNm 自研**：自写 5 状态机与 5 个定时器，覆盖主动/被动启动、RM 请求位、立即发送、MsgReducedTime；删除 3 个 AS 文件 | 完成，m9 26/26、m2 39/39、m12 15/15 |
| 2026-12-10 | **P1c-1 CanSM 自研**：重写状态机与 bus-off 恢复；修复两处行为差异（NO_BUS_OFF 状态漏处理 bus-off、同步步骤每拍一步导致 ComM 10ms 窗口内回退）；删除 4 个 AS 文件 | 完成，m9 26/26、m2 39/39、m12 15/15 |
| 2026-12-10 | **P1b CanTp 自研**：自写 `CanTp.c`（约 750 行）覆盖单/多帧收发、流控、STmin/BS/WFTmax、超时、驱动忙重试；公共/私有头重写；删除 3 个 AS 文件 | 完成，m3/m6/m7 全过，许可账本继续下降 |
| 2026-12-10 | **P1a-2 PduR 配置生成**：`pduR.yaml` 接管 50 条路由；渲染器固定 5 个模块 API 表；`sync_pdur` 薄桥；config.py/a4 去掉 PduR.json 生成与注入 | 完成，compare/drift 一致、pdu_route 8/8、回归 15/15、m2/m3/m10/m19 通过 |
| 2026-12-10 | **P1a-1 PduR 自研**：路由引擎重写（191 行，IF/TP 两类路由、确认往上游、DET 校验）+ 4 个适配入口 + 公共/私有头；删除 17 个 AS 文件、5 个未用适配头；配置表暂沿用既有 `PduR_Cfg.c/h` | 完成，三镜像 + m2/m3/m6/m7/m10/m19 全过；许可账本 141→122 |
| 待办 | P1a：PduR 自研（17 文件/1103 行，`pduR.yaml` 配置与实现同批） | 未开始 |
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
| 4 | **许可自主化第一**：全部 AS 派生代码与生成器都要替换为自有实现；可读性/规范性为第二目标 | §0、§2.5、§3、§6（第二版重写） |
| 5 | 自有代码用 **MIT**、仓库公开；AS 派生文件过渡期按 GPLv3 登记，替换后删除 | `LICENSE`、`THIRD_PARTY_NOTICES.md`、§13 |

## 13 许可自主化工作规则（2026-12-10）

**来源纪律**
1. 实现依据只允许：AUTOSAR SWS/RS 条款、本项目学习文档的概念、台架行为、现有自有配置；
2. XMen 只用于"跑起来行为对照"，不复制结构/命名/逐行逻辑；LGPL-2.1 的传染性不因"改写"而消失；
3. 新文件头统一 `@file/@brief + 本项目作者`，不出现 `SSAS`、`Parai Wang` 或上游版权模板。

**删除纪律**
4. 替换提交必须**同时删除**旧实现文件；不允许把旧文件改名为 `.bak` 或移入 `legacy/`；
5. 删除前用编译图确认无引用（`ninja -t targets`、链接符号、`git grep`）；
6. 未使用的 AS 模块在 P0 集中删除，一次提交可删多个目录，但要在提交说明列清单。

**验证纪律**
7. 每层替换跑"本层 + 上游链路"台架（见 §6.2），台架脚本不依赖实现内部符号；
8. P0 起把"禁止新增 AS 版权头"做进静态回归；P5 做全仓许可审计（0 处 AS 头 + LICENSE 完整）；
9. 每层替换后更新本文件 §2.5 清单与 §11 实施记录。

**待决策**
10. 分发细节：仓库公开托管地址、版本发布方式（如需要），由用户后续确定；许可已定 MIT。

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
