# Codex 评审发现分诊（2026-12-11）

> 输入：[Codex项目评审报告_f3100bc.md](Codex项目评审报告_f3100bc.md)（Verdict: REQUEST_CHANGES，8 条发现）
> 快照：`main @ f3100bc`；本分诊在 `83afe2e` 之后、P7 期间执行。
> 原则：P1 先闭环、P2 排期；不因评审而扩大重构范围，但每条都要有“修复/接受/排期”结论与复验方式。

## 1. 分诊表

| ID | 级别 | 结论 | 动作与验收 | 归入 |
|---|---|---|---|---|
| F-01 CanSM 窗口函数自调用 | P1 | **已修** | `CanSM_ServicePduModeRepair` 误调用自身，改为 `CanSM_EnsurePduMode` + 前向声明；复验：干净构建无 unused 警告、`busoff_recover 2 循环 8/8`、`m2 39/39`、`m3 18/18`、静态 15/15 | P7-H0（本次提交） |
| F-02 Com 短帧长度检查依赖 DET | P1 | **已修（H1）** | `Com_RxIndication` 长度检查改为无条件（DET 只上报）；新增 `test_com_short`（不定义 USE_DET）8 断言；`com_pack`(DET 开) 与 `com_short`(DET 关) 双配置；台架 m10 22/22、m2 39/39、m23 通过 | P7-H1 |
| F-03 Com 接收中断与主循环解包并发 | P1 | **已修（H2）** | `comReceiveSignal` 在 `EnterCritical/ExitCritical` 内读更新位：数值信号拷 ≤9 B 栈快照、UINT8N/OPAQUE 锁内直拷调用方缓冲，解锁后再换算；Host `test_com_snapshot` 23 断言在临界区入口/出口投递另一帧，钉"不拼两帧"，覆盖更新位、绝对位号、OPAQUE 10 B；关中断上界 = 一次小 memcpy + 少量位操作，目标板实测留 R3 | P7-H2 |
| F-04 NvM/Dem 受理后清脏 | P1 | **已修（H3）** | 在途块 + 修改代次跟踪：受理只登记在途、保持脏；引擎排空且块状态 OK、在途代次 == 当前代次才清脏；失败/等待期再改保留脏，下一次 `WriteAll` 重投；Dem 同原则（NvM 最终成功才清）并保留重试。Host `test_nvm` 108→132 断言全通过；独立 gcc 编 `NvM.c`/`Dem.c` 通过；证据见 §6.1 | P7-H3 |
| F-05 增量发布沿用旧对象 | P2 | **已修（H4）** | 模式与 epoch 改成 `LIKEAS_REPRODUCIBLE` / `LIKEAS_SOURCE_DATE_EPOCH` 编译宏进入命令行，切换即重编；App 实测 dev 164→rep 164→rep 0→dev 164 编；`release_build --twice`（不带 clean）第一轮全重编、两轮 SAME 由 R3 复核 | P7-H4 |
| F-06 CanTp STmin 0xF1–0xF9 解为 0 | P2 | **已修（R1）** | 按 ISO 解码 0x00–0x7F=ms、0xF1–0xF9=100–900us、保留值按 0x7F=127ms；按 Fast 实际周期（本工程 10 ms）向上取整成拍数、保证下限。Host `cantp` 覆盖 0/5ms/0xF1/0xF9/0x7F/保留值 0x80/0xF0/0xFA/0xFF（450 断言全绿）；`tool.py drift` 16/16、静态 15/15 | P7-R1 |
| F-07 三份 .ld 的 CVA 版权未登记 | P2 | **已修（H5）** | `THIRD_PARTY_NOTICES.md` CVA 位置清单补 `app/linker/*.ld`、`boot/linker/*.ld`；license_check 仍只查 AS 标记的口径已在文档说明 | P7-H5 |
| F-08 a4 检查可能改写现场 | P2 | **已修（H6）** | 生成链改在 `tools/`+`project/` 的临时沙箱执行，原树只读；`--self-test` 预置漂移→C1 判红且副本哈希不变；独立审计比对 14 个产物的 sha256+size+mtime，运行前后全同 | P7-H6 |

## 2. 执行顺序

1. **H0（本次）**：F-01 修复 + 回归；
2. **H1/H5**（小改动，先做）：F-02、F-07；
3. **H3**（P1，存储语义）：F-04；
4. **H2**（P1，并发设计）：F-03，放在 R1 CanTp 并发保护之后统一设计；
5. **R1**：CanTp 重构，含 F-06；
6. **H4/H6**（工具）：F-05、F-08；
7. **R2/R3**：Dcm 重构与全量验证。

## 3. 评审报告边界（接受）

- 评审快照为 `f3100bc`，其后 P7 改动（R0 Host、F-01 修复）需另行复核；
- 评审未操作硬件，台架结论引用 P6 归档，未独立复核；
- 报告“三条可独立复核证据”已纳入 H0/H1/H3 的验证设计。

## 4. 状态维护

每完成一项，在本表更新“结论/验收证据/提交号”；P7 结束时在 P7 验收文档汇总
“Codex 发现闭环表”，未闭环项必须写明原因与风险。

## 5. 第二轮：Infras 专项评审（快照 83afe2e，2026-12-11）

> 输入：[Infras代码评审报告_83afe2e.md](Infras代码评审报告_83afe2e.md)（Verdict: REQUEST_CHANGES）
> 范围：`src/infras/` 188 跟踪文件；未上板。以下按“进 P7/R1 / 另立热修 / 接受登记”处置。

### 5.1 进 R1（CanTp，全部为 P1/P2 且与本次重构直接相关）

| ID | 结论 | 验收要点 |
|---|---|---|
| INT-01 Boot 缺 CanTp Fast 调度 | **已修（R1）** | `boot/src/main.c` 在 10 ms 节拍里补 `CanTp_MainFunction_Fast()`，与 App 的 Main+Fast 组合一致；`CANTP_CFG_FAST_FUNCTION_PERIOD=10` 与真实节拍一致。证据：三镜像 rc=0、Boot 刷写链 `uds_flash --verify`（见 R1 交付记录） |
| CanTp 持续忙无限续 N_As | **已修（R1）** | `CanTp_Transmit` 受理时装 N_As 预算，CAN_BUSY 重试不重装；预算耗尽只回一次 `E_NOT_OK`、清缓存回 IDLE、下一笔可受理。Host `cantp` O 组断言（含"只一次""再受理"） |
| WAIT_FC/CF_GAP 旧超时抢跑 | **已修（R1）** | 状态切换取消旧截止再装新截止；CF_GAP 只由 STmin 推进。Host `cantp` P 组：N_Bs 剩 1 拍收到 CTS 后下一次 Main 不中止、CF_GAP 期间 Main 不改 STmin 倒计时 |
| STmin 亚毫秒/时基 | **已修（R1，F-06）** | 见分诊表 F-06；Host `cantp` Q 组逐编码校验拍数与到期时刻 |
| FC 发送确认失败处理 | **已修（R1）** | FC 的 `TxConfirmation` 失败→中止接收会话并只通知一次；从未受理的 WAIT 会话静默放弃。Host `cantp` Q 组断言 `lastResult=ERR_FC`、不继续等 CF |
| Dcm 非 owner 回调清状态（DM-5） | **已修（R2）** | 非 owner 的 `CopyRxData`/`TpRxIndication`/`CopyTxData`/`TpTxConfirmation` 只拒绝/丢弃，不再清 owner 会话；Host `test_dcm.c` 用第二通道构造两组交错（RX/TX），验证 owner 能完整结束。证据见 [R2 落地记录](../设计评审/CanTp与Dcm重构方案（CVA参考）.md) §8 与下方 §7 |

### 5.2 另立热修（与 CanTp/Dcm 重构解耦，按 P1 优先）

| ID | 级别 | 处置 |
|---|---|---|
| CanIf OFFLINE 未隔离 RX/TX 回调 | P1 | **已修（H7）**：OFFLINE 禁止向上层调用 RX indication 与 TX confirmation，TX_OFFLINE/TX_OFFLINE_ACTIVE 保留接收；SWS 条款/模式矩阵/验证见 §6.2；台架 m2/m3/m23 待 R1 释放台架后执行 | H7 |
| NvM/Dem 受理后清脏（DM-1，同 F-04） | P1 | **已修（H3）**，与 F-04 同一提交；证据见 §6.1 | H3 |
| CanTp FC 失败/Dcm 其余（DM-3/DM-6） | P2 | 排期或登记 |
| SYS-01 Port_Refresh / SYS-02 Dio 组 | P1（接口复用，当前无业务调用） | **已修（H8）**：Dio 组读"先掩后移"、组写只写组内通道；平台新增 `PortAc_SetPinDirection`（只写 MUX/方向），刷新保持运行期输出电平并排除运行期改向脚。Host `port_dio` 85 断言，HEAD 版同一用例 55/30 红。遗留：组内多位非原子、DET 关闭时组参数不校验、`Port_SetPinMode` 仍整脚初始化（无调用者） |
| SYS-03 EcuM 单 user / SYS-04 Can 中断嵌套 / SYS-05 Det 并发 | P2 | 登记：当前单用户/单调用者/串行断言，复用前需补边界校验 |
| CanNm 短帧 CBV / TriggerTransmit 容量 | P2 | H8/H9 排期 |
| DM-2..DM-4 NvM 边界/厂商队列 | P2 | 登记，扩展配置前处理 |
| Host build 依赖 Board 生成物 | P2（文档） | 在 README 标明先跑一次构建；作为交付说明 |

### 5.3 结论

R1 验收必须包含第二轮评审的 CanTp 条目（持续忙预算/Boot Fast/旧超时/STmin/FC 确认）；
其余 P1 走 H3/H7/H8 独立提交；P2 登记，不阻塞 CanTp/Dcm 重构。评审报告为只读外部输入，
其“未上板/未穷举”边界与我们的台架证据互补。

## 6. P7 热修 H3 / H7 执行记录（2026-12-11）

> 约束：R1 的 CanTp 重构代理独占 ARM 构建/刷写/台架，本批热修未运行
> `tools/build/build.py`、J-Link、COM4 与台架脚本；编译验证全部用独立 gcc
> 输出到 `build/h3h7/`（未跟踪），或 `-fsyntax-only`。两项验证程序后来已转正
> 进 `src/platform/host/test/` 与 host_build（见 §6.3）。

### 6.1 H3：NvM/Dem 受理后清脏（F-04 / DM-1）

**根因**：`NvM.c` 在 `NvM_WriteBlock()` / `WriteAll` 投递成功时立即清脏，
`Dem.c:574` 在 `NvM_WriteBlock()` 返回 `E_OK` 时清 `s_dirty`。厂商引擎是异步的
（`Nvm_Write()` 只入队，FEE 写/回读在后续 `NvM_MainFunction()` 推进），
受理后失败会让该块再也不会被 `WriteAll` 选中，RAM 最新数据掉电丢失。

**改动文件与逻辑**：

- `src/infras/memory/NvM/NvM.c`
  - 新增每块 `NvM_Generation[]`（RAM 修改代次）与 `NvM_InFlightGen[]` +
    `NvM_InFlightMask`（已受理写的代次快照）；
  - `NvM_WriteBlock()`：受理后 `代次+1`、登记在途并**保持脏**，不再直接清脏；
  - `NvM_WriteAll()`：每投递一块只登记在途，不清脏；游标“投一个、等一个”与
    “受理失败游标不前进”语义保持不变；
  - 新增 `NvM_UpdateCompletedWrites()`，在 `NvM_MainFunction()` 顶部、WriteAll
    推进之前调用：`NvM_PortIsBusy()==false`（队列已排空）后读
    `NvM_PortBlockState()` 最终状态——OK 且 `在途代次==当前代次` 才清脏；
    OK 但代次不等（等待期再改）或失败（NOT_OK/INTEGRITY_FAILED/ERROR）保留脏与代次；
  - `NvM_Port.h`、`NvM.h`、`NvM_Cfg.c`、vendor 源码均未改；`NvM_GetErrorStatus()`/
    `NvM_GetStatus()`/`NvM_GetBlockDataPtrAndLength()` 契约不变。
  - `NvM_JobEnd/JobErrorNotification()` 在本栈无人调用（`NvM_Cfg.c` 给引擎的
    notification 传 NULL），完成判定改用“引擎空闲 + 块最终状态”轮询，语义等价。
- `src/infras/diagnostic/Dem/Dem.c`
  - 新增 `s_writePending`（已提交等结果）、`s_generation`/`s_submitGen`；
  - `Dem_MainFunction()` 改为三段：空闲且无在等 → 提交（只置 `s_writePending`，
    不清脏）；引擎忙 → 等；空闲且在等 → 用 `NvM_GetErrorStatus()` 最终结果判定，
    `NVM_REQ_OK` 且提交后无新修改才清 `s_dirty`；失败/再改保留并下一拍重投；
  - 未引入不存在的回调（Dem 侧没有可用的 NvM 完成回调）。

**Host 断言（前/后）**：`test_nvm.c` 原 **108 passed / 0 failed**；扩展 fake 后端为
“同步成功 / 受理后异步成功 / 受理后异步失败”三种模式，新增用例
I（受理成功、最终失败：脏保留 + 下一次 `WriteAll` 重投 + 成功清脏不再重投）与
J（在途期间同块再修改：旧写成功后不清新修改，下一次 `WriteAll` 重投新内容），
现 **132 passed / 0 failed**（新增 24 条，原 108 条全部保留）。

**独立编译/运行**（未使用 `tools/host/host_build.py`）：

```text
gcc -std=c99 -Wall -Wextra -DUSE_DET \
  -Isrc/infras/memory/NvM/include -Isrc/infras/memory/NvM \
  -Isrc/infras/memory/MemIf/include -Isrc/infras/system/Det/include \
  -Isrc/infras/common/include -Isrc/platform/include -Iproject/cvm0146_evb/config \
  src/platform/host/test/test_nvm.c src/infras/memory/NvM/NvM.c \
  -o build/h3h7/nvm_test.exe   # exit 0
build/h3h7/nvm_test.exe        # -- nvm: 132 passed, 0 failed
```

`gcc -fsyntax-only` 单编 `NvM.c`、`Dem.c` 均 exit 0（`Dem_StorePassed` 的
unused-parameter 为既有警告，已在收尾时显式忽略）。Dem 脏标志时序的独立验证
（真编 `Dem.c` + NvM 四个 API 的 stub，**10 passed / 0 failed**：最终成功才清；
失败后下一拍重投；提交后写完成前又修改则保留并重投）已转正为
`src/platform/host/test/test_dem.c`，由 host_build 的 `dem` 套件执行，见 §6.3。

**未验证项 / 残余风险**：

- 厂商引擎的 immediate-write 失败会走 `NVM_WRITEFSM_NORMAL` 回退（把数据写回
  RAM 块并把外部状态置 OK），此时轮询无法区分“真落盘”和“仅回写 RAM”。这是
  vendor 内部路径，本批不改 vendor；若该路径在台架上被观察到，需要在
  `NvM_Port` 增加“本次作业结果”查询（会动 `NvM_Port.h` 接口，留待评审）。
- Dem 持续失败时每 10 ms 重试一次（无退避），依赖 FEE 底层对持续擦写失败的自保护；
  台架掉电/FEE 错误注入未验证。
- `NvM_GetStatus()` 未把“包装层在途但引擎刚排空”的那一拍计入 BUSY；此时脏位仍由
  包装层保留、`WriteAll` 会重投，功能安全上无损，但若上层用“IDLE 即全部落盘”做
  更严格断言，需在台架确认下电时序。

### 6.2 H7：CanIf OFFLINE / TX_OFFLINE 回调隔离（第二轮评审 P1）

**SWS 依据**（本地 `doc/AUTOSAR-CP_R25-11官方资料/AUTOSAR_CP_SWS_CANInterface.pdf`，
pypdf 提取）：

| 条款 | 页码 | 要求 |
|------|------|------|
| SWS_CANIF_00137 | 79 | `CanIf_PduModeType`：OFFLINE=收发全关；TX_OFFLINE=只关发送、接收使能；TX_OFFLINE_ACTIVE=发送离线模拟、接收使能；ONLINE=全开 |
| SWS_CANIF_00073 | 59 | 切到 OFFLINE：拒绝 `CanIf_Transmit`、清发送缓冲、**禁止**上层 RX indication 与 TX confirmation 回调 |
| SWS_CANIF_00489 | 60 | 切到 TX_OFFLINE：拒绝发送、清发送缓冲、**禁止** TX confirmation、**使能** RX indication |
| SWS_CANIF_00075 | 60–61 | 切到 ONLINE：使能发送、RX indication、TX confirmation |
| SWS_CANIF_00072 | 61 | TX_OFFLINE_ACTIVE 的“模拟发送成功”需 `CanIfTxOfflineActiveSupport=TRUE`，在 `CanIf_Transmit()` 内同步调确认 |
| SWS_CANIF_00864 | 59 | 初始化时所有通道进入 OFFLINE |

**模式矩阵（本工程实现）**：

| PDU 模式 | ① 发送请求 | ② 向上层 TX confirmation | ③ 向上层 RX indication |
|----------|-----------|--------------------------|------------------------|
| OFFLINE | 拒绝 `E_NOT_OK` | 丢弃 | 丢弃 |
| TX_OFFLINE | 拒绝 `E_NOT_OK` | 丢弃 | **允许** |
| TX_OFFLINE_ACTIVE | 按 TX_OFFLINE 拒绝（未启用模拟发送配置） | 丢弃（真实总线不该有该模式确认） | **允许** |
| ONLINE | 允许 | 上报 | 允许 |

**改动文件与逻辑**：`src/infras/communication/CanIf/CanIf.c`（未改 `CanIf.h` 公共
API/配置 ABI，未改 `CanIf_Cfg.c/h`）：

- `CanIf_RxDispatch()`：模式为 `CANIF_OFFLINE` 时直接返回，不调 `rxInd`；该函数是
  同步分发与 RX 池分发的唯一汇聚点，因此也覆盖“入池后模式才切 OFFLINE”的窗口；
- `CanIf_RxIndication()`：校验后、入池/回调前提前丢弃 OFFLINE 通道的帧（避免占用
  RX 池），TX_OFFLINE/TX_OFFLINE_ACTIVE 不受影响；
- `CanIf_TxConfirmation()`：仅 `CANIF_ONLINE` 允许上报 `txConfirm`；OFFLINE
  （SWS_CANIF_00073）与 TX_OFFLINE（SWS_CANIF_00489）丢弃。**在途 TX 的晚到确认
  策略**：切模式前已交给硬件的帧可能仍发出、之后才产生确认，同样丢弃；上层恢复
  依赖自身超时（CanTp N_As/N_Cr、PduR 确认管理），不补报确认，避免与 SWS 冲突；
- `CanIf_SetPduMode()`：切离 ONLINE 时清 TX 池（SWS_CANIF_00073/00489 的
  “clear transmit buffers”，原实现保留）；RX 池不清——OFFLINE 时由分发检查丢弃，
  TX_OFFLINE/TX_OFFLINE_ACTIVE 时接收仍应放行；补注释说明策略；
- `CanIf_TransmitOne()` 的模式判断保持“仅 ONLINE 受理”，TX_OFFLINE_ACTIVE 按
  TX_OFFLINE 处理并注释 SWS_CANIF_00072 的配置前提。

**独立编译/行为验证**（无硬件，未用 `tools/build/build.py`）：

- `gcc -std=c99 -Wall -Wextra -fsyntax-only` 编 `CanIf.c`（App 配置，无 `USE_CANSM`）
  与 Boot 配置（`-DUSE_CANSM -DUSE_DET`）均 exit 0；仅既有 unused-parameter 警告；
  真实项目配置 `project/cvm0146_evb/config/CanIf_Cfg.c` 同样 `-fsyntax-only` exit 0；
- `src/platform/host/test/test_canif.c`（已转正进 host_build）：真实 `CanIf.c` + fake 配置
  + stub Can 驱动，池大小 0（同步路径）**35 passed / 0 failed**；
  `-DCANIF_RX_PACKET_POOL_SIZE=2 -DCANIF_TX_PACKET_POOL_SIZE=2`（排队路径，链接
  `mempool.c`）**43 passed / 0 failed**。覆盖：四模式矩阵、TX_OFFLINE 仍收、
  在途 TX 晚到确认丢弃、切 OFFLINE 后 RX 池帧丢弃、切 OFFLINE 清 TX 池不补发旧帧、
  DET 参数错误（`USE_DET` 下）。套件名 `canif` / `canif_pool`，证据见 §6.3。

**台架待验证项（R1 释放台架后执行，必须回归）**：

1. **m2 pdu offline/online**：`can offline` / `can online` 后，RX 是否按矩阵停/开；
   OFFLINE 期间 TX 拒绝，TX_OFFLINE 期间仍能收；
2. **can_restart / BusOff 恢复**：bus-off → CanSM 置 TX_OFFLINE → 恢复 ONLINE；
   重点看 CanTp 在途发送的确认被丢弃后，N_As/N_Cr 超时是否按预期收尾、恢复后
   能否正常重发（不能被误判为永久卡死）；
3. **m3 诊断**：0x7E0/0x7E8 在 OFFLINE/ONLINE 切换时的收发与确认；
4. **m23 全量回归**：确认无新增超时/丢帧；对照 `git status --short` 无 CanIf 配置改动。

**风险 / 影响面**：TX confirmation 的丢弃只发生在非 ONLINE 模式，属 SWS 要求；
若上层（CanTp、PduR Com、CanNm）在 TX_OFFLINE 期间依赖确认推进，会观察到超时而非
假确认——这是正确的失败路径，但台架必须确认其能恢复。RX 丢弃仅发生在 OFFLINE
（默认初始化态、Shell `can offline`），因此 M2 的 pdu offline/online 用例结果会
“变正确”而非回归。另：SWS_CANIF_00865/00866（SetControllerMode SLEEP/STOPPED、
BusOff 时由 CanIf 自动改 PDU 模式）不在本次范围，当前由 CanSM 显式设置 PDU 模式，
登记为后续项。


**R1 落地（2026-12-11）**：§5.1 的 5 条 CanTp 条目与 F-06 已全部修复，证据见
[CanTp与Dcm重构方案（CVA参考）.md](../设计评审/CanTp与Dcm重构方案（CVA参考）.md)
的“R1 落地记录”：CanTp 内核重构（持续忙预算/超时边界/STmin 时基/长度与容量校验/
BUSY→WAIT/FC 失败确认/`USE_CANTP_CRITICAL` 真实开关）、Boot 补 Fast 调度、
Host `cantp` 450 断言全绿、静态 15/15、`tool.py drift` 16/16、三镜像构建与台架/刷写链路验收。
DM-5 已在 R2 闭环（Dcm 四个 PduR 回调加临界区 + SID 快照）；另在 R2 台架发现并修复“长挂起 S3 未暂停导致 Boot 刷写中途退出”的回归。

### 6.3 证据转正与收尾（2026-12-11）

- **H7 CanIf 用例转正**：`build/h3h7/test_canif.c` → `src/platform/host/test/test_canif.c`，
  纳入 `tools/host/host_build.py` 的 `canif`（池 0，35 断言）与 `canif_pool`
  （RX/TX 池各 2，43 断言，链接 `mempool.c`）两个套件；两个套件都带 `-DUSE_DET`。
- **H3 Dem 用例转正**：`build/h3h7/test_dem.c` → `src/platform/host/test/test_dem.c`，
  新增 `dem` 套件（10 断言，真编 `Dem.c` + NvM stub）。
- **告警清理**：`CanAc.c` 补 `<string.h>`；`CanSM_ControllerModeIndication` 用循环索引
  判定控制器存在，删掉只在 DET 打开时才被使用的 `found`；`ComM_NoComRequestPending`
  删除未用 `ret`；`Dem_StorePassed` 显式忽略 `channel`；`Dcm.c` 的两个主函数原型
  已在 R2 并入 `Dcm_Priv.h`。干净构建剩余 vendor `fee_sector.h` 布尔自增（App/Boot）
  与 SDK `flexcan_drv.c` 未初始化告警（Boot）两条，登记不改。
- **验证**：host **20/20**、静态 15/15、App/AppB/Boot/no-shell rc=0；干净构建自有代码 0 告警。
- **roadmap 退役**：删除 `doc/roadmap.json` 与 `doc/like_as_development_roadmap.html`；
  历史验收记录与设计评审中的旧引用按“历史快照不追改”保留。

### 6.4 H2 / H6 收尾（2026-12-11）

- **H2 Com 接收快照**：`comReceiveSignal` 把"读更新位 + 取信号字节"放进同一个
  `EnterCritical/ExitCritical`：数值信号拷 ≤9 B 栈快照、解锁后换算；UINT8N/OPAQUE
  在锁内直拷调用方缓冲（不设 9 B 上限）。`Com_RxIndication` 的 ISR 侧写入不再需要加锁，
  读侧关中断上界从"整个解包"降到"一次小 memcpy + 位操作"。
  Host 新增 `com_snapshot` 套件（P3 后 33 断言）：用可注入的临界区 stub 在入口/出口投递另一帧，
  覆盖小端/大端跨字节、绝对位号（BitPosition=12）、更新位一次性、OPAQUE 8/80 位、
  raw 超长防御与信号组加锁；
  变异测试确认"删快照""删临界区""更新位在锁外读/清""锁内 return 跳过退出"
  "raw 拷贝出锁""raw 恢复 9 B 上限"都会变红。
- **H6 a4 沙箱**：`a4_gen_check.py` 在 `tools/`+`project/<name>/` 的临时副本里连跑两遍
  生成，原树只读；`--self-test` 在副本里预置漂移，要求 C1 判红且该文件哈希不变。
  独立审计比对 14 个产物的 sha256+size+mtime，5 次运行前后全同；同时修掉脚本自身
  `__pycache__` 写入与 `ignore_patterns("build")` 误排 `tools/build/` 两处残留。
- **验证**：host **22/22**（com_snapshot 33、port_dio 85）、静态 15/15（a4 6 项）、
  四镜像 rc=0 且零告警；`a4 --self-test` 退出 0。

### 6.5 H4 / H8 / Com P3 收尾（2026-12-11）

- **H4 增量发布**：`build.py` 把 `LIKEAS_REPRODUCIBLE` / `LIKEAS_SOURCE_DATE_EPOCH`
  作为 CMake cache 变量传入，`likeas_image.cmake` 再落成编译宏；模式或 epoch 变化
  即改变命令行，Ninja 自动重编。App 实测 dev→rep→rep→dev 的编译数
  164→164→0→164；两个宏不被源码引用，payload 口径不变。
- **H8 Port/Dio**：Dio 组读改为"先与 mask 再右移"，组写按组内通道逐位写、组外不读不写；
  平台补 `PortAc_SetPinDirection`（只写 MUX/方向、不碰 PDOR），
  `Port_SetPinDirection`/`RefreshPortDirection` 改走它，刷新保持运行期输出电平，
  运行期改向脚按 SWS_Port_00061 排除（运行期位图，无配置 ABI 变更）。
  Host `port_dio` 85 断言；HEAD 版 Port/Dio 同一用例 55/30 红。
  遗留：组内多位非原子、DET 关闭时组参数不校验、`Port_SetPinMode` 仍整脚初始化。
- **Com P3**：raw 拷贝前校验 `BitSize>>3` 不超过所属 IPdu 长度；信号组拷贝加短临界区；
  `Com.h` 写明"只保证单次调用内同帧"。`com_snapshot` 增至 33 断言，
  删防御/删锁都能变红。
- **验证**：host 22/22、静态 15/15、App/Boot/no-shell rc=0（仅 vendor/SDK 两条既有告警）。

### 6.6 R3 验收记录（2026-12-11）

> 基线 `7716715`；四镜像以 `--reproducible --source-date-epoch 0` 构建；台架 COM4 + Kvaser 双通道。

**构建与 payload**

| 检查 | 结果 |
|---|---|
| 开发构建后直接 `release_build --twice`（无 `--clean`） | 第一轮四镜像全重编，第二轮清理重建，四行 SAME（H4 判据） |
| `release_build --twice --clean` | 四行 SAME，rc=0 |
| payload（Com TX 修复前） | App 255,352 B、AppB 255,352 B、App-no-shell 209,440 B、Boot 54,148 B（P6 基线 251,248 / 251,248 / 204,912 / 51,916） |

**台架**

| 项 | 结果 |
|---|---|
| `full_suite --twice` | 第 1 遍 19 PASS / 1 FAIL，第 2 遍 20 PASS；唯一不一致是 `com_retry` |
| `com_retry_check` 单独重跑 5 次 | 5/5 PASS（R5 min=1，max 22–24） |
| 重复帧定位 | 追踪显示是 `can ctrl start` 后约 10.5 ms 的第二帧同 cnt（首帧 47 才是停用前旧值）；机制见 §6.7，不是队列旧帧 |
| `uds_flash --verify`（AppB→slot B、App→slot A） | 两次均 verify OK；复位后 boot 分别跳 B/A |
| `boot_accept` | **SKIP（环境受限）**：脚本硬编码 J-Link 路径且依赖 IAR CSpyBat，本机未安装；刷写链已由 `uds_flash --verify` 覆盖 |
| H2 延迟实测（`mem clear` + 10 s 窗口，3 次） | 空闲 tick late max 0 µs、bsw max 586 µs；CAN1 100 ms 报文 + 每秒 ~10 次 `com sig` 负载下 tick late max **73 µs**、bsw max 694 µs（判据 ≤500 µs） |

**当时结论**：R3 暂记条件通过。`com_retry` 的首遍失败随后定位到 Com TX 重试路径
（不是台架陷阱），修复与复验见 §6.7；在修复前不宣称"两遍全绿"。


### 6.7 Com TX 重复帧修复与 R3 复验（2026-12-11）

**根因**（`Com.c`）：周期路径 `Com_MainFunctionTx` 发送成功后没有清 `bTxRetry`；
Fast 重试 `Com_MainFunctionTxFast` 成功后又没有重装周期 `timer`。两条路径只要
在相邻两拍先后发送同一 Com 缓冲，计数器（100 ms 才更新）不变 → 总线上同 cnt 重复帧。
R3 中 `com_retry` R5 偶发 `min=0`，追踪 10 次复现 4 次，重复帧总在 `can ctrl start`
后约 10.5 ms。

**修复**：周期路径成功时清 `bTxRetry`；Fast 重试成功时重装 `CycleTime` 并清 `bTxRetry`。
Host `com_pack` 补“Fast 重试成功 → timer 重装”断言（195 条）。

**复验（按改动范围）**

| 项 | 结果 |
|---|---|
| host | 22/22（com_pack 195、com_snapshot 33、port_dio 85） |
| `com_retry_check` 连续 10 次 | **10/10 PASS**（R5 min=1，max 21–24；修复前 4/10 复现重复帧） |
| `m10_check` | **22/22**（0x200/0x500 周期、心跳、NM、诊断回归） |
| `full_suite` 修复后第 1 遍 | **20/20 PASS**（704.3 s）；第 2 遍按精简验证原则未跑完 |
| 四镜像 payload（修复后） | App 255,376 B、AppB 255,376 B、App-no-shell 209,464 B、Boot 54,148 B，两轮 SAME |

**R3 结论**：通过。构建/可复现、刷写链、H2 延迟、Com 重试均有针对性证据；
全量两遍的第二遍未复跑，由 `com_retry` 10/10 + `m10` 22/22 覆盖同一风险面；
归档发布前如需"两遍全绿"仍应补跑一次 `full_suite --twice`。
