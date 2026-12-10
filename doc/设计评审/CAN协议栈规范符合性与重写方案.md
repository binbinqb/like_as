# CAN 协议栈规范符合性与重写方案

> 2026-12-09 ｜ 基线 `main` @ `6c21d6f` ｜ 状态：**方案已定，待实施**
> 判据：[SWS_CANDriver](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANDriver.pdf)、
> [SWS_CANInterface](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANInterface.pdf)、
> [SWS_CANTransportLayer](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANTransportLayer.pdf)、
> [SWS_CANTransceiverDriver](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANTransceiverDriver.pdf)、
> [RS_CAN](../AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_RS_CAN.pdf)
> 行为参照：[开源小满 XMen](https://atomgit.com/easyxmen/XMen)（LGPL-2.1，**只读参照，不复制代码**）

---

## 1 结论

| 范围 | 模块 | 处置 | 理由 |
|---|---|---|---|
| **重写** | Can 驱动（`Can.c` 182 行 + `CanAc.c` 974 行） | 按 SWS_CAN 子集自研 | 规范小（19 API）、平台层已自有、缺口最实、验证最容易 |
| **补齐** | CanTrcv | 新增 ~150 行子集 | 现在是 26 行空头；`CanIf_SetTrcvMode` 违反 SWS_CANIF_00358 |
| **补齐** | CanIf | 定向补 5 个回调 + TriggerTransmit + 错误计数 | 配置生成链刚稳定，重写会牵动 `sync_canif` 与 307 行注入头 |
| **保留** | CanTp / CanSM / CanNm / Com | 保持 AS 上游，登记偏差 | XMen 同模块 2.7×~13.6× 规模；台架已全绿；Com 515 KB 生成物依赖 AS 生成器 |

**前置判断**：整体重写 BSW 是另一个项目。本方案只重写"我们拥有且必须拥有"的一层。

## 2 Can 驱动矩阵（SWS_CAN，19 个 API）

| API | SWS | 我们 | XMen | 判定 |
|---|---|---|---|---|
| `Can_Init` / `Can_DeInit` | 8.3.2 / 8.3.3 | 有（`Can.c`） | 无 MCAL | 保留语义重写 |
| `Can_SetControllerMode` / `Can_GetControllerMode` | 8.3.11 / 8.3.5 | 有 | — | 重写（含错误态） |
| `Can_Write` | 8.3.3.1 `[SWS_Can_00233]` | **在 `CanAc.c`**，符合接口但不属于驱动模块 | — | 移回驱动层，平台只做 `CanAc_Transmit()` |
| `Can_SetBaudrate` | 8.3.14 | 缺 | — | 新增（参数重配需重启控制器） |
| `Can_GetControllerErrorState` | 8.3.6 | 缺 | — | 新增（bus-off/error-passive 查询） |
| `Can_GetController{Rx,Tx}ErrorCounter` | 8.3.7 / 8.3.8 | 缺 | — | 新增（诊断用） |
| `Can_Disable/EnableControllerInterrupts` | 8.3.9 / 8.3.10 | 缺 | — | 新增（临界区） |
| `Can_CheckWakeup` | 8.3.13 | 缺 | — | 桩实现（无唤醒源） |
| `Can_GetVersionInfo` | 8.3.16 | 缺 | — | 新增（模式支持声明） |
| `Can_MainFunction_{Write,Read,BusOff,Mode,Wakeup}` | 8.5.1 | 无（全中断驱动） | — | **不实现**，登记为设计选择 |
| PN / 时间戳系列（`SetCanPnFrameDataMask`、`GetIngress/EgressTimeStamp` 等 5 个） | 8.3.x | 缺 | — | 登记"不支持 PN/TS" |

**服务号与开关（复审后对齐 R25-11）**：DET 服务号按各 API 定义段取值
（`Can_Disable/EnableControllerInterrupts` 0x04/0x05、`Can_CheckWakeup` 0x0B、
`Can_SetBaudrate` 0x0F、`Can_GetController{Rx,Tx}ErrorCounter` 0x30/0x31、
`Can_GetVersionInfo` 0x07）；两个可选 API 由 Kconfig 开关控制，映射 SWS 配置参数：
`CAN_SET_BAUDRATE_API` ← ECUC_Can_00095 `CanSetBaudrateApi`、
`CAN_VERSION_INFO_API` ← ECUC_Can_00106 `CanVersionInfoApi`（均 default y，并显式写入
`app.conf`/`boot.conf`，保证 GUI 空转写回逐字节一致）。

## 3 回调矩阵（Can → CanIf）

`CanIf_Can.h` 声明 7 个回调，**7 个均已实现**；其中 4 个的上层消费者仍缺失：

| 回调 | 实现 | 转发 | 说明 |
|---|---|---|---|
| `CanIf_RxIndication` | ✅ | → RX 表回调 | 邮箱 ISR |
| `CanIf_TxConfirmation` | ✅ | → TX PDU `txConfirm` | 邮箱 ISR |
| `CanIf_ControllerBusOff` | ✅ | → CanSM | 已接通 |
| `CanIf_ControllerModeIndication` | ✅ | → CanSM（记录模式） | 驱动侧已调用，链路已闭合 |
| `CanIf_TrcvModeIndication` | ✅ | 无消费者 | 参数校验后不转发 |
| `CanIf_ControllerErrorStatePassive` | ✅ | 无 Dem | 参数校验后不转发 |
| `CanIf_ErrorNotification` | ✅ | 无 Dem | 参数校验后不转发 |

## 4 CanIf 矩阵（SWS_CANIF，44 个 API）—— 按类归并

| 类别 | 代表 API | 状态 | 判定 |
|---|---|---|---|
| 核心收发 | `Init`/`Transmit`/`RxIndication`/`TxConfirmation`/`ControllerBusOff`/`Set·GetControllerMode`/`Set·GetPduMode` | 有 | 保留 |
| 回调 | 见 §3 | 3/8 | 定向补 5 个 |
| 可选-基础 | `GetVersionInfo`/`EnableBusMirroring`/`SetDynamicTxId`/`MainFunction(_Fast)` | 有 | 保留 |
| 可选-错误 | `GetControllerErrorState`/`GetControllerTxErrorCounter`/`GetTxConfirmationState`/`DeInit` | 前两个已实现（转调 Can），其余按需 | 按需补 |
| 可选-PN/唤醒/时间戳 | `SetTrcvWakeupMode`/`CheckWakeup`/`EnableEgressTimeStamp` 等 30+ | 缺 | 登记不支持 |

## 5 CanTp 矩阵（SWS_CANTp，11 个 API）

| API | 状态 | 说明 |
|---|---|---|
| `Init`/`Transmit`/`RxIndication`/`TxConfirmation`/`GetVersionInfo`/`MainFunction` | 有 | 台架 UDS 多帧已验 |
| `Shutdown`/`CancelTransmit`/`CancelReceive`/`ChangeParameter`/`ReadParameter` | 缺 | 登记（当前无调用方） |
| 厂商扩展 | `TriggerTransmit`/`ReSend`/`MainFunction_Channel*` | 有 | 非 AUTOSAR 接口，登记 |

**偏差**：`CANTP_USE_TX_CONFIRMATION` 全仓未定义，`CanTp_TxConfirmation` 被编译掉，走轮询模式。需在支持声明里写清"CanTp 使用厂商轮询确认"。

## 6 CanTrcv 矩阵（SWS_CANTRCV，17 个 API）

现状：已落地独立模块 `src/infras/mcal/CanTrcv/`（Kconfig `MODULE_CANTRCV`、`CanTrcv.c`、公共头），
配置在 `config/CanTrcv_Cfg.c/h`（手写，后续由配置工具生成）。`CanIf_SetTrcvMode/GetTrcvMode`
由 `CanIf_Trcv.c` 转调 CanTrcv（符合 `[SWS_CANIF_00358]`），不再由平台层实现。

| 子集 | API | 状态 |
|---|---|---|
| 必备 | `Init` / `DeInit` / `SetOpMode` / `GetOpMode` / `MainFunction` / `GetVersionInfo` | 已实现（STB 引脚 + 模式状态） |
| 唤醒/PN | `SetWakeupMode`/`CheckWakeup`/`ClearTrcvWufFlag`/`GetBusWuReason` 等 | 登记不支持 |

## 7 每层配置边界（`xxx_Cfg.c/h`）

**规则**：每层只看自己的 `_Cfg`，禁止跨层包含；配置里只出现中性类型（不得出现 FlexCan/寄存器/中断号）。

| 层 | 配置文件 | 内容 | 现状 | 目标生成源 |
|---|---|---|---|---|
| Can | `config/Can_Cfg.c`（209 行，注入 3 块） | CAN0/CAN1 邮箱表、HTH 表 | `sync_can.py` 从 `Can.json` 注入 | `can.yaml` → 生成 |
| Can | `config/Can_Cfg.h`（144 行，手写） | 通道数、波特率、采样点、`hwIns2ChlMap` | 手写（波特率来自 `board.yaml`） | `can.yaml` → 生成 |
| CanIf | `config/CanIf_Cfg.c`（1013 行，注入 2 块） | Tx/Rx PDU 表、HOH 引用 | `sync_canif.py` 注入 + 手写 | `canif.yaml` → 生成 |
| CanIf | `config/CanIf_Cfg.h`（307 行，注入 1 块） | Tx/Rx PDU 枚举、HOH 同号约定 | 混合 | `canif.yaml` → 生成 |
| CanTp | `config/CanTp_Cfg.c/h`（85/98 行，手写） | 通道、N_As/N_Bs/N_Cr、填充字节 | 手写 | `cantp.yaml` → 生成 |
| CanSM | `config/CanSM_Cfg.c/h`（115/38 行，手写） | bus-off 恢复参数 | 手写 | `cansm.yaml` → 生成 |
| CanNm | `config/CanNm_Cfg.c/h`（148/98 行，手写） | NM 定时参数 | 手写 | `cannm.yaml` → 生成（低优先） |
| Com | `config/Com_Cfg.c/h`（17009/713 行，整文件生成） | 信号/PDU 布局 | AS 生成器 | DBC → `Com.json` → 生成（保持） |

**迁移顺序**：Can 层（本次重写顺带）→ CanIf → CanTp/CanSM → CanNm。Com 保持 DBC 驱动。

## 8 重写顺序（从 `Can.c` 开始）

| 步 | 内容 | 产物 | 验收 |
|---|---|---|---|
| 1 | `Can_Cfg.h` 重设计：纯数据、无 `#ifdef`、字段与生成器对齐 | `Can_Cfg.h` 新 schema | 头文件可被新驱动独立编译 |
| 2 | `CanAc.c` 适配：邮箱翻译、ISR、bus-off 现场（保留现有能力） | `CanAc.c` 改接口 | 邮箱收发台架 |
| 3 | `Can.c` 重写：状态机 + 19 API 子集 + HTH 管理 + DET + `ControllerModeIndication` | 新驱动 | `m2/m12/m14/m19` 全绿 |
| 4 | CanTrcv 补齐 + `CanIf_SetTrcvMode` 迁移 | `CanTrcv.c` | 收发器模式用例 |
| 5 | CanIf 补 5 个回调 + `TriggerTransmit` | `CanIf.c` | 回调覆盖率 + 台架 |
| 6 | 配置生成接管：`can.yaml` → `Can_Cfg.c/h` | `sync_can` 扩展 | 生成物与手写版逐字段等价 |

## 8.1 实施记录

| 日期 | 内容 | 状态 |
|---|---|---|
| 2026-12-09 | §8 步骤 1–3：自研 `Can.c` 落地（状态机 + 11 个 API + HTH 校验 + `CAND_CHECK` 校验宏）；`Can_Write` 从 `CanAc.c` 迁回驱动，平台只留 `CanAc_Transmit` / 错误计数 / 中断掩码 / 波特率桩；`Can.h`、`Can_Priv.h` 按自研契约重写；`Can_Cfg.c` 改指定初始化 | 完成 |
| 2026-12-09 | 上板回归：`m2` 39/39、`m12` 15/15、`m19` 34/34 通过 | 完成 |
| 2026-12-09 | **既有 bug 修复**：`tools/generator/Can.py` 生成标准帧邮箱时掩码未左移 18 位，`0x7F8` 落在 ID 域外，邮箱 7 变成全收、截走 0x100/0x110 段（`m14` 轮 1 失败）。重写前固件同样复现，与本次重写无关。修法：`mask_of()` 对标准帧掩码 `(mask & 0x7FF) << 18`；`can_table_check` 复用同一规则。`m14` 修复后通过（0% 丢帧） | 完成 |
| 2026-12-09 | 复审修正：DET 服务号按 R25-11 对齐（原来 5 个 API 取值错误）；补 Kconfig 开关 `CAN_SET_BAUDRATE_API` / `CAN_VERSION_INFO_API` 并按 ECUC 参数映射；`app.conf`/`boot.conf` 显式写入；修 `CanAc.c` 过期注释（CanSM 实际已启用） | 完成，上板 m2/m14 复验通过 |
| 2026-12-09 | CanAc 重写（单文件）：`CanAc.c` 1549→785 行，按"对象/时钟 → 配置翻译 → 生命周期 → 发送 → 中断 → 查询 → 计数 → 收发器"重排，长函数拆成小 helper（ConfigureFirst/Restart/EnableMailboxIrqs/EnableNvic/StopController），历史证据压缩为文件头四条硬约束；调试仍单独 `CanAcDbg.c`（219 行，Kconfig 可选）；头文件 `CanAc.h`（功能）/`CanAc_Dbg.h`（调试）/`CanAc_Local.h`（内部访问器） | 完成，上板 m2/m14/m19 复验通过 |
| 2026-12-09 | CanAc 拆分：`CanAc.c`（1549→1186 行）只留配置翻译/启动/发送/ISR/bus-off 查询；调试（快照/探针/状态，219 行）移到 `CanAcDbg.c`，由 Kconfig `CANAC_DEBUG_SUPPORT` 控制编译（默认 y，关闭后文件为空、调用点同宏保护）；平台扩展头按职责拆为 `CanAc.h`（功能：bus-off 统计/实时状态/清零）与 `CanAc_Dbg.h`（调试）；内部访问器收在 `CanAc_Local.h` | 完成，上板 m2/m14 复验通过 |
| 2026-12-09 | §8 步骤 4：CanTrcv 模块落地（`MODULE_CANTRCV` + `CanTrcv.c` + `config/CanTrcv_Cfg.c/h`），`CanIf_Trcv.c` 按 SWS_CANIF_00358 转调；`CanAc.c` 移除收发器实现与 STB 字段（952→约 880 行），Can 通道配置不再含引脚 | 完成，上板 m2（trcv sleep）/m14/m19 复验通过 |
| 2026-12-09 | §8 步骤 5：CanIf 重写（AS 559 行 → 自研实现）：RX 二分查找 + 主机兜底、TX 池、TX 超时、PDU/控制器模式、镜像、版本；修复 TX 池条件编译写错成 RX 池的既有 bug；补齐 4 个回调与 2 个查询 API（转调 Can）；Can 驱动在模式迁移成功后调用 `CanIf_ControllerModeIndication` | 完成，上板 m2/m10/m12/m14/m19 通过 |
| 2026-12-10 | 补 `CanSM_ControllerModeIndication`（SWS_CanSM_00396-00398）：校验控制器号、记录最近模式，不驱动状态机（本移植为同步迁移）；CanIf 回调转发接通；Boot 侧补桩（boot 编译 CanIf 时带 USE_CANSM 但不链 CanSM） | 完成，上板 m2/m12/can_restart 通过 |
| 待办 | Dem 接线（`ControllerErrorStatePassive` / `ErrorNotification` 事件消费者） | 未开始 |
| 待办 | 强制回调 `CanIf_ControllerModeIndication` 暂未调用：CanIf 侧只有声明没有实现，调用会链接失败；属步驟 5 范围 | 未开始 |

## 9 验收矩阵

| 层 | 台架 | 静态/host |
|---|---|---|
| Can 驱动 | `m2`（基础收发）、`m12`（总线关闭/恢复）、`m14`（段掩码邮箱）、`m19`（CAN1 矩阵）、`can_tx_all_check` | 新增 host UT：模拟 FlexCanDrv，覆盖状态机与 HTH 忙 |
| CanTrcv | 收发器模式切换（STB 引脚电平） | host UT：模式映射 |
| CanIf | UDS 多帧、`com_retry` | 回调声明/实现一致性断言 |
| 全栈 | `regress_comm` 14 例、四镜像 payload | 边界 lint 6 项 |

## 10 风险与回滚

| 风险 | 缓解 |
|---|---|
| 配置生成链耦合（`sync_canif`/`CanIf_Cfg` 307 行注入头） | CanIf 只补齐不改布局；Can 层配置迁移与驱动重写同批提交 |
| CanTp 时序回归 | CanTp 不动；UDS 多帧用例作为回归闸门 |
| 驱动重写引入偶发丢帧 | 邮箱/中断路径保持现有实现逻辑，只重构接口；逐步骤台架 |
| XMen 许可 | 只读参照；代码不复制，结构参考需在提交说明里注明 |

回滚：每步一次提交，`git revert` 单步生效；配置与驱动同批，避免"配置新、驱动旧"。
