# CanTp / Dcm 重构方案（CVA 中间件行为参考，2026-12-10）

> 目标：参考 CVA MCU SDK 的 ISO-TP / UDS 中间件（`T:\chip-doc\...\CVA_MCU_SDK_M01xx_2\middleware\{isotp,uds}`）
> 重构 like_as 的 CanTp/Dcm，**不复制其源码**（CVA 许可为专有、仅限 CVA 产品、禁止按 MIT 再分发），
> 保留现有 AUTOSAR 外观、PduR 路由、配置 ABI 与外部可观测契约。
>
> 基线：`main @ f3100bc`（P6 完成）；本方案是 P7 的执行依据。

## 0. 一句话结论

**CVA 栈不是质量标杆，而是“行为对照清单 + 缺口发现器”。**
它的 UDS 在 P2/P2*/S3/0x78、统一会话/安全、0x14/0x27/0x31/0x34/0x36/0x37 上多为桩或弱实现；
它的 ISO-TP 有 256 字节死循环、>4095 长度截断、忽略 FC 来源 ID 等硬缺陷。
因此：**CanTp 做“补全 + 纠错 + 并发/调度加固”的重构；Dcm 做“补缺失服务 + 修已知缺口 + 补 Host 测试”的重构**，
而不是把厂商实现搬进来。

## 1. 三方事实基线（摘要）

### 1.1 现有 like_as（`src/infras/{communication/CanTp,diagnostic/Dcm}`）

- **CanTp**：AUTOSAR 外观（PduR 4 条路径、path0=0、通道 0），815 行；
  支持 SF/FF/CF/FC、BS/STmin/WFT、N_As/N_Bs/N_Cr、padding、BUSY 缓存重试；
  **缺**：功能寻址（拓扑上只有 0x7E0）、扩展/混合寻址、CAN FD、取消/改参、FC 来源校验、
  并发临界区（`USE_CANTP_CRITICAL` 是死宏）、1 ms Fast 实际跑在 10 ms、BUSY 回 OVFLW 的协议偏差。
- **Dcm**：DSL/DSD/DSP 三层，2025 行实现；App 服务 0x10/11/14/19/22/27(桩)/2E/31/3E，
  Boot 另有 0x34/36/37；有 P2/P2*/S3/0x78、会话/安全掩码、A/B 交接回调；
  **缺**：0x28/0x2F/0x85；**已知缺陷**：0x78 重开 S3、S3 非空闲计时、会话切换后例程状态不复位、
  `E_BUSY` 分支死代码、Dcm 无 Host 测试、ISR 并发无临界区。

### 1.2 CVA UDS（`middleware/uds`，36 文件）

- 15 个服务：0x10/11/27/28/3E/85/22/2E/14/19/2F/31/34/36/37；对象式 `Uds_Run` 同步分派；
- **弱项**：P2/P2* 只保存不判定（无 0x78 触发）；S3 语义粗糙；会话/安全靠服务内散写；
  `securityTable` 是死配置；0x27/0x31/0x34/0x36/0x37/0x28/0x85 多为桩；
  已知 bug：0x2E 安全失败 NRC 里 SID 写成 0x22、0x19 0A 缺 availability mask、
  0x2F/0x34 有越界读残留、0x27 失败计数差一、0x85 语义相反且无消费者。
- **可借鉴（事实/交互，不是代码）**：
  - 0x28/0x2F/0x85 的服务形态与配置钩子；
  - 0x27：请求级==当前级回全 0 种子、上电 2 s 门限、5 次/10 s 锁定的交互；
  - 0x34 响应 `74 + 高半字节长度 + 大端 maxBlock`；0x36 块序号/重复块/超总量 NRC 0x73/0x71；
  - 0x31 结果字节 `01 完成 / 02 进行中 / 03 失败`；
  - 功能寻址下只抑制部分 NRC（0x11/0x12/0x31/0x7E/0x7F）。

### 1.3 CVA ISO-TP（`middleware/isotp`，845 行）

- 单对象、物理/功能 ID、发送/接收缓冲、padding、BS/STmin/WFT、100 ms 固定超时、1 ms Poll；
- **硬缺陷（禁止照抄）**：D1 `size>=256` 因 `uint8_t` 循环死循环；D2 FF_DL>4095 静默截断；
  D3 `SendWithId` 忽略 ID；D4 SF 接收不校验缓冲；D8 FC 不校验来源 ID；
  D11 功能寻址接受多帧；D12 CF 长度错后状态停留；D13 FULL 未取走被静默覆盖；
  D7 STmin 保留值映射错误；无 N_As/N_Ar、无取消/状态查询。
- **可借鉴**：显式状态机、uint16/32 长度域、功能寻址语义、FC.WAIT/WFT 处理、
  STmin 编码/保留值规则、发送/接收状态分离、错误结果码分类、单次 Poll 发送节奏可控。

### 1.4 许可事实

- CVA 文件头与 SDK `CVA_Software_License.rtf`：专有、仅限 CVA 产品使用、源码分发受限、
  修改/衍生权利归 CVA、禁止使许可软件受“要求开源的许可”约束。
- 结论：**不把 CVA 源码/结构/表复制进 MIT 仓库**；只把 ISO 14229/15765 标准行为与
  “CVA 实现的缺陷/交互观察”写成我们自己的规格与测试。`THIRD_PARTY_NOTICES.md`
  不需要新增 CVA 中间件条目（因为不引入其代码）。

## 2. 不可破坏契约（红线，来自仓库现状取证）

| 类别 | 契约 |
|---|---|
| PduR 路由 | App 50 条 / Boot 4 条；path0=CanTp→Dcm（**必须为 0**，Dcm 当通道索引）、path1=Dcm→CanTp、path2=CanIf→CanTp、path3=CanTp→CanIf；句柄 0 |
| 外部符号 | `CanTp_*` 8 个 API、`CanTp_Config`；`Dcm_*` 6 个 PduR 回调 + `Dcm_GetSesCtrlType`、`Dcm_SessionChangeIndication`、`Dcm_PerformReset`、`Dcm_NvmSecurityAccess_Ram`、`Dcm_Config`、`Dcm_Dsp*`、`Dem_Dsp*` |
| 配置 ABI | `CanTp_ChannelConfigType`/`CanTp_ConfigType` 字段顺序；`Dcm_ConfigType` 位置化初始化 + 条件字段（`DCM_USE_SERVICE_*`）；App 128 / Boot 1024 缓冲 |
| 时序 | 10 ms 主函数唯一归属；S3=500 拍（a1_s3 判 4.5–5.5 s）；P2=50 ms；0x78 语义与现有台架一致；会话切换在响应组包前（A/B 交接依赖） |
| 刷写链 | 0x10→boot 交接→0x27→0x31 FF00→0x34→0x36（120 B/块，序号回显）→0x37→0x31 FF01→0x11；响应布局（31 状态字节在 r[4]）、0x74 块长格式 |
| 台架/工具 | m3/m6/m7/m23/a1_s3、`uds_flash.py --verify`、`boot_accept.py`、`full_suite --twice` |
| 许可 | AS 账本 0；不引入 CVA 源码；`license_check --self-test` 保持通过 |

## 3. 重构方案

### R0 回归安全网（先做，1–2 天）

1. **扩展现有 `test_cantp.c`**：补齐边界（0/1/7/8/255/256/4095 长度、FC 来源、WFT、功能寻址、
   BUSY→WAIT、取消/错误状态、ISR 重入模拟）；保留 137 条既有断言作为行为基线。
2. **新增 `test_dcm.c` Host 套件**（当前 Dcm 零 Host 测试）：
   用 stub PduR/Dem/NvM/FlashLoader 编真实 Dcm，覆盖 0x10/11/14/19/22/27/2E/31/3E 的
   NRC/长度/session/security/pending/0x78/S3/会话切换回调、Boot 侧 0x34/36/37 状态机。
3. 冻结行为基线：`m3/m6/m7/a1_s3/uds_flash` 结果、`Dcm_Config` 偏移（`offsetof` 断言）、
   四镜像 payload（变化是预期，记录新基线）。

**验收**：Host 全绿 + 新用例可证伪（注入缺陷能红）；台架基线记录在案。

### R1 CanTp 内核重构（3–5 天，配置 ABI/PduR 不变）

1. **状态机显式化**：OFF/IDLE/TX_SF_CFM/TX_FF_CFM/TX_WAIT_FC/TX_CF_GAP/TX_RETRY/RX_WAIT_CF/RX_FULL/ERROR，
   错误码可查询（不再只写 PRQA 注释），保留现有 API。
2. **长度/边界**：长度域 uint16/uint32；发送入口拒绝 0 与 >4095（经典 CAN）；
   接收 SF/FF/CF 全部做缓冲容量校验；CF 长度错/SN 错立即终止并回 PduR，不再挂到 N_Cr。
3. **功能寻址**：按配置启用；功能寻址仅接受 SF（多帧按需求拒绝/回 NRC），
   FC 仅在期望通道/ID 上接受（通过 CanIf 路由/PduInfo 元数据或新增 PDU 区分）。
   *涉及 CanIf/PduR 拓扑时，先加 YAML/生成器与 `pdu_route_check` 更新，作为独立提交。*
4. **协议纠偏**：`StartOfReception` 返回 `BUFREQ_E_BUSY` → 回 FC.WAIT（不是 OVFLW）；
   STmin 保留值按 ISO；WFT 上限可配；padding 可选校验。
5. **调度/并发**：Fast 主函数真正 1 ms（EcuM Fast 表接入）且每拍可发多帧（受预算约束）；
   `EnterCritical/ExitCritical` 覆盖 RX/TX 回调与主函数共享状态；`USE_CANTP_CRITICAL` 变成真实开关。
6. **取消/背压**：新增内部取消路径（供 Dcm 复位/会话切换用），FULL 未取走时明确丢弃计数/策略。
7. 配置：`cantp.yaml` 增加功能寻址/校验开关/每拍帧数（保持默认值等价现状），
   同步 `model_cantp/render_cantp/drift`。

**验收**：Host cantp 全绿（含新增边界）；m3/m6/m7/uds_flash 通过；CAN1 矩阵 m23 不回归。

### R2 Dcm 重构（5–7 天，保留 DSL/DSD/DSP 与两份配置 ABI）

1. **并发安全**：ISR 回调（StartOfReception/CopyRxData/TpRxIndication/TxConfirmation）与主函数
   共享状态加临界区；修 `ProcessingDone` 先置 IDLE 再读 SID 的窗口。
2. **时序语义决策并落地**（二选一，需评审记录）：
   - 方案 A（保守，推荐）：保留“0x78 重开 S3 / 非空闲也计时 / 会话立即生效”等已登记偏差，
     只修 bug（S3 在响应发送后 restart、0x78 不应无限续 S3 等），台架判据同步；
   - 方案 B（对齐 SWS）：TxConfirmation 后切会话、0x78 不续 S3、S3 仅空闲计时——
     会改 A/B 交接时序与 a1_s3/m3 判据，需同步修改 App 与测试，风险高。
3. **修已知缺陷**：`E_BUSY` 分支死代码（与 CanTp 返回码统一）、会话切换后停止运行中的例程
   （`Dcm_DspInit` 调用点）、0x78 计数边界、0x14/0x19 的 Dem 交互与 NvM 忙判。
4. **新增服务（按配置钩子，默认关闭，保持 ABI）**：
   - 0x28 CommunicationControl：只做模式记录 + 项目回调（Com/IpduGroup/CanSM），不在 Dcm 内直连 ComM；
   - 0x2F InputOutputControl：DID 表 + 项目 IO 回调（IoHwAb），支持 returnControlToECU/shortAdjustment；
   - 0x85 ControlDTCSetting：置 Dem 的 DTC 记录开关钩子（Dem 侧新增最小 API 或项目回调）；
   - 0x27：保留桩/接口，真实算法仍 BLOCKED（OEM 资产），但按 CVA 交互补齐
     “请求级==当前级回全 0 种子、上电门限、失败计数”框架。
5. **测试**：`test_dcm.c` 覆盖新老服务；台架 m3/m6/m7、`uds_flash`、`boot_accept` 保持通过；
   Boot 侧仅同步必要修复（0x34/36/37 不变）。

**验收**：Host dcm 全绿；m3/m6/m7/a1_s3/uds_flash/boot_accept 全过；
0x28/2F/85 有台架或 Host 证据；配置 ABI 无变化（`offsetof` 断言）。

### R3 全量验证与基线（2–3 天）

- 三镜像 + no-shell 构建；静态回归 15/15；`tool.py drift` 16/16；a4/gen_gate/license/boundary；
- Host 全绿（cantp/dcm/其余 12 套）；
- 台架：m3/m6/m7/a1_s3/m2/m23 + `full_suite --twice`；
- 刷写链：`uds_flash.py --verify`、`boot_accept.py`；
- 四镜像 `release_build --twice` 新基线 + 更新 `doc/发布/四镜像payload基线.*`、
  `doc/发布/模块差异记录.md`、主方案/历史记录。

### R4 复盘与可选后续

- 复盘文档（问题、缺陷、验证、经验）；
- 可选：Dcm YAML 生成器（P4 遗留）、功能寻址完整拓扑（0x7DF/0x7E0 双路由）、CAN FD。

## 4. 风险与对策

| 风险 | 级别 | 对策 |
|---|---|---|
| 会话切换/0x78/S3 改动破坏 A/B 刷写与 a1_s3 | P1 | R2 先做方案 A；改动前用 m3/a1_s3/uds_flash 建立基线；每步单独提交 |
| Dcm 配置 ABI 位置化被改动 | P1 | 字段顺序/条件宏不变；新增 `offsetof` 静态断言；`Dcm_Cfg.c` 两份同步 |
| ISR 并发临界区引入死锁/时延 | P1 | 临界区只包状态最小集；不包 CAN 发送；台架 + Host 模拟双验证 |
| 1 ms Fast 调度改变主循环预算 | P1 | 先测最坏时长；必要时每拍限帧数；a1_s3/m14 回归 |
| 功能寻址改 CanIf/PduR 拓扑引起路由编号变化 | P2 | 独立提交 + `pdu_route_check`/`check-pdu` 更新；默认配置保持现状 |
| 测试重写丢失覆盖率 | P1 | R0 先冻结现有 137 条断言；新增断言只增不删；candidate 注入验证 |
| CVA 许可误用 | P1 | 不复制源码/表/注释；仅使用 ISO 标准事实与缺陷清单；notices 不动 |
| 四镜像 payload 基线变化 | P3 | 预期变化；R3 更新基线并在提交说明记录 |

## 5. 需要拍板的决策

1. **Dcm 时序**：R2 方案 A（保守保留已登记偏差）还是 B（对齐 SWS 改会话切换/0x78/S3）？
   建议 A，避免破坏 A/B 交接；B 另立专项。
2. **0x28/0x2F/0x85 本期是否全部实现**，还是先做 Host 可验的框架 + 台架钩子？
   建议全部做“配置钩子 + 默认关闭 + Host 用例”，台架按需接项目回调。
3. **功能寻址范围**：本期只做 CanTp 内部语义（不改 0x7DF 拓扑），还是一并加 CanIf 0x7DF 路由？
   建议先做内部语义，拓扑另立提交。
4. **0x27**：继续 OEM BLOCKED，只补交互框架（推荐）；还是先定义项目自己的临时算法？
   临时算法会被量产误用，不推荐。

## 6. 证据索引

- 现有契约/红线：`doc/发布/模块差异记录.md`、`doc/设计评审/Dcm自研方案与评审.md`、
  `doc/设计评审/P6系统可信度与交付验收.md`、`doc/设计评审/通信栈回归基线.md`；
- 配置来源：`project/cvm0146_evb/config/cantp.yaml`、`app/config/Dcm_Cfg.*`、`boot/config/Dcm_Cfg.*`；
- 厂商参考（只读，不入库）：`T:\chip-doc\...\middleware\{isotp,uds}` 与其 CVM0118 bootloader 示例；
- CVA 许可：`...\CVA_MCU_SDK_M01xx_2\CVA_Software_License.rtf`。

## 7. R1 落地记录（2026-12-11）

> 基线 `main @ addd8aa`（P7 期间）。未 commit/push。配置 ABI、PduR 4 条路由
> （path0=0）、外部 `CanTp_*` 符号与 `CanTp_Config` 均未改变。

### 7.1 改动文件

| 文件 | 说明 |
|---|---|
| `src/infras/communication/CanTp/CanTp.c` | 内核重构（见 7.2） |
| `src/infras/communication/CanTp/CanTp_Priv.h` | 状态追加 `RX_WAIT_FC`；上下文新增 `timerActive/stMinTicks/rxWaitCount/rxPending*/lastResult`；结果码常量 |
| `project/cvm0146_evb/config/cantp.yaml` | 新增 `options.fastFunctionPeriod: 10` |
| `project/cvm0146_evb/config/CanTp_Cfg.h` | 生成 `CANTP_CFG_FAST_FUNCTION_PERIOD (10u)` |
| `tools/new_config_tool/{model_cantp.py,render_cantp.py}` | 解析/渲染 Fast 周期；`cantp-compare` 回读一致 |
| `project/cvm0146_evb/boot/src/main.c` | Boot 10 ms 节拍补 `CanTp_MainFunction_Fast()`（INT-01） |
| `src/platform/host/test/test_cantp.c` | R1 待改断言改新期望 + O/P/Q 三组新用例 |
| `tools/host/host_build.py` | cantp 套件加入 Host 临界区空实现 `CriticalAc.c` |
| `doc/评审/Codex评审分诊.md` | F-06 与第二轮 §5.1 更新为已修/证据 |

`CanTp_ChannelConfigType` 字段顺序未动；没有新增外部符号（内部结果码只经
`CanTp_Priv.h` 的上下文结构供 Host 断言）。

### 7.2 关键逻辑

1. **持续忙预算（P1）**：`CanTp_Transmit` 受理时把 `N_As` 装入 `timer`（`timerActive=1`）；
   CanIf 返 `CAN_BUSY`（或 `CopyTxData` 返 `BUFREQ_E_BUSY`）时只置 `TX_RETRY`，**不重装**
   `N_As`，帧数据继续由 `txCached` 缓存。主函数按拍递减，耗尽后在同一临界区内复位并按方向
   只回一次 `PduR_CanTpTxConfirmation(E_NOT_OK)`，下一笔即可受理；成功提交后才推进
   `txOffset/sn`（P6 缓存重发语义保留）。
2. **超时边界（P1）**：新增 `timerActive` 与 `timer` 分离，任何状态切换都显式取消旧截止、
   装新截止。`TX_CF_GAP` 只装 `stMinTimer`（`timerActive=0`），主函数不参与推进；
   CTS 在 N_Bs 最后一拍到达后旧截止已取消，下一次 Main 不会抢跑中止。`N_x=0` 配置由
   "未启动"改为"下一拍立即到期"。
3. **STmin 时基（F-06）**：`CanTp_DecodeStMinTicks()` 按 ISO 解码后除以
   `CANTP_CFG_FAST_FUNCTION_PERIOD` 并向上取整（保证下限）：
   0→0 拍、5 ms→1 拍、0xF1/0xF9→1 拍、0x7F→13 拍、保留值 0x80–0xF0/0xFA–0xFF→13 拍。
   吞吐影响：Fast 实际 10 ms 一拍，亚毫秒与非整拍 STmin 被放大到 10 ms 的整数倍
   （5 ms→10 ms，127 ms→130 ms，约 2.4% 额外间隔）；对端请求 STmin=0 时仍是 0 拍立即发，
   所以 m3/m6/m7 这类 STmin=0 的台架判据不受影响。
4. **长度/帧边界**：`CanTp_Transmit` 拒绝 0 与 >4095（FF_DL 12 位，不截断）；
   SF/FF/CF 全部做容量校验（SF 长度 ≤ LL_DL-1 且落于本帧；FF 的 12 位总长 > 首帧载荷、
   `StartOfReception` 返回的 buffer 不得小于总长；CF 长度必须 2..LL_DL）；CF 序号错/长度错
   立即 `PduR_CanTpRxIndication(E_NOT_OK)` 并复位，不再挂 N_Cr。
5. **BUSY→WAIT**：FF 的 `StartOfReception` 返 `BUFREQ_E_BUSY` 时保存首帧载荷、
   状态进 `RX_WAIT_FC`、回 FC.WAIT；主函数逐拍重试申请缓冲，成功后再发 FC.CTS 并回
   `RX_WAIT_CF`；WAIT 次数超过 `CanTpRxWftMax` 静默放弃。只有 `BUFREQ_E_OVFL` 才回 OVFLW。
   SF 的 BUSY 丢弃策略保留。
6. **FC 失败确认（第二轮 P2）**：`CanTp_TxConfirmation` 先按 `fcPending` 判方向；
   FC 的 `E_NOT_OK` 中止接收会话并只通知一次（未受理的 WAIT 会话静默放弃）；
   空闲/接收方向迟到的失败确认不再回调 PduR。
7. **并发保护**：`USE_CANTP_CRITICAL` 变成真实开关，打开时用 `EnterCritical/ExitCritical`
   保护状态/定时器的读改写；`CanIf_Transmit` 与 `PduR_CanTp*` 回调一律在临界区外；
   主函数到期判定与上下文复位放在同一临界区，避免"成功+失败"双通知。
8. **可查询性**：`lastResult` 记录 `N_AS/N_BS/N_CR/BUS_BUDGET/SN/FRAME/UPPER/FC/CANIF/WFT`
   等结束原因，Host 直接断言 `CanTp_Priv.h` 的上下文；未新增公共 API。
9. **Boot Fast 调度（INT-01）**：Boot 的 `Boot_UdsLoop()` 每 10 ms 同时调用 Main 与 Fast
   （与 App 的 EcuM 周期表一致）；Fast 周期在配置里显式化为 10 ms，STmin 按它换算。

### 7.3 验证结果

| 项 | 结果 |
|---|---|
| `python -X utf8 tools/host/host_build.py` | 16/16 套件；cantp 由 325 → **450** 断言（0 失败）；dcm 130 保持 |
| `regress_comm.py --static-only` | 15/15（改动后先跑 `config.py sync` 更新配置指纹，再全绿） |
| `tool.py drift` | 16/16（含 CanTp_Cfg.h/C(app)/C(boot)） |
| 三镜像 | App / AppB / Boot 均 rc=0（Arm GNU GCC 10.3.1） |
| 台架（J-Link 刷最终 App 后） | m3 18/18、m6 23/23、m7 16/16、m2 39/39（双通道）、m23 24/24；全部 0 失败 |
| 刷写链（最终 Boot） | J-Link 刷 Boot+App 后，`uds_flash.py --elf AppB.exe --slot B --verify`：254688 B、~5.3 KB/s、CRC verify OK；再按任务命令 `uds_flash.py --elf App.exe --slot A --verify`：254688 B、verify OK、复位后 boot 跳 slot A。两轮均无超时/重试卡死，证明 Boot 的 Main+Fast 调度（INT-01）与刷写链兼容 |
| 复位后现场 | Boot 构建时间 Dec 11 2026 09:55:35；slot A CONFIRMED size=254688 crc=7C6C8086、slot B CONFIRMED size=254688 crc=1EC5FD5F；`[boot] active slot : A`，App 正常启动、m3 复跑 18/18 |

### 7.4 未完成 / 风险 / 需要拍板

- **未跑**：`full_suite`（脚本无 `--once` 开关，默认单轮约 20–30 min；必做的
  m3/m6/m7/m2/m23 已分别执行并通过，故未再跑全量编排）。
- **协议取舍**：`CanTp_Transmit` 对 CanIf 的 `E_NOT_OK` 采取立即失败（只有 `CAN_BUSY`
  进入预算重试），与 CanIf 的"忙入池/硬失败"语义一致；若将来 CanIf 对暂时错误也返回
  `E_NOT_OK`，需再对齐。
- **低分辨率 STmin**：10 ms 时基下亚毫秒/非整拍被向上取整，吞吐略降但保证协议下限；
  若将来把 Fast 拆到 1 ms 任务，只需把 `fastFunctionPeriod` 改成 1 并重生成配置。
- **`CanTpRxWftMax` 边界**：接收侧用它限制连续 WAIT 次数（与配置语义一致）；若上层
  `StartOfReception` 的 BUSY 可能持续超过 8×10 ms（例如响应发送期间），对端会先按
  WFTmax 放弃，属预期。
- **工作树其它模块**：本轮验证期间工作树同时有 H3（NvM/Dem）与 H7（CanIf/OFFLINE）
  的并行改动；R1 只改 CanTp/配置/Boot 调度与测试，未触碰这些模块。`git status` 中
  它们的改动不属于 R1。
- 功能寻址只做内部语义（只发 SF、多帧拒绝），未改 CanIf 0x7DF 拓扑（按决策 5.3 另立）。

## 8. R2 落地记录（2026-12-11）

### 8.1 完成的改动

- **并发安全**：Dcm 的 4 个 PduR 回调（RX ISR 上下文）与主函数共享状态加入短临界区
  （`EnterCritical/ExitCritical`）；`Dcm_DslProcessingDone` 先取 SID 快照再释放接收缓冲。
- **缺陷修复**：`E_BUSY` 重试与 CanTp 实际返回码对齐（正/负响应与 0x78 各自重试计数与上限）；
  会话切换时调用 `Dcm_DspInit` 停止运行中例程；`GetSecurityLevel/GetSesCtrlType` 空指针
  DET 校验；`SecurityNumAttDelay=0` 时不再误触发安全延迟。
- **S3/0x78 语义（方案 A 最小修正）**：0x78 不再续 S3；但**请求挂起期间暂停 S3**
  （`opStatus==DCM_PENDING` 时不递减），最终响应后由 `Dcm_DslProcessingDone` 重新装载。
  该条是台架发现的真实回归：Boot 擦除/写 Flash 挂起 >5 s，旧实现会在挂起中把会话打回
  默认，Boot 随即退出刷写模式（`uds_flash` 在 43%/36 block 处 no response）。
- **新增服务框架（默认关闭）**：`DCM_USE_SERVICE_COMMUNICATION_CONTROL`（0x28）、
  `DCM_USE_SERVICE_INPUT_OUTPUT_CONTROL`（0x2F）、`DCM_USE_SERVICE_CONTROL_DTC_SETTING`
  （0x85），通过外部 hook（`Dcm_ComControlHook/Dcm_IoControlHook/Dcm_DtcSettingHook`）
  与项目解耦；两份 `Dcm_Cfg` 与 `Dcm_ConfigType` 未改，ABI 不变。
- **Host 测试**：`test_dcm` 130 → 181 断言；新增 `dcm_services` 第二编译（宏打开三服务）
  224 断言；新增长挂起 S3 暂停/恢复回归用例。Host 17/17。
- `Dcm_HostCompat.h` 删除：前向声明已并入 Dcm 实现。

### 8.2 验证结果

| 项 | 结果 |
|---|---|
| `host_build.py` | 17/17；dcm 181、dcm_services 224 |
| 静态回归 / drift | 15/15；16/16 |
| 三镜像 | App / AppB / Boot 均 rc=0 |
| 台架 | m3 18/18、m6 23/23、m7 16/16、a1_s3 PASS、m2 39/39、m23 24/24、can_restart 9/9 |
| 刷写链 | Boot+App J-Link 后 `uds_flash AppB --slot B --verify`：255056 B、100%、CRC verify OK、复位跳 slot B |
| 0x27 | 仍 OEM BLOCKED（仅保留框架，不放假算法） |

### 8.3 未完成/风险

- 0x28/2F/85 在 App/Boot 配置中默认关闭；台架未接项目 hook，仅 Host 覆盖；
- 0x78/S3 语义为方案 A 的保守实现（挂起暂停、响应后重开），未改为 SWS 的
  “TxConfirmation 后切会话”完整模型；A/B 交接时序保持不变；
- 新增服务启用时需项目提供三个 hook 符号，接入点写入本节与分诊表。

