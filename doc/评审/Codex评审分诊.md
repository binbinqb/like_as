# Codex 评审发现分诊（2026-12-11）

> 输入：[Codex项目评审报告_f3100bc.md](Codex项目评审报告_f3100bc.md)（Verdict: REQUEST_CHANGES，8 条发现）
> 快照：`main @ f3100bc`；本分诊在 `83afe2e` 之后、P7 期间执行。
> 原则：P1 先闭环、P2 排期；不因评审而扩大重构范围，但每条都要有“修复/接受/排期”结论与复验方式。

## 1. 分诊表

| ID | 级别 | 结论 | 动作与验收 | 归入 |
|---|---|---|---|---|
| F-01 CanSM 窗口函数自调用 | P1 | **已修** | `CanSM_ServicePduModeRepair` 误调用自身，改为 `CanSM_EnsurePduMode` + 前向声明；复验：干净构建无 unused 警告、`busoff_recover 2 循环 8/8`、`m2 39/39`、`m3 18/18`、静态 15/15 | P7-H0（本次提交） |
| F-02 Com 短帧长度检查依赖 DET | P1 | **已修（H1）** | `Com_RxIndication` 长度检查改为无条件（DET 只上报）；新增 `test_com_short`（不定义 USE_DET）8 断言；`com_pack`(DET 开) 与 `com_short`(DET 关) 双配置；台架 m10 22/22、m2 39/39、m23 通过 | P7-H1 |
| F-03 Com 接收中断与主循环解包并发 | P1 | 待修（H2，需设计） | 短临界区取一致快照（帧缓冲+更新位），区外解包；Host 构造受控交错（两组帧值），记录最长关中断时间；不改变信号 API | P7-H2 |
| F-04 NvM/Dem 受理后清脏 | P1 | 待修（H3） | 在途块 + 修改代次跟踪，最终写成功才清对应代次；fake 后端增加“受理成功、最终失败”模式；补测再次 WriteAll 与等待期同块再改；保留异步受理 API | P7-H3 |
| F-05 增量发布沿用旧对象 | P2 | 待修（H4） | 把 reproducible 模式/epoch 纳入编译依赖或独立构建目录；验收：普通构建切固定 epoch 后四镜像与归档 SAME | P7-H4 |
| F-06 CanTp STmin 0xF1–0xF9 解为 0 | P2 | 随 R1 修 | 按 ISO 映射保留值/亚毫秒（保证下限，不用 0），Host 覆盖 0、0x7F、0xF1、0xF9、保留值；低分辨率时基向上取整并复核吞吐/超时余量 | P7-R1 |
| F-07 三份 .ld 的 CVA 版权未登记 | P2 | **已修（H5）** | `THIRD_PARTY_NOTICES.md` CVA 位置清单补 `app/linker/*.ld`、`boot/linker/*.ld`；license_check 仍只查 AS 标记的口径已在文档说明 | P7-H5 |
| F-08 a4 检查可能改写现场 | P2 | 待修（H6） | `a4_gen_check` 在临时副本生成/比较，原树只读；预置漂移验证“返回非零且原文件哈希不变”；保留退出码契约 | P7-H6 |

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
| INT-01 Boot 缺 CanTp Fast 调度 | 进 R1 | Boot 主循环补 Fast 调用（与 App 调度组合一致）；Boot 配置验证一次暂时忙恢复 + 非零 STmin 多帧 |
| CanTp 持续忙无限续 N_As | 进 R1 | 等待预算从首次受理起算；持续拒后仅一次失败确认、下一笔可受理；缓存帧不重复取数 |
| WAIT_FC/CF_GAP 旧超时抢跑 | 进 R1 | 状态切换时取消旧截止并装新截止；CTS 临界点用序贯用例验证 |
| STmin 亚毫秒/时基 | 进 R1（F-06） | 保证下限、按实际调度时间；0/5ms/0xF1/0xF9/保留值覆盖 |
| FC 发送确认失败处理 | 进 R1 | 失败确认按方向中止、只通知一次 |
| Dcm 非 owner 回调清状态（DM-5） | 进 R2 | 非 owner 仅拒绝；双通道/交错回调用例 |

### 5.2 另立热修（与 CanTp/Dcm 重构解耦，按 P1 优先）

| ID | 级别 | 处置 |
|---|---|---|
| CanIf OFFLINE 未隔离 RX/TX 回调 | P1 | H7：按各 PDU 模式门控 RX indication/TX confirmation，保留 TX_OFFLINE 收能力；台架模式矩阵 |
| NvM/Dem 受理后清脏（DM-1，同 F-04） | P1 | H3（已排期） |
| CanTp FC 失败/Dcm 其余（DM-3/DM-6） | P2 | 排期或登记 |
| SYS-01 Port_Refresh / SYS-02 Dio 组 | P1（接口复用，当前无业务调用） | H8：最小 Host 用例 + 修复（Dio 组掩码先掩后移；Port 刷新排除可变方向） |
| SYS-03 EcuM 单 user / SYS-04 Can 中断嵌套 / SYS-05 Det 并发 | P2 | 登记：当前单用户/单调用者/串行断言，复用前需补边界校验 |
| CanNm 短帧 CBV / TriggerTransmit 容量 | P2 | H8/H9 排期 |
| DM-2..DM-4 NvM 边界/厂商队列 | P2 | 登记，扩展配置前处理 |
| Host build 依赖 Board 生成物 | P2（文档） | 在 README 标明先跑一次构建；作为交付说明 |

### 5.3 结论

R1 验收必须包含第二轮评审的 CanTp 条目（持续忙预算/Boot Fast/旧超时/STmin/FC 确认）；
其余 P1 走 H3/H7/H8 独立提交；P2 登记，不阻塞 CanTp/Dcm 重构。评审报告为只读外部输入，
其“未上板/未穷举”边界与我们的台架证据互补。

