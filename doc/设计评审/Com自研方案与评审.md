# Com 自研方案与评审（P3.5）

> 日期：2026-12-10 ｜ 基线：`main` @ `e65f85b` ｜ 提交：`9eefb51`
> 范围：`src/infras/communication/Com/{Com.c, Com_Priv.h, include/Com.h}` + 删除
> `src/infras/libraries/stdbit/`、`src/infras/shell/include/shell.h`

## 1. 背景与约束（事实）

- 重写前 Com 是 SSAS 上游代码（`Com.c` 1035 行），但**配置表是本地生成物**：
  `config/Com_Cfg.c` 17009 行、382 条信号、42 条 I-PDU、2 个 I-PDU 组，按位置初始化。
- 三套句柄编号并存且形状相同：Com IPdu 下标（0..41）、PduR 路径号（0..49）、
  CanIf PDU 号（TX 2,6..11；RX 23..56）。`Com_RxIndication/Com_TxConfirmation`
  收的是 **Com IPdu 下标**，`Com_IPduTxConfigType.TxPduId` 是 **PduR 路径号**。
- 实际启用的机制只有：周期 TX + 组门控 + RX 帧拷贝/位解包 + 更新位（全配置
  `NOT_USED`）+ 发送失败 Fast 重试 + CANTEST 两条信号的接收超时。
  事件/直接发送、TOS/偏移、E2E、信号组业务、TP PDU 均未启用。
- 关键约束：**不能改配置表 ABI**。改字段名/顺序/条件编译分支不会编译报错，
  只会让整张表静默错位；P4 生成器接管前布局冻结。

## 2. 三方评审结论：可行

| 材料 | 结论 |
|---|---|
| SWS Com（R25-11，259 页，302 条义务提取） | 最小必须集 = Init/DeInit/主函数/Rx/Tx、Send/ReceiveSignal + 更新位 + 字节序/符号扩展、组启停、PduR 回调；Dcm 通信控制在 SWS_Com 无专用条款（现实现是 vendor 扩展）；大 PDU/元数据/E2E/网关可裁 |
| XMen Com（LGPL，仅行为参考） | 可借鉴"状态位 + 计数器分离、发送前置 Transmitting、中断只拷帧/主函数解包、更新位贯穿收发与 DM"；其配置头未公开，不能当模板；本项目**不引入**发送队列/TMS/网关/多分区 |
| 仓库契约 | 现有 ABI、台架字符串与调用面清单；风险点：位置化初始化、三套句柄、更新位一次性读清、Timeout=0 表示不监控、组停止不清缓冲、2 拍端到端时序 |

## 3. 方案与实现

1. **只重写三件套，配置 ABI 冻结**：`Com_Priv.h` 保持字段名/顺序/`#ifdef` 分支
   （`USE_SHELL` 的 `name`、`COM_USE_SIGNAL_UPDATE_BIT` 的 `UpdateBit`、
   `COM_USE_MAIN_FAST` 的 `bTxRetry`、`Com_SignalTxConfigType` 的 `dummy`）。
2. **位打包/解包自实现**：按原 `Std_Bit` 语义在 `Com.c` 内实现大端（MSB-first）/
   小端（LSB-first）/单 bit 操作，保持 1..32 位信号、有符号扩展、更新位行为；
   由 m10（信号值）与 m23（8 字节整帧精确相等）对账。删除 stdbit 模块。
3. **发送**：周期定时器按 10 ms 主函数拍；到期 `PduR_ComTransmit`；成功重装
   `CycleTime` 并清信号更新位；失败时 `COM_USE_MAIN_FAST` 下置 `bTxRetry`
   由 1 ms 主函数立即重发（`com_retry` 的 R5 指纹）。
4. **接收**：`Com_RxIndication` 只做长度/组/DCM 门控 + 帧拷贝 + 超时重装；
   信号在 `Com_ReceiveSignal` 解包；信号超时动作 REPLACE/SUBSTITUTE 直接改写
   帧缓冲（m10 的 0xEE/0 观测路径）。
5. **组/DM/Dcm**：`Com_IpduGroupStart(initialize)` 用初值重刷缓冲并装
   FirstTime/FirstTimeout；停止只清位图；`Com_Enable/DisableReceptionDM` 与
   `Com_DcmCommunicationControl` 保留 vendor 扩展语义。
6. **删除死代码**：Com 内 shell 调试命令（无消费者）、`Std_Bit` 库（仅 Com 使用）。

## 4. 明确接受的偏差（与 R25-11 的差异）

| # | 偏差 | 说明 |
|---|---|---|
| 1 | 无事件/直接发送、无 TOS/MDT/重复次数 | 现有配置与业务不使用；保留周期 + 组门控 + Fast 重试 |
| 2 | 更新位语义 | 全配置 `NOT_USED`；实现按"读清、发送成功后清"保留 |
| 3 | 信号组 API | 项目未配置信号组；接口保留历史 shadow 方向语义，未按 SWS 重做 |
| 4 | `Com_GetStatus` 恒返回 `COM_INIT` | 项目未在运行期反初始化；`Com_DeInit` 仅清组/DCM 状态 |
| 5 | `Com_TriggerIPDUSend` 失败吞成 E_OK | 历史行为，避免 trigger 失败改变调用方状态机；主函数路径仍按失败重试 |
| 6 | `Com_DcmCommunicationControl` | R25-11 无此 API 条款，属 vendor 扩展；保留以兼容 Dcm 0x28 规划 |
| 7 | TP 回调保留但无 Com TP 配置 | PduR 未挂 Com TP；接口保留，不参与台架 |
| 8 | 帧拷贝长度 | `SduLength` 直接拷贝到 PDU 缓冲（最小长度校验），与历史一致 |

## 5. 验证矩阵（全部通过）

| 项 | 结果 |
|---|---|
| 三镜像构建（App/AppB/Boot） | rc=0 |
| 静态回归 `regress_comm.py --static-only` | 15/15 |
| 生成物幂等 `a4_gen_check.py` | 7/7 |
| m10（信号/周期/超时/组） | 22/22 |
| m23（CAN1 矩阵整帧精确对账） | 24/24 |
| a9_biz（端到端 pack/unpack、健康度） | 18/18 |
| can_tx_all（12 个 TX 邮箱周期） | 12/12 |
| com_retry（发送失败重试） | 5/5 |
| m9（NM/组状态链路） | 26/26 |
| m2（CanIf/MCAL 39 项） | 39/39 |
| license_check | 通过；AS 派生 57 → 51（仅剩 `tools/generator/`） |

## 6. 遗留与下一阶段（P4）

`config/Com_Cfg.c/.h` 仍由 `tools/generator/`（GPL 派生）生成，是最后 51 个 AS
派生文件的来源。P4 用 `tools/new_config_tool/` 接管 CanIf 剩余 C 配置 + Com
配置生成，切换 `config.py`/`a4_gen_check.py` 后删除 `tools/generator/` 与
`asar.py`，账本归零。
