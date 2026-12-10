# P6b-1 CanSM：bus-off 后 `TX_OFFLINE` 不自愈修复

> **编写**：p6-cansm ｜ **日期**：2026-12-10 ｜ **范围**：`src/infras/communication/CanSM/`、
> 新增 `tools/bench/busoff_recover_check.py`
>
> **结论前置**：缺陷已复现并修复。根因不是"某个状态跳不出去"，而是 **PDU 模式只在
> 状态跳变时写一次**：bus-off 回调把 CanIf PDU 模式置 `TX_OFFLINE` 后，只要后续恢复
> 与手动 `can ctrl stop/start` 交叉、或状态机已回到 `FULLCOM` 稳态，就再也没有代码把
> 模式改回 `ONLINE` —— 表现为 `pduMode=1`、`ctrlMode=1`（STARTED）、总线正常但板子
> 永久只收不发。修复后稳态会重新核对并施加"请求的通信模式"对应的 PDU 模式。

## 1 缺陷与复现

### 1.1 原始记录

`doc/设计评审/通信栈回归基线.md` §5 与 `doc/roadmap.json`（模块 3 CanSM 任务证据）登记：

> bus-off 之后 PDU 模式可能停在 `TX_OFFLINE`：即使 ACK 已恢复、控制器
> `ctrlMode=STARTED`，`can` 仍报 `pduMode=1`，所有发送失败。怀疑 CanSM 的 BOR
> 状态机与"手动 `can ctrl stop/start`"交叉后无法回到 FullCom。

### 1.2 为什么"关掉 Kvaser 让 CAN0 bus-off"在本台架不成立

按 roadmap 给的步骤先做真实注入：Kvaser ch0 关闭（丢 ACK）8~10 s，然后读
`can regs`。**CAN0 不会进入 bus-off**：

```
断 ACK 时 pduMode=3 ctrlMode=1 TEC/REC/FLT/BOFF=(132, 0, 1, 0)
```

`TEC` 到 128 附近就停住、`FLTCONF=1`（error passive）、`BOFFINT=0`，bus-off 串口计数 = 0。
原因是协议决定的（ISO 11898-1 §7.1.3）：**error passive 下 ACK 错误不再累加 TEC**，
单节点实验室"断 ACK"最多把 TEC 顶到 128，物理上造不出 TEC>255。本项目 M5 已在
`doc/历史验收记录.md`「M5 的三个硬事实」① 记录同一结论。

因此本任务的台架用例分两级注入（都可复现、可证伪）：

1. **B1（真实链路）**：Kvaser 关闭 8~10 s 再恢复 —— 验证"断 ACK → 恢复"不破坏
   请求模式，并**记录** bus-off 计数（预期 0，原因同上）；
2. **B2/B3（故障注入）**：用 J-Link 写板级 RAM，把 bus-off 回调的可见副作用
   （`bBusOff=1` + CanIf `PduMode=TX_OFFLINE`）与"恢复被交叉打断后残留的
   `TX_OFFLINE`"分别注入。B2 驱动真实 BOR 状态机（RESTART_CC→TX_OFF→E_TX_ON），
   B3 直接复现缺陷症状。

### 1.3 复现证据（修复前固件，HEAD）

修复前先跑一次新用例（`--cycles 1`）：

```powershell
python tools/bench/busoff_recover_check.py --port COM4 --cycles 1 --ack-off-seconds 8
```

```
  [ OK ] 循环 1/1 B0 基线 ONLINE + 0x123/0x500 在发   (pduMode=3 ctrlMode=1 0x123=3 0x500=6)
  [ OK ] 循环 1/1 B1 断 ACK 8s 后恢复 ONLINE + 收发   (bus-off=0 次；断 ACK 时 pduMode=3 ctrlMode=1 TEC/REC/FLT/BOFF=(132, 0, 1, 0)；恢复 pduMode=ONLINE 用时 0.13s)
  [ OK ] 循环 1/1 B2 bus-off 事件注入后恢复 ONLINE + 收发   (控制器重启后 ONLINE 用时 0.12s，收发恢复用时 0.05s；交叉启停回显 有)
  [FAIL] 循环 1/1 B3 残留 TX_OFFLINE 自愈回请求模式   (注入回读={536871808: 1}；自愈用时 超时；收发恢复 超时；交叉启停后 pduMode=1 ctrlMode=1)

4 项，通过 3，失败 1
```

B3 注入后 3 s 内 `pduMode` 一直是 1、`ctrlMode=1`，再交叉 `can ctrl stop/start`
也不恢复；1 s 窗口内只有 6 帧（注入前排队），此后总线无本节点发送。这正是
"ACK 恢复、控制器 STARTED 也不自愈"的现场。

## 2 根因

CanSM 对 CanIf 的 PDU 模式是"跳变时写一次"：

- `CanSM_ControllerBusOff()`（bus-off 回调）立刻 `CanIf_SetPduMode(TX_OFFLINE)`；
- 正常恢复由 `CANSM_SS_TX_OFF` 结束时的 E_TX_ON 写回 `ONLINE`；
- 但 `CANSM_SS_NO_BUS_OFF`（稳态 `FULLCOM`）的 else 分支只写注释"正常在线"，
  **不核对实际 PDU 模式**。

于是只要出现"状态机已停在 `FULLCOM` 稳态、PDU 模式却是 `TX_OFFLINE`"的交叉，
就没有任何后续跳变会再写 PDU 模式：

| 交叉路径 | 结果 |
|---|---|
| bus-off 回调置 `TX_OFFLINE` 后恢复被手动 `can ctrl stop/start`、或状态机提前回到 `FULLCOM`，恢复序列的 TX_OFF→E_TX_ON 没机会跑 | 停在 `FULLCOM` + `TX_OFFLINE` |
| BOR 与 `SILENTCOM_BOR` 交叉后显式写模式缺失（旧实现依赖"控制器重启后 CanIf 默认 TX_OFF"的隐含假设） | 模式与实际请求不一致 |

这与 SWS 的通信效果要求不符：`E_FULL_COM`/`E_TX_ON` 要求请求 FULL 时施加
`CANIF_ONLINE`（被动模式 `CANIF_TX_OFFLINE_ACTIVE`，`@SWS_CanSM_00539/00647/00516/00648`），
`E_FULL_TO_SILENT_COM` 要求静默时 `CANIF_TX_OFFLINE`（`@SWS_CanSM_00541`）；
SWS 也允许在需要时读取实际 PDU 模式（`@SWS_CanSM_00656`：`CanIf_GetPduMode`）。

## 3 修复（`src/infras/communication/CanSM/CanSM.c`）

1. **新增 `CanSM_TargetPduMode()`**：按 `requestedMode` + `s_ecuPassive` 求出目标模式
   （FULL→`ONLINE`/`TX_OFFLINE_ACTIVE`，SILENT/NO→`TX_OFFLINE`）。
2. **新增 `CanSM_EnsurePduMode()`**：`CanIf_GetPduMode` 读实际值，与目标不一致就
   重新 `CanIf_SetPduMode`（`@SWS_CanSM_00656`）。
   - `CANSM_SS_NO_BUS_OFF` 的"正常在线"分支每 10 ms 核对一次 → **TX_OFFLINE 不再粘滞**；
   - `SILENTCOM` 的保持分支每 10 ms 核对一次 → 静默态不会被人为改回 ONLINE。
3. **`CANSM_SS_TX_OFF` 完成时（E_TX_ON）按请求模式施加**，而不是无条件 `ONLINE`：
   恢复期间 ComM 若已改请求 SILENT/NO，直接按 `E_FULL_TO_SILENT_COM` 进
   `SILENTCOM`，避免"先上线再下线"的窗口。
4. **`SILENTCOM_BOR` 退出时显式写 PDU 模式**：请求 FULL → 施加 FULL 模式并回
   `FULLCOM`（E_FULL_COM）；请求静默/关闭 → 显式 `TX_OFFLINE` 后回 `SILENTCOM`
   （7.2.21 E_TX_OFF / `@SWS_CanSM_00541`），不再依赖 CanIf 的隐含默认值。
5. **`CanSM_StartBusOffRecovery()`** 的恢复期离线从 `CANIF_OFFLINE` 改为
   `CANIF_TX_OFFLINE`：8.6.1.1 明确 CanSM 只使用 `ONLINE`/`TX_OFFLINE_ACTIVE`/
   `TX_OFFLINE`，`CANIF_OFFLINE` 由 CanIf 自行假设。
6. `CanSM_PreFullCom` / `CanSM_SilentCom` 的 FULL 分支改用同一个目标模式函数，
   消除三处重复的被动模式三元表达式。

改动 1 个文件（+106/−16 行），无接口变更、无配置变更。

## 4 新增台架用例 `tools/bench/busoff_recover_check.py`

每个循环依次跑：

| 用例 | 注入 | 判据 |
|---|---|---|
| B0 | 无 | 基线 `pduMode=3`、`ctrlMode=1`，0x123/0x500 在发 |
| B1 | Kvaser ch0 关闭 8~10 s（丢 ACK） | 重新打开后 ≤3 s 回 `ONLINE` + 收发；记录 bus-off 计数/TEC/FLTCONF |
| B2 | J-Link 注入 bus-off 回调副作用（CanSM `bBusOff=1` + CanIf `PduMode=TX_OFFLINE`），交叉 `can ctrl stop/start` | ≤3 s 回 `ONLINE`，0x123/0x500 恢复 |
| B3 | J-Link 只写 CanIf `PduMode=TX_OFFLINE`（复现残留粘滞） | ≤3 s 自愈回请求模式；再交叉启停仍 `ONLINE` |

- 注入地址不写死：从 `App.map` 解析 `CanSm_ChannelContexts` / `CanIf_CtrlContexts`
  的 `.bss` 地址，`bBusOff` 偏移取结构体布局（`CanSM_Priv.h`）。
- 每次注入都回读校验，避免"写失败假通过"；注入前 drain 旧帧，避免"旧帧假恢复"。
- 连续 `--cycles`（缺省 3）循环；任一不恢复即 FAIL（非零退出）。

### 4.1 修复后输出（3 循环）

```powershell
python tools/bench/busoff_recover_check.py --port COM4 --cycles 3 --ack-off-seconds 9
```

```
  [ OK ] 循环 1/3 B0 基线 ONLINE + 0x123/0x500 在发   (pduMode=3 ctrlMode=1 0x123=3 0x500=6)
  [ OK ] 循环 1/3 B1 断 ACK 9s 后恢复 ONLINE + 收发   (bus-off=0 次；断 ACK 时 pduMode=3 ctrlMode=1 TEC/REC/FLT/BOFF=(133, 0, 1, 0)；恢复 pduMode=ONLINE 用时 0.12s)
  [ OK ] 循环 1/3 B2 bus-off 事件注入后恢复 ONLINE + 收发   (控制器重启后 ONLINE 用时 0.12s，收发恢复用时 0.00s；交叉启停回显 有)
  [ OK ] 循环 1/3 B3 残留 TX_OFFLINE 自愈回请求模式   (注入回读={536871808: 1}；自愈用时 0.15s；收发恢复 0.02s；交叉启停后 pduMode=3 ctrlMode=1)
  [ OK ] 循环 2/3 B0/B1/B2/B3 …（同上，自愈 0.12~0.14 s）
  [ OK ] 循环 3/3 B0/B1/B2/B3 …（同上，自愈 0.13 s，TEC 峰值 134）

12 项，通过 12，失败 0
```

修复前 B3 永久停在 `pduMode=1`，修复后 ≤0.2 s 自愈，且 3 循环无累积异常。

## 5 验证矩阵（本次实际执行）

| 项 | 结果 |
|---|---|
| 三镜像构建 `python tools/build/build.py --app=App|AppB|Boot` | App/AppB/Boot 均 rc=0 |
| 刷 App `--app=App --flash` | PASS（J-Link 烧写 + 复位运行） |
| 新用例 `busoff_recover_check.py --port COM4 --cycles 3` | **12/12 PASS**（修复前同用例 B3 FAIL） |
| 静态回归 `python tools/checks/regress_comm.py --static-only` | **15/15 PASS**（`build/regress/run_151012/`） |
| `can_restart_check.py` / `m2` / `m9` / `m11` / `m12` | **未执行：台架 COM4 掉线（见 §6）** |

## 6 未解决风险与限制

1. **台架 USB 串口掉线（环境问题，非代码问题）**：刷完修复版 App 后，板级串口
   CH343 在 Windows 里变成 `CM_PROB_PHANTOM`（“设备未连接”），但板子仍在运行、
   CAN0 正常发 0x200/0x500。`can_restart_check` / `m2` / `m9` / `m11` / `m12`
   都依赖串口 shell，必须**物理重插 CH343 的 USB 线**后补跑。恢复后执行：
   ```powershell
   python tools/bench/can_restart_check.py --port COM4
   python tools/bench/m2_check.py --port COM4 --ch0 0 --ch1 1
   python tools/bench/m9_check.py --port COM4
   python tools/bench/m11_check.py --port COM4 --channel 0
   python tools/bench/m12_check.py --port COM4
   ```
2. **真实 bus-off 无法在此台架自然产生**（ISO 11898-1 §7.1.3）：B2 注入的是
   CanIf→CanSM 回调的可见副作用，不是硬件 BOFFINT 现场。若将来有第二节点/硬件
   短路注入，应补一条"真 BOFFINT → 恢复"用例，把 B1 的注入口换成真实事件。
3. **注入地址依赖结构体布局**：`bBusOff` 偏移 10 与 `CanIf_CtrlContexts` 的
   `PduMode` 偏移 0 取自当前配置/头文件；将来改 `CanSM_ChannelContextType`
   字段顺序或给 `CanIf_CtrlContextType` 增字段时，需同步脚本常量（脚本已注释来源）。
4. **稳态核对每 10 ms 调一次 `CanIf_GetPduMode`**：当前实现是简单 RAM 读，开销
   可忽略；若未来 CanIf 的查询变成非平凡实现，需要评估。
5. 未提交（按任务要求不 commit）；工作区里同期其他改动不属于本任务。


## 7. 后续修正（2026-12-10，fe7c60c）

首版修复在 FULLCOM/SILENTCOM 稳态每拍核对并强制回请求模式，台架 m2 发现
它会覆盖手动 `can pdu offline`（OFFLINE 后 0x123 又被恢复）。收敛方案：
上下文新增 `pduModeRepairTimer`，只在 bus-off 恢复开始/控制器重启
（`CanSM_ControllerModeIndication(STARTED)`）后的 `BorTimeTxEnsured` 窗口内
核对并纠回；窗口外尊重外部 PDU 模式控制。`busoff_recover_check` B3 注入补上
`bBusOff`（真实 bus-off 触发链）后仍 3 循环 12/12；m2 恢复 39/39。
