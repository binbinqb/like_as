# Dcm 自研方案与评审（P2）

> 状态：方案设计（评审中）
> 依据：AUTOSAR CP R25-11 `SWS_DiagnosticCommunicationManager`、`doc/AUTOSAR 学习文档/05-运行时/07-诊断DCM与DEM.md`、
> XMen（LGPL-2.1，仅行为参考）、本仓库现有 Dcm/Dem 配置与 m3/m6/m7 台架基线。
> 目标：用自有代码替换 6 个 AS Dcm 文件，保留现有 UDS 服务集与台架行为；Dem 接口头自研化。

---

## 1. 边界与不变量

### 1.1 本次改什么

| 项 | 动作 |
|---|---|
| `src/infras/diagnostic/Dcm/` 4 个 `.c` + 2 个头 | 自研重写（文件名不变，替换不共存） |
| `project/.../config/Dcm_Cfg.c/h`（App/Boot） | **不改**：配置契约冻结，避免实现与配置同时动 |
| `src/infras/diagnostic/Dem/include/Dem.h` | 自研化（API 与 `Dem.c` 兼容） |
| 未引用 AS 头（LinTp/OsekNm/UdpNm/BswM_ComM/Std_Topic/Crypto） | 无 include 的删除；Mirror.h 确认后删除 |
| `tools/generator/Dcm.py` | P4 处理，本次不动 |

### 1.2 必须保持的不变量（行为契约）

1. **PduR 回调序列**（CanTp → PduR → Dcm）：
   `StartOfReception(id, info, TpSduLength, &bufferSize)` → `CopyRxData` → `TpRxIndication`；
   响应方向：`PduR_DcmTransmit(TxPduId, &pdu)` → CanTp 调 `Dcm_CopyTxData` 拉数据 → `TpTxConfirmation`。
2. **缓冲区布局**：`rxBuffer[0]` 是 SID，`msgContext.reqData = &rxBuffer[1]`；
   `txBuffer[0]` 是响应 SID（`reqSid | 0x40`），`msgContext.resData = &txBuffer[1]`；
   `resMaxDataLen = txBufferSize - 1`；长度上限 App 128 / Boot 1024。
3. **3E 80 特殊路径**：`StartOfReception` 识别 `3E 80` → 重开 S3、返回 `BUFREQ_E_BUSY`、不产生响应。
4. **会话/安全/物理功能掩码检查**：`sessionMask`、`securityMask`、`miscMask` 位图语义；
   服务表、DID 表、例程表、0x19 子功能表逐项检查，NRC 映射保持：
   - 服务不存在 → 0x11（功能寻址时抑制响应）
   - 会话不允许 → 0x7F，子功能/ DID/例程语境 → 0x12 / 0x31
   - 安全不允许 → 0x33
   - 长度/格式 → 0x13，越界 → 0x31，响应过长 → 0x14
5. **定时器**：P2Server（首次响应）→ 超时发 0x78，最多 `MaxNumRespPend` 次；
   P2* 用于后续 0x78；S3 超时回默认会话并复位 Dcm/Dsp 上下文。
6. **复位延时**：0x11 响应发出后延时 `delay` 拍再调 `Dcm_PerformReset()`（配置提供）。
7. **Boot 侧服务集**：0x10/11/27/31/34/36/37/3E；**App 侧**：0x10/11/14/19/22/27/2E/31/3E。
8. **对外符号**（模块外只依赖这些）：`Dcm_Init`、`Dcm_MainFunction`、`Dcm_GetSesCtrlType`、
   6 个 PduR 回调、`Dcm_GetVersionInfo`、`Dcm_PerformReset`（配置侧提供）、`Dcm_NvmSecurityAccess_Ram`（配置侧定义）。

### 1.3 不追求

- 不新增 UDS 服务、不改 Dcm 对外表现；
- 不重构 `Dcm_Cfg.c/h` 布局（AS 兼容的宏条件字段），P4 由配置工具接管时再统一；
- 不实现未启用分支（PN、认证 0x29、0x2F、0x23/0x3D、周期 DID 等）；
- 不复制 AS/XMen 代码，按 SWS 条款与现有行为重写。

---

## 2. 现状侦察（证据）

### 2.1 文件与规模

| 文件 | 行数 | 职责 |
|---|---:|---|
| `Dcm.c` | 326 | 上下文/配置、Init/Main、缓冲区、PduR 回调、Tx 路径 |
| `Dcm_Dsl.c` | 424 | 会话/安全/计时器/掩码检查/响应组装 |
| `Dcm_Dsd.c` | 178 | 服务查找、访问检查、分发、RCRRP 编排 |
| `Dcm_Dsp.c` | 2337 | 各服务实现 + DspInit |
| `Dcm_Priv.h` | 749 | 配置类型/上下文/服务表/回调原型 |
| `include/Dcm.h` | 287 | 公共 API、NRC、类型 |

### 2.2 两镜像服务集（来自 Dcm_Cfg.c 实测）

| 服务 | SID | App | Boot | 备注 |
|---|---|---:|---:|---|
| DiagnosticSessionControl | 0x10 | ✅ | ✅ | 会话 Default/Programming/Extended |
| ECUReset | 0x11 | ✅ | ✅ | 延时 500 ms 后复位 |
| SecurityAccess | 0x27 | ✅ | ✅ | 固定种子 11 22 33 44，CompareKey 恒通过（配置侧） |
| RoutineControl | 0x31 | ✅ | ✅ | FlashLoader 擦除 FF00 / 校验 FF01；securityMask=level1 |
| RequestDownload | 0x34 | ❌ | ✅ | Boot 专用 |
| TransferData | 0x36 | ❌ | ✅ | Boot 专用 |
| RequestTransferExit | 0x37 | ❌ | ✅ | Boot 专用 |
| TesterPresent | 0x3E | ✅ | ✅ | 3E 80 抑制正响应 |
| ReadDataByIdentifier | 0x22 | ✅ | ❌ | VIN F190 / 零件号 F187 |
| WriteDataByIdentifier | 0x2E | ✅ | ❌ | 只写 VIN |
| ClearDiagnosticInformation | 0x14 | ✅ | ❌ | Dem 清除 |
| ReadDTCInformation | 0x19 | ✅ | ❌ | 子功能 01/02/0A，Dem 查询 |

### 2.3 台架行为基线

- m3：18 项（会话、NRC、多帧请求、S3、VIN 读）
- m6：23 项（DTC 读/清、0x19 子功能、3E 00）
- m7：16 项（VIN 写后读回、NvM 一致性）

基线日志保存在 `build/tmp_p2_m{3,6,7}_baseline.log`，重写后逐项对比。

---

## 3. 设计

### 3.1 分层

```
Dcm.c       入口：配置/上下文、Init、MainFunction、PduR 回调、响应发送
Dcm_Dsl.c   会话/安全/计时器/掩码检查/响应组装（ProcessingDone）
Dcm_Dsd.c   服务分发：SID 查找、访问检查、子功能抑制位、RCRRP 编排
Dcm_Dsp.c   服务实现：0x10/11/14/19/22/27/2E/31/34/36/37/3E + DspInit
```

### 3.2 一次请求的生命周期

```
CanTp ──RxIndication──→ PduR ──→ Dcm_StartOfReception
                                   ├─ 3E80：重开 S3，BUFREQ_E_BUSY，无响应
                                   ├─ rxBufferState==IDLE && TpSduLength<=rxBufferSize
                                   │    → 记录 curPduId/RxTpSduLength，BUFREQ_OK
                                   └─ 否则 BUFREQ_E_BUSY/OVFL
CanTp ──CopyRxData──→ Dcm_CopyRxData（按帧拷进 rxBuffer）
CanTp ──TpRxIndication(E_OK)──→ 构造 msgContext（reqData=&rx[1]，resData=&tx[1]）
Dcm_MainFunction：
  Dcm_MainFunction_Request → Dsd 分发（会话/安全/子功能/服务函数）
  Dcm_DslMainFunction     → P2/P2*/S3/复位计时器
  Dcm_MainFunction_Response → PduR_DcmTransmit（0x78 优先于正/负响应）
CanTp 拉数据 → Dcm_CopyTxData → TpTxConfirmation → 释放 txBuffer
```

### 3.3 响应组装规则（保持现有语义）

- `DCM_INITIAL`：重启 S3；`opStatus` 初始为 `DCM_INITIAL`；
- 服务返回 `DCM_E_PENDING` → 发 0x78；返回 `DCM_E_FORCE_RCRRP` → 强制 0x78 后继续；
- 正响应：`tx[0] = SID|0x40`，长度 = `resDataLen+1`；`suppressPosResponse` 时不发；
- 功能寻址 NRC 0x11/0x12/0x7E/0x7F/0x31 不响应（SWS 要求）；
- 其它 NRC：`tx = {0x7F, SID, NRC}`，长度 3；
- P2 超时：`respPendCnt < MaxNumRespPend` 才发 0x78，否则以 0x10 结束并调服务 `DCM_CANCEL`。

### 3.4 服务实现要点

| 服务 | 要点 |
|---|---|
| 0x10 | 长度 1；查会话表；`GetSesChgPermissionFnc` 非空；`Dcm_SessionChangeIndication` → `DslInit` → 会话切换；响应回会话号 + P2/P2* |
| 0x11 | 长度 1；子功能 01/03；权限回调；设置 `resetType` 与 `timer2Reset`（0 → 1 拍） |
| 0x27 | 子功能奇偶决定 seed/key；查安全等级表；长度校验（seed 1 字节 / key 1+keySize）；延时计时器生效时 NRC 0x37；种子/密钥回调来自配置 |
| 0x31 | 长度 ≥3；例程表查找；Start/Stop/Result 分派；Stop/Result 回调 NULL 时 NRC 0x12；会话切换时停止运行中的例程 |
| 0x34/0x36/0x37 | 解析 memoryAddress/Size 的长度格式；`BlockLength` InOut；UDT 状态机；块序号不匹配 NRC 0x73；写失败 NRC 0x72 |
| 0x22/0x2E | DID 表查找；多 DID 读；长度校验；回调 use `opStatus` 支持 pending；响应过长 NRC 0x14 |
| 0x14/0x19 | 调 Dem：SelectDTC/ClearDTC、SetDTCFilter/GetNumber/GetStatusAvailability/GetNext；0x19 子功能表分派；`USE_NVM` 下清除后回 0x78 等 NvM 空闲 |
| 0x3E | 长度 1；子功能 00 才正响应；抑制位由 Dsd 统一处理 |

### 3.5 配置契约（冻结）

`Dcm_Priv.h` 保留与现有 `Dcm_Cfg.c` 兼容的类型/字段名与条件字段：
`Dcm_ServiceType`、`Dcm_SesSecAccessType`、`Dcm_rDIDConfigType`、`Dcm_RoutineControlType`、
`Dcm_TransferDataConfigType`、`Dcm_EcuResetConfigType`、`Dcm_ChannelType`、`Dcm_ConfigType` 等；
新增内容只做注释与静态断言，不改布局。

---

## 4. 实施与提交计划

| 步骤 | 内容 | 验证 |
|---|---|---|
| P2a | 侦察 + 基线（本文档） | m3/m6/m7 基线日志 |
| P2b | 自研 Dcm（4 .c + Dcm.h + Dcm_Priv.h） | 构建通过、m3 初步 |
| P2c | 全量台架 + 回归 + license，提交（删除 6 AS 文件） | m3/m6/m7、15/15、license |
| P2d | Dem.h 自研 + 删未引用 AS 头，提交 | 构建、回归、license、m6 |
| P2e | 文档（方案 §6/§11、账本） | 文档链接检查 |

---

## 5. 评审记录（三方材料 + 结论）

### 5.1 评审材料

| 材料 | 用途 | 结论摘要 |
|---|---|---|
| AUTOSAR CP R25-11 `SWS_DiagnosticCommunicationManager.pdf`（802 页，pypdf 提取为 `build/tmp_sws_dcm_r2511.txt`） | 条款级契约 | PduR 五回调、S3/P2/0x78、NRC 顺序、0x27 语义、0x10/11/14/19/22/2E/31/3E 必须项均已提取；无 `Dcm_DeInit`；NRC 挂起是 0x78 不是 0x38 |
| `doc/AUTOSAR 学习文档/05-运行时/07-诊断DCM与DEM.md` | 职责边界 | Dcm 管协议/会话/分发/时序，Dem 管事件与 DTC，NvM 管持久化；服务集由产品诊断规范决定，不存在"BCM 必须支持某清单" |
| XMen（LGPL-2.1，仅行为参考） | 时序/边界对照 | 可借鉴 S3 只在 IDLE 计时、0x78 不重启 S3、会话/安全生效点在 TxConfirmation、DSD 12 步校验顺序、0x27 完整性；**配置未公开且自身有单位/索引瑕疵，不照抄代码与配置体系** |
| 仓库契约提取（HEAD `a1f2bdc`） | 兼容性硬约束 | 配置表字段顺序、PduR pathId 语义、0x78 旁路、单上下文/单缓冲、外部钩子符号、App/Boot 宏集差异、m3/m6/m7 断言 |

### 5.2 评审结论：**可行**（已按方案实现并通过验证）

实现按"配置契约冻结 + 行为兼容"推进，理由：Dcm 的配置由两份 `Dcm_Cfg.c` 位置初始化，P2 同时改配置与实现会把两类风险叠加；配置命名/容器结构对齐 SWS ECUC 留给 P4（配置工具接管）统一处理。

### 5.3 与 SWS 的已知偏差（明确接受，不是遗漏）

| # | 偏差 | SWS 要求 | 本实现 | 决策理由 |
|---|---|---|---|---|
| 1 | 配置表命名/容器 | `DcmDsd/DcmDsl/DcmDsp` ECUC 容器 | 沿用 AS 兼容的 `Dcm_ServiceType` 等类型 | P2 冻结配置契约，P4 统一重构；行为不受影响 |
| 2 | 会话切换生效点 | SWS_Dcm_00311：正响应 TxConfirmation 后切换 | 服务内立即切换（`SessionChangeIndication`→`DslInit`→新会话） | App A/B 交接依赖"响应组包前"触发 `session 1->3` 与 `BootApp_RequestFlashMode`（`can_test.c`），改动会破坏刷写入口 |
| 3 | 0x11 复位执行 | 切 `DcmEcuReset` 模式由 BswM 执行 | 延时后调项目回调 `Dcm_PerformReset()` | 单 ECU 无 BswM；现有 A/B 复位链路依赖该回调 |
| 4 | 0x14 条件检查 | SWS_Dcm_01268/01269 条件/模式规则 | 简化 Dem：SelectDTC→ClearDTC→等 NvM idle | 简化 Dem 无 `Dem_GetDTCSelectionResultForClearDTC`；m6 行为已覆盖 |
| 5 | 0x78 与 S3 | ISO 14229-2：0x78 不重启 S3 | `Dcm_DslProcessingDone(0x78)` 也重开 S3（AS 行为） | 保持与现有台架一致；m3/m6/m7 无该路径断言，列为后续对齐项 |
| 6 | S3 计时条件 | SWS_Dcm_01669：仅空闲时计时 | 主函数无条件递减 | 同上，历史行为；m3 S3 用例通过 |
| 7 | Boot 编程条件 | SWS_Dcm_00536/00543 `Get/SetProgConditions` | 由 App/Boot 业务（`BootApp_RequestFlashMode` + meta）完成 | 项目 A/B 架构已定，Dcm 不重复持有跳转状态 |
| 8 | 功能寻址 | SWS_Dcm_00001 抑制 5 类 NRC；功能寻址多帧不支持 | 已抑制 0x11/0x12/0x31/0x7E/0x7F；3E80 特判保留 | 与 SWS/ISO 一致；XMen 同样拒绝功能寻址多帧 |
| 9 | `E_NOT_OK` 未填 NRC | 建议 0x10 | 0x22（AS 行为） | 现有配置/台架按 0x22 断言；改动无收益 |
| 10 | 未启用服务 | 按配置 | 0x28/0x29/0x2A/0x2C/0x2F/0x85 等不编译/不注册 | 两份配置未启用，SWS 不强制 |

### 5.4 实现验证（P2 完成证据）

| 项 | 结果 |
|---|---|
| 三镜像构建 | App / AppB / Boot 全通过 |
| m3（会话/NRC/多帧/S3/VIN） | 18/18 |
| m6（0x19/0x14/DTC/NvM） | 23/23 |
| m7（0x27/0x2E/VIN 掉电保持） | 16/16 |
| Boot UDS 刷写（`uds_flash` AppB→slot B，含 0x10/27/31/34/36/37/11 + CRC verify） | 7 阶段全部成功，跳转 slot B |
| 静态回归 / a4 / license_check | 15/15、7/7、通过（AS 账本 106→89） |

### 5.5 后续（不阻塞 P2）

1. 0x78/S3 语义对齐（决策 #2 冻结项的解冻条件：P4 配置工具接管后单独立项，先补台架覆盖）；
2. 配置表按 SWS ECUC 容器重构（P4）；
3. Dem 完整化（冻结帧/扩展数据）按产品诊断规范另立需求。
