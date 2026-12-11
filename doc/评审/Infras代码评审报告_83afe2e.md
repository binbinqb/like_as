# like_as BSW 代码评审

**Verdict: REQUEST_CHANGES**

2026-12-11，评审基线 `83afe2e`。交付时 HEAD 已到 `c151f9e`，相对评审基线的 infras 差异仅见 CanSM 恢复窗口一处，仍按提交基线记录其原始问题。覆盖 `src/infras/` 的 188 个跟踪文件，其中 53 个 C 实现、85 个头文件，其余为构建、配置入口及生成说明。通信 52 个文件，诊断与存储 43 个，其他模块和公共设施 93 个。审查按模块覆盖，重点追踪跨模块运行路径和默认配置，附录记录不同模块的验证深度。文件数是范围清单，不代表每条规范、每种变体和每条分支均已验证。

## 1. 判定与整改顺序

本工程已有可构建、可运行 Host 回归的 BCM 原型基础。主要矛盾在于**跨模块状态由谁提交并何时算完成**。CanIf 的模式设置与通知分发分离，CanTp 的超时和重试由两个调度入口共同推进，NvM 的队列受理与物理写入分属不同阶段。正常业务用例跨过这些时间窗口的机会有限，不能代替针对故障条件的验收。

| 顺序 | 问题 | 签收条件 |
|---|---|---|
| 1 | **CanTp 调度和超时**。App 持续忙时重置 N_As，Boot 缺少 Fast 调度。在 App 与 Boot 分别检查实际调度入口，再处理 STmin 单位。 | 持续忙时有界失败且只通知一次，下一笔可受理。暂时忙时原帧不重复取数，能够恢复。对有间隔的多帧验证实际发送时刻。 |
| 2 | **CAN 接收有效性**。CanIf 的 OFFLINE 门控、Com 的短帧和帧快照、CanNm 的 CBV 长度各守一道边界。 | 各模式的收发通知矩阵正确，切换前已排队项有明确处理策略；DET 关闭时短帧不更新业务信号和超时；跨字节读值属于同一帧。 |
| 3 | **NvM 与 Dem 落盘完成语义**。受理、作业失败、重试与修改代次需要在适配层和调用方对齐。 | 模拟受理后失败、在途时再次修改和成功确认；最新数据保持可重试。实际掉电和厂商引擎时序另做台架。 |
| 4 | **CanSM 恢复窗口**。提交基线仍存在自调用，评审期间工作树已出现替换为实际纠正函数的改动。 | 验证晚到的 PDU 模式偏离在窗口内被修复，窗口外人为离线保持。当前未提交改动已消除自调用，尚无这两条行为的复验凭据。 |
| 5 | **对外复用契约**。Dio 通道组、Port 刷新、中断嵌套和多用户接口按实际使用条件处理。 | 先通过非零偏移、输出保持及嵌套屏蔽的最小用例。固定单用户、单客户端或者限定配置能力的接口，给出可执行的边界校验。 |

## 2. App 与 Boot 的 CanTp 调度补充

**INT-01 · P1 · Boot 缺少 CanTp Fast 调度。** Boot 的 UDS 循环只调用普通 MainFunction，App 的 EcuM 周期表同时调用 Main 与 Fast。CanTp 的 `TX_RETRY` 和 `TX_CF_GAP` 在普通入口只做超时处理，实际重发与间隔推进在 Fast 入口。如果 Boot 应答进入这些状态，当前调度只会等到超时，无法正常推进。构建成功只能证明链接完成。建议给 Boot 接入与时间单位相符的统一调度，并使用 Boot 配置验证一次暂时忙恢复和一次非零 STmin 的多帧发送。与 App 持续忙反复续期属于同一调度契约的两个故障条件。[Boot 调度](../../project/cvm0146_evb/boot/src/main.c#L477) · [App 调度](../../project/cvm0146_evb/app/src/runtime/EcuM_Cfg.c#L172) · [CanTp 实现](../../src/infras/communication/CanTp/CanTp.c#L745)

## 3. 参照版本及其用途

- **AUTOSAR CP R25-11** 提供模块接口和行为判据。涉及 CanIf PDU 模式、CanTp 发送终态、CanSM 恢复、NvM 异步结果以及 Port/Dio/EcuM 的具体条款列在分域结果。Shell、内存池和工程构建辅助按本项目接口与调用链评估。[官方资料目录](../AUTOSAR-CP_R25-11官方资料)
- **项目学习资料** 用于核对分层、传输层计时、模式仲裁和存储栈边界。其拟议架构与学习示例以当前源码和生成配置核实。重点对照了通信篇、运行时篇和 Mini-AUTOSAR 分层映射。[学习文档](<../AUTOSAR 学习文档>)
- **EasyXMen 代码** 固定到 `a226845139ee60b8a28a82b9e18d0caccc6abc31`。CanIf 接收门控、Com 接收缓冲的 SchM 临界区、CanTp STmin 微秒区间识别、NvM 完成分支用于核对可行的实现分工。对应位置包括 `BSWCode/CanIf/src/CanIf.c:2491`、`BSWCode/Com/src/Com_RxInternal.c:720`、`BSWCode/CanTp/src/CanTp.c:488`、`BSWCode/NvM/src/NvM_Act.c:1544`。[EasyXMen 代码库](https://atomgit.com/easyxmen/XMen)
- **EasyXMen 文档** 固定到 `f5d7e71e25a81490404e625ebf8a8da955a31490`。参考手册 CanSM/CanSM.rst 第 225–229 行描述模式指示后的恢复及 PDU 上线。NvM/NvM_api.rst 第 154、601 行分别提供状态查询与写请求入口。它们用于实现对照，规范判定以适用的 R25-11 正式条款为准。[EasyXMen 文档库](https://atomgit.com/easyxmen/docs)

## 4. 复现与限制

Windows 10，Python 3.12.10，Arm GNU GCC 10.3.1。命令均以 `python -X utf8` 起始。

| 样本 | 命令 | 退出码／结果 |
|---|---|---|
| 干净提交快照，尚无 Board 生成物 | `tools/host/host_build.py` | 1，9/14。失败项缺少 Rte_Ports.h、IoHwAb_Cfg.h 或 IoHwAb_Cfg.c。 |
| 干净提交快照 | `tools/build/build.py --app=App --reproducible` | 0，链接并生成 App.s19；编译器报告 CanSM 模式纠正函数未使用。 |
| 干净提交快照 | `tools/build/build.py --app=Boot --reproducible` | 0，链接并生成 Boot.s19。 |
| 同一快照，完成 App 构建后 | `tools/host/host_build.py` | 0，14/14。Host 构建脚本依赖 Board 生成物，直接运行的 README 命令应标明前置步骤。 |
| 当时工作树，含未提交 Host 变更 | `tools/host/host_build.py` | 0，15/15。新增 Dcm 共 130 个断言，CanTp 共 325 个断言。 |
| 当时工作树 | `tools/checks/regress_comm.py --static-only` | 0，15/15。 |
| 干净提交快照 | `tools/new_config_tool/tool.py drift` | 0，16 项一致。 |
| 干净提交快照 | `tools/config/config.py check-pdu` | 0，路由索引一致。 |
| 干净提交快照 | `tools/checks/license_check.py --self-test` | 0，6 项断言通过。覆盖脚本约定的扫描范围。 |

没有运行 J-Link、串口或 CAN 台架。源码可证明分支条件与状态更新，现场频率、硬件故障时序、所有厂商掉电路径仍需实测。现有 Host 结果按其编译配置解释。例如 com_pack 的合成配置启用 DET，而默认 App 关闭该宏。历史项目评审中的发布增量和生成器写入副作用可另见前次报告，当前文档聚焦 BSW。[前次项目评审](Codex项目评审报告_f3100bc.md)

本机日志位于 `build/infras_review_*.log`。[提交快照 App 构建](../../build/infras_review_committed_build.log) · [提交快照 Host 复验](../../build/infras_review_committed_host_after.log) · [工作树 Host](../../build/infras_review_host.log) · [静态回归](../../build/infras_review_static.log)

## 5. 通信栈
8 个目录、52 个受控文件（含 CMake/Kconfig）；定位全部模块的公共入口、配置与回调关系，重点审查真实运行链。Host 测试文件在工作区有未提交变化，以下注明对应情况。此域未上板。证据路径以 src/infras/communication 为起点。

|优先级/模块|证据及条件|后果、处置和验收|
|---|---|---|
|P1 CanTp 持续忙不超时|CanTp/CanTp.c:402、440、476 三种帧每次拒绝都重装 N_As，:755–778 Fast 再次调用同一发送函数；:727 只有普通主函数减一。App 的 runtime/EcuM_Cfg.c:172–195 两者都在周期表。官方 CANTransportLayer SWS_CanTp_00075 规定发送确认有最大等待时间。|持续忙且两个调度函数正常运行时，通道可永久停在重试。保留原帧缓存，将等待预算置于首次受理发送请求时，按实际调度组合测试持续拒绝后仅有一次失败确认，再次发送能受理。工作区 test_cantp.c:1472–1482 这项用例只运行 Main，无法证明该组合。函数接口不变。|
|P1 CanIf OFFLINE 回调未隔离|CanIf/CanIf.c:372 写入模式，:476–515 接收不检查模式，:168 附近分发上层；:456–468 晚到的发送确认同样直接上报。官方 CANInterface §7.19.2.1 SWS_CANIF_00073 明确包含 RX indication 和 TX confirmation。EasyXMen 的 BSWCode/CanIf/src/CanIf.c:2491 有接收模式检查，配套文档 CanIf_Functional.rst:98–103 明确四种模式。|控制器仍 STARTED 而 PDU 模式已 OFFLINE 时，上层可继续收到通知。按各模式分别门控接收与确认，同时覆盖排队后切换模式；保留 TX_OFFLINE 的接收能力。现有只观察发送停下的用例无法证明接收隔离。|
|P1 CanSM 恢复窗口失效（历史 F-01，仍在）|CanSM/CanSM.c:108–119 窗口递减后自调用，无人调用 EnsurePduMode；正常 BOR 完成分支 :391 附近独立设置目标模式。|窗口无法修复晚到偏离。把窗口内操作改为每拍核对一次，在正常恢复写入之后单独检验；同时验证窗口外人工模式持久。|
|P1 Com 默认固件短帧检查失效（历史 F-02）|Com/Com.c:726–751 长度门禁放入 DET_VALIDATE，DET 关闭后仍按固定 PDU 的配置长度复制并刷新超时。|将长度拒收做成常驻逻辑；同一测试在目标配置和 DET 开启配置分别运行，比较信号与超时。|
|P1 Com 接收快照一致性（历史 F-03，条件性）|Com/Com.c:55、307、751 分字节读与整帧覆盖；默认 CanIf 接收同步，平台 CanAc.c:630 在 ISR 向上分发。|跨字节信号可能拼接两代值；需临界区内短快照或等效一致性措施，测量最大关中断时间；发生率未实测。|
|P2 CanNm 短帧复用旧控制位|CanNm/CanNm.c:678–702 短帧只覆盖前缀，继续从固定 CBV 位置解析；app/config/CanNm_Cfg.c:104、128 当前 CBV 在第二字节且节点检测启用。|此前消息 CBV 含重复请求时，后续不足两字节消息可触发重复消息状态或通知。先检查实际长度是否覆盖必需字段，再允许更新缓存、标志、定时器；配对用例检查短帧不能继承旧 CBV。|
|P2 CanTp STmin 时基|CanTp/CanTp.c:147–155 的亚毫秒值折为 0；:646–647、785–791 按 Fast 调用次数递减毫秒数，而 App runtime/EcuM_Cfg.c:190–195 明确 Fast 也在 10 ms 表中。|前者无法保证亚毫秒最小间隔，后者让 5 ms 等待消耗五个 10 ms 调度拍，在较紧超时窗口下影响吞吐。用实际经过时间控制发送间隔，对 0、5 ms、亚毫秒分别核对应用调度时间线。|
|P2 CanTp 接收侧 FC 确认丢失失败结果|CanTp/CanTp.c:137 接受发送 FC 后 fcPending 加一；:611–618 先减计数返回，随后才检查 E_NOT_OK。SWS_CanTp_00355 要求失败确认中止会话。|失败 FC 到达时接收可能继续等 CF 直到 N_Cr。按确认所属方向做失败通知并结束接收，验证只通知一次。当前 CanIf.c:466 上报固定 E_OK，真实失败回调在此集成未证实。|

其余模块与接口覆盖：PduR/PduR.c:81 为普通接收遍历所有目的，:103 起 TP 接收取第一个目的；当前可作为单目的 TP 契约，新增多目的时需配置门禁。ComM/ComM.c:228 等轮询实际 BusSM 模式；:588–605 可选抑制接口直接返回成功未实施，面向复用时须限定能力或返回不支持。Nm/Nm.c 的睡眠/唤醒经 ComM 转发，重复消息、远程睡眠、协调通知为无消费者的空实现；当前不将可选能力计作独立缺陷。CanIf_Trcv、CanIf_Can、CanSM_CanIf、PduR_* 适配和各模块公私头随入口/配置审查，无单独动态覆盖。

学习材料采用 04-通信/06-CanTp传输协议.md（区分 TP N_* 与 UDS P2，并注明 R25-11 的 LSduR 边界）；本项目的 CanTp→CanIf 直连属架构裁剪。EasyXMen 对照仅用于解释行为，未复制实现。并未宣称全配置、全状态穷举或完整 AUTOSAR 符合性。

快照核对补记：83afe2e 的 test_cantp.c:506–550 在第一次 Fast 重试前就将 CAN_BUSY 切回 E_OK，只验证缓存重发成功。工作树后续非基线变化包含 CanSM 修正，应以新提交重新验收窗口语义。

附加接口缺陷（P2）：CanNm/CanNm.c:882–895 的 CanNm_TriggerTransmit 在写调用方提供的缓冲前没有按输入 SduLength 判断容量，直接复制固定 CANNM_PDU_LENGTH，再覆盖长度。公开接口可复用时，容量不足应返回 E_NOT_OK 并保持输出不变。当前入库 CanIf 项目配置未检出该回调绑定，故按可选集成路径处理；验收覆盖短容量与恰好足够容量。

附加时序边界（P1）：CanTp/CanTp.c:629–631 进入 WAIT_FC 后启动 N_Bs，:501–510 收到 CTS(非零 STmin) 后进入 CF_GAP 且沿用旧 timer，:745–748 又将其超时当作传输失败。CTS 若在 N_Bs 剩最后一拍时到达，等待已按期结束，下一次 Main 却仍可能抢在间隔结束前中止。应在状态切换时取消旧超时，分别配置新状态真实需要的截止时间；以临界点前收到有效 CTS 的顺序验证。

Boot 调度缺口详见第 2 节。

## 6. 诊断与存储
核查范围为 src/infras/diagnostic、src/infras/memory，12 个 C 和 23 个头文件。Dcm 含核心、Dsl、Dsd、Dsp、私有类型和公共头；Dem 含服务和公共头；FlashLoader 在本范围内只有 API。存储侧包括自有 NvM 包装、Port、MemIf 类型、厂商 nvm 队列/块/状态机与 fee 初始化/作业/块/扇区。以下为静态证据；未执行掉电或硬件试验。阅读深度集中于异步作业终态、接收上下文与真实集成，未完成全部诊断服务或厂商状态机的形式验证。

|编号|级别与归属|证据、影响|最小修正和验收|
|---|---|---|---|
|DM-1|P1，自有 NvM/Dem；前次 F-04 仍在|NvM.c:209–216、288–292 在入队成功时清脏，Dem.c:570–575 同时清自己的脏标志。vendor/nvm/nvm_statemachine.c:140、157 在之后处理缓冲；Host test_nvm.c:233 在受理时直接模拟落盘。后续异步失败可能导致最新 DTC 在下一次 WriteAll 时被跳过。|保持作业 ID 与修改代次，最终成功再清当代脏位，失败保留。模拟受理后失败、再写成功、写期间再次变更。官方 SWS_NvM_00184 区分成功入队与最终结果。|
|DM-2|P2，自有 NvM，配置扩展风险|NvM.c:73、164–169 初始化超过 16 块时声称回退为全脏，但其 mask 仅 16 位；205、318 对高位操作后强转 uint16_t，高块不会进入 WriteAll。当前 project/cvm0146_evb/config/NvM_Cfg.h:52 为 4 块，当前配置不触发。|在生成/初始化时拒绝超限，或按块数分配脏标记。验收 16、17 块边界。|
|DM-3|P2，自有 NvM，已主动裁剪的行为偏差|NvM.c:302–321 明示 FALSE 忽略并返回 E_OK，已脏块仍可被后续 WriteAll 调度。R25-11 SWS_NvM_00405 规定该参数为 FALSE 对应无效或未改状态。|若承诺该 API 的标准语义，用 TRUE→FALSE→WriteAll 断言不写并核对状态；改变既有语义前查调用者。|
|DM-4|P2，厂商 NvM 可复用接口；当前未找到业务调用|vendor/nvm/nvm.c:259–262 无条件调用 RemoveLastItem；vendor/nvm/nvm_queue.c:117 起未判空就读 members[index-1]，index 为零时访问越过数组边界。自有 NvM_CancelWriteAll 是另一条路径。|在适配边界限制调用或提交厂商修订；约定空队列取消为空操作，复核单项、锁定队尾及空队列状态。|
|DM-5|P2，自有 Dcm，跨通道干扰风险|Dcm.c:200–235 面对不属于当前 Rx 的 CopyRxData 会返回错误且无条件重置 rxBufferState；239–270 的 TpRxIndication 同样在 id 与 owner 不同的分支清状态。另一个通道的迟到回调可能中断已受理接收。未证明当前 CanTp 常规顺序产生此交错。|非 owner 回调仅拒绝，owner 作业失败才释放。用两个受控回调顺序验证原 owner 能完整结束。|
|DM-6|P2，自有 Dem，可复用多客户端边界|Dem.c:424–482 忽略 ClientId，公用过滤器和游标；488–541 共用选择 DTC。不同客户交错查询时，后发客户可改变先发查询的结果。单客户端部署不触发。|限制并显式校验允许的单一客户端，或按客户索引保存过滤/选择状态。验收两个客户端交错迭代。|

官方核对来源为本地 AUTOSAR_CP_SWS_NVRAMManager.pdf 的 §7、§8（SWS_NvM_00184、00405、00406）与 AUTOSAR_CP_SWS_DiagnosticCommunicationManager.pdf 的 SWS_Dcm_00996（零字节正常接收查询）；后者没有直接规定 DM-5 的异常回调，DM-5 是基于作业所有权的健壮性判断。学习资料《05-运行时/09-存储栈MemIf-Fee-Fls》开篇区分 R25-11 MemAcc/Mem 与旧栈。本工程用厂商引擎及回调适配，不能把相同的接口命名作为完整标准栈证据。

Fee.c:799–817 显式分开写数据与写头、失败回退物理地址，是局部恢复机制；尚不能推导每一个 GC/掉电点可恢复。Boot/FlashLoader 平台实现不在本次目录内。厂商源码与项目自有实现按归属分别登记。本报告不把未实现 OEM 诊断服务计为新缺陷。

外部独立对照：EasyXMen/XMen @ a226845 的 BSWCode/NvM/src/NvM.c:2427、2447–2477 将块状态更新放在 SchM 队列临界区，分别处理 TRUE 和 FALSE，说明 DM-3 可在不改函数签名的条件下纠正。EasyXMen/docs @ f5d7e71 的 source/sub/参考手册(Module Reference Manual)/NvM/NvM.rst:425–431 还披露其 SetRamBlockStatus 请求结果与规范存在差异，不能据其状态机直接判项目合规。DM-1 可进一步对照同一官方规范 RAM 块状态转换图中 WriteAll 成功与未成功两条路径（提取文本第 1865、1910 行）。

## 7. 系统服务、MCAL、Shell 与公共库

快照 83afe2e。下列结论为源代码与本地 R25-11 规范对照；未操作板卡。文件清单代表纳入审查，不能以文件数推定全分支或全条款验证。

| ID | 程度 | 实现、触发条件及影响 | 规范、修复与验证 |
|---|---|---|---|
| SYS-01 | P1，条件性 | Port_SetPinDirection 允许改变方向；Port_RefreshPortDirection 随后无条件对全部引脚调用 PortAc_PinInit。CVM0146 平台的完整初始化会对输出脚重新写初始电平，应用已经切换的输出在周期刷新时可被改回；可变方向也被重置。证据 src/infras/mcal/Port/Port.c:52、71，src/platform/cvm0146/src/PortAc.c:36、62。未确认当前应用周期调用 refresh。 | R25-11 PortDriver §8.3.3 规定刷新方向并排除运行期可变方向脚。增加方向专用适配及按脚可变属性；先改变一个输出值及另一脚方向再刷新，两者均须保持。可能需更新生成的 Port 配置。 |
| SYS-02 | P1，标准配置复用 | Dio_ReadChannelGroup 先右移再与端口位置掩码相与，WriteChannelGroup 将掩码再左移。对于位 4–5 的组，标准 mask=0x30、offset=4，读出位值被清零，写操作未正确作用于该组。src/infras/mcal/Dio/Dio.c:93、104–108。整端口读回再写也会覆盖组外并发更新。 | R25-11 DIODriver ECUC_Dio_00150、00151 明确掩码代表物理位。应先掩码再右移，写时移位后按原 mask 更新；平台实现有保护的掩码写。验证非零偏移、组外电平保持，并排查采用低位对齐掩码的历史调用。 |
| SYS-03 | P2，多用户扩展 | EcuM_RequestRUN/ReleaseRUN 忽略 user，用一个布尔标志，POST_RUN 同样如此。若 A、B 均请求，释放 A 会丢失 B 请求；未请求的用户也能释放他人的请求。src/infras/system/EcuM/EcuM.c:90–126。已查应用主流程和台架命令主要使用 user 0。 | SWS_EcuM_04126 要求按已配置用户追踪；学习资料“05-运行时/02-模式管理EcuM与BswM.md”第29–35行亦区分多用户与重复计数。以位集仲裁；若只支持用户 0，则显式拒绝其他用户。验证交叉申请释放及重复请求。 |
| SYS-04 | P2，中断嵌套 | Can_DisableControllerInterrupts 和对应 Enable 直接调用适配层改变邮箱中断掩码；平台不存嵌套深度。两层调用者先后 Disable，内层 Enable 就可能提前打开外层要求屏蔽的中断。src/infras/mcal/Can/Can.c:328、336；src/platform/cvm0146/src/CanAc.c:802–832。 | 按控制器记录禁用深度及初始掩码，仅最外层恢复；以两个控制器分别嵌套验证，不更改调用 ABI。 |
| SYS-05 | P2，诊断记录一致性 | Det_ReportError 对计数器做非原子递增并逐字段写最后一次错误，volatile 不保护中断与主循环交错。结果可能少记一次，或使三元组来自不同事件。src/infras/system/Det/Det.c，定位 Det_ErrorCount++。 | 为记录更新建立短临界区，日志回调在临界区外运行，并提供一致快照接口。以模拟中断对照事件次数、组合，现有串行断言不足以确认重入。 |

### 其余覆盖与限制

- ADC、PWM 中组选取、通道类别和其他入口保护有多处依赖 DET；针对采用合法固定配置的当前板级链，未确认新的实板故障。Adc_GetGroupStatus 的无条件范围检查可作同类接口的对照。
- Std_Timer、Shell 的命令调度、历史、格式化、参数解析、环形 I/O、内存池临界区、CRC 包装器及生成表、公共类型和 CMake/Kconfig 纳入覆盖。Shell/Std_Timer/mempool 属项目设施。未对第三方队列、LwRB 或整张生成表逐路径验证，也未进行最大中断延迟测量。
- 生成表和配置数据的正确性需要独立输入输出证据；单机源审不能证明芯片电气行为、并发频率、所有 ABI 或所有平台配置。

### 补充参照与可达性核验

- EasyXMen/XMen a226845 的 BSWCode/EcuM/src/EcuM.c:207 起先调用 EcuM_SearchUserByCaller，然后以 Users.IsRun[uid] 标记请求，RunNum 首次由零转正时通知 BswM。EasyXMen/docs f5d7e71 的 EcuM/API/EcuM_h_api.rst 对 RequestRUN 写明配置用户均可放置请求。两者支持 SYS-03 的接口理解；本项目的裸机单用户配置使触发条件受限。
- SYS-04 对应 R25-11 SWS_Can_00202、00208（CANDriver 第61–62页）；多次 disable 必须对应相同次数的 enable，未曾 disable 时 enable 应无动作。SYS-01 对应 SWS_Port_00060、00061。源码检索未在 project 或 src 中发现 Port_RefreshPortDirection 与 Dio_WriteChannelGroup 的实际业务调用，SYS-01/02 属接口复用风险，不能据此断言现有板上输出已经异常。
- Det 的计数与多字段写从 src/infras/system/Det/Det.c:106 起。未找到这组接口在 src/platform/host/test 中按交错调用验证的用例。

## 8. 基线文件清单

- `src/infras/Kconfig`
- `src/infras/cmake/image_module.cmake`
- `src/infras/common/include/ComStack_Types.h`
- `src/infras/common/include/Modules.h`
- `src/infras/common/include/NmStack_Types.h`
- `src/infras/common/include/Rte_ComM_Type.h`
- `src/infras/common/include/Std_Compiler.h`
- `src/infras/common/include/Std_Critical.h`
- `src/infras/common/include/Std_Debug.h`
- `src/infras/common/include/Std_Flag.h`
- `src/infras/common/include/Std_Types.h`
- `src/infras/common/include/sys/queue.h`
- `src/infras/communication/CanIf/CMakeLists.txt`
- `src/infras/communication/CanIf/CanIf.c`
- `src/infras/communication/CanIf/CanIf_Priv.h`
- `src/infras/communication/CanIf/CanIf_Trcv.c`
- `src/infras/communication/CanIf/Kconfig`
- `src/infras/communication/CanIf/include/CanIf.h`
- `src/infras/communication/CanIf/include/CanIf_Can.h`
- `src/infras/communication/CanNm/CMakeLists.txt`
- `src/infras/communication/CanNm/CanNm.c`
- `src/infras/communication/CanNm/CanNm_Priv.h`
- `src/infras/communication/CanNm/Kconfig`
- `src/infras/communication/CanNm/include/CanNm.h`
- `src/infras/communication/CanSM/CMakeLists.txt`
- `src/infras/communication/CanSM/CanSM.c`
- `src/infras/communication/CanSM/CanSM_Priv.h`
- `src/infras/communication/CanSM/Kconfig`
- `src/infras/communication/CanSM/include/CanSM.h`
- `src/infras/communication/CanSM/include/CanSM_CanIf.h`
- `src/infras/communication/CanTp/CMakeLists.txt`
- `src/infras/communication/CanTp/CanTp.c`
- `src/infras/communication/CanTp/CanTp_Priv.h`
- `src/infras/communication/CanTp/Kconfig`
- `src/infras/communication/CanTp/include/CanTp.h`
- `src/infras/communication/Com/CMakeLists.txt`
- `src/infras/communication/Com/Com.c`
- `src/infras/communication/Com/Com_Priv.h`
- `src/infras/communication/Com/Kconfig`
- `src/infras/communication/Com/include/Com.h`
- `src/infras/communication/ComM/CMakeLists.txt`
- `src/infras/communication/ComM/ComM.c`
- `src/infras/communication/ComM/ComM_Priv.h`
- `src/infras/communication/ComM/Kconfig`
- `src/infras/communication/ComM/include/ComM.h`
- `src/infras/communication/Nm/CMakeLists.txt`
- `src/infras/communication/Nm/Kconfig`
- `src/infras/communication/Nm/Nm.c`
- `src/infras/communication/Nm/Nm_Priv.h`
- `src/infras/communication/Nm/include/Nm.h`
- `src/infras/communication/PduR/CMakeLists.txt`
- `src/infras/communication/PduR/Kconfig`
- `src/infras/communication/PduR/PduR.c`
- `src/infras/communication/PduR/PduR_CanIf.c`
- `src/infras/communication/PduR/PduR_CanTp.c`
- `src/infras/communication/PduR/PduR_Com.c`
- `src/infras/communication/PduR/PduR_Dcm.c`
- `src/infras/communication/PduR/PduR_Priv.h`
- `src/infras/communication/PduR/include/PduR.h`
- `src/infras/communication/PduR/include/PduR_CanIf.h`
- `src/infras/communication/PduR/include/PduR_CanNm.h`
- `src/infras/communication/PduR/include/PduR_CanTp.h`
- `src/infras/communication/PduR/include/PduR_Com.h`
- `src/infras/communication/PduR/include/PduR_Dcm.h`
- `src/infras/diagnostic/Dcm/CMakeLists.txt`
- `src/infras/diagnostic/Dcm/Dcm.c`
- `src/infras/diagnostic/Dcm/Dcm_Dsd.c`
- `src/infras/diagnostic/Dcm/Dcm_Dsl.c`
- `src/infras/diagnostic/Dcm/Dcm_Dsp.c`
- `src/infras/diagnostic/Dcm/Dcm_Priv.h`
- `src/infras/diagnostic/Dcm/Kconfig`
- `src/infras/diagnostic/Dcm/include/Dcm.h`
- `src/infras/diagnostic/Dem/CMakeLists.txt`
- `src/infras/diagnostic/Dem/Dem.c`
- `src/infras/diagnostic/Dem/Kconfig`
- `src/infras/diagnostic/Dem/include/Dem.h`
- `src/infras/diagnostic/FlashLoader/include/FlashLoader.h`
- `src/infras/libraries/crc/CMakeLists.txt`
- `src/infras/libraries/crc/REGENERATE.md`
- `src/infras/libraries/crc/include/Crc.h`
- `src/infras/libraries/crc/src/Crc_16.c`
- `src/infras/libraries/crc/src/Crc_32.c`
- `src/infras/libraries/crc/src/Crc_32P4.c`
- `src/infras/libraries/crc/src/Crc_8.c`
- `src/infras/libraries/crc/src/Crc_8H2F.c`
- `src/infras/libraries/crc/src/crc16/crc16.c`
- `src/infras/libraries/crc/src/crc16/crc16.h`
- `src/infras/libraries/crc/src/crc32/crc32.c`
- `src/infras/libraries/crc/src/crc32/crc32.h`
- `src/infras/libraries/crc/src/crc32p4/crc32p4.c`
- `src/infras/libraries/crc/src/crc32p4/crc32p4.h`
- `src/infras/libraries/crc/src/crc8/crc8.c`
- `src/infras/libraries/crc/src/crc8/crc8.h`
- `src/infras/libraries/crc/src/crc8h2f/crc8h2f.c`
- `src/infras/libraries/crc/src/crc8h2f/crc8h2f.h`
- `src/infras/libraries/lwrb/CMakeLists.txt`
- `src/infras/libraries/lwrb/include/lwrb.h`
- `src/infras/libraries/lwrb/lwrb.c`
- `src/infras/libraries/mempool/CMakeLists.txt`
- `src/infras/libraries/mempool/include/mempool.h`
- `src/infras/libraries/mempool/mempool.c`
- `src/infras/mcal/Adc/Adc.c`
- `src/infras/mcal/Adc/Adc_Priv.h`
- `src/infras/mcal/Adc/CMakeLists.txt`
- `src/infras/mcal/Adc/Kconfig`
- `src/infras/mcal/Adc/include/Adc.h`
- `src/infras/mcal/Can/CMakeLists.txt`
- `src/infras/mcal/Can/Can.c`
- `src/infras/mcal/Can/Can_Priv.h`
- `src/infras/mcal/Can/Kconfig`
- `src/infras/mcal/Can/include/Can.h`
- `src/infras/mcal/Can/include/Can_GeneralTypes.h`
- `src/infras/mcal/CanTrcv/CMakeLists.txt`
- `src/infras/mcal/CanTrcv/CanTrcv.c`
- `src/infras/mcal/CanTrcv/Kconfig`
- `src/infras/mcal/CanTrcv/include/CanTrcv.h`
- `src/infras/mcal/Dio/CMakeLists.txt`
- `src/infras/mcal/Dio/Dio.c`
- `src/infras/mcal/Dio/Dio_Priv.h`
- `src/infras/mcal/Dio/Kconfig`
- `src/infras/mcal/Dio/include/Dio.h`
- `src/infras/mcal/Port/CMakeLists.txt`
- `src/infras/mcal/Port/Kconfig`
- `src/infras/mcal/Port/Port.c`
- `src/infras/mcal/Port/Port_Priv.h`
- `src/infras/mcal/Port/include/Port.h`
- `src/infras/mcal/Pwm/CMakeLists.txt`
- `src/infras/mcal/Pwm/Kconfig`
- `src/infras/mcal/Pwm/Pwm.c`
- `src/infras/mcal/Pwm/Pwm_Priv.h`
- `src/infras/mcal/Pwm/include/Pwm.h`
- `src/infras/memory/MemIf/include/MemIf.h`
- `src/infras/memory/NvM/CMakeLists.txt`
- `src/infras/memory/NvM/Kconfig`
- `src/infras/memory/NvM/NvM.c`
- `src/infras/memory/NvM/NvM_Port.h`
- `src/infras/memory/NvM/include/NvM.h`
- `src/infras/memory/vendor/CMakeLists.txt`
- `src/infras/memory/vendor/Kconfig`
- `src/infras/memory/vendor/fee/fee.c`
- `src/infras/memory/vendor/fee/fee.h`
- `src/infras/memory/vendor/fee/fee_block.h`
- `src/infras/memory/vendor/fee/fee_extra.h`
- `src/infras/memory/vendor/fee/fee_initialization.c`
- `src/infras/memory/vendor/fee/fee_initialization.h`
- `src/infras/memory/vendor/fee/fee_jobs.h`
- `src/infras/memory/vendor/fee/fee_sector.h`
- `src/infras/memory/vendor/fee/fee_trace.h`
- `src/infras/memory/vendor/fee/fee_types.h`
- `src/infras/memory/vendor/fee/fee_version.h`
- `src/infras/memory/vendor/nvm/nvm.c`
- `src/infras/memory/vendor/nvm/nvm.h`
- `src/infras/memory/vendor/nvm/nvm_block.c`
- `src/infras/memory/vendor/nvm/nvm_block.h`
- `src/infras/memory/vendor/nvm/nvm_extra.h`
- `src/infras/memory/vendor/nvm/nvm_queue.c`
- `src/infras/memory/vendor/nvm/nvm_queue.h`
- `src/infras/memory/vendor/nvm/nvm_statemachine.c`
- `src/infras/memory/vendor/nvm/nvm_statemachine.h`
- `src/infras/memory/vendor/nvm/nvm_types.h`
- `src/infras/memory/vendor/nvm/nvm_version.h`
- `src/infras/shell/CMakeLists.txt`
- `src/infras/shell/Kconfig`
- `src/infras/shell/include/sh.h`
- `src/infras/shell/include/sh_cfg.h`
- `src/infras/shell/include/sh_port.h`
- `src/infras/shell/sh_bg.c`
- `src/infras/shell/sh_cmd.c`
- `src/infras/shell/sh_compat.c`
- `src/infras/shell/sh_core.c`
- `src/infras/shell/sh_history.c`
- `src/infras/shell/sh_internal.h`
- `src/infras/shell/sh_io.c`
- `src/infras/shell/sh_parse.c`
- `src/infras/system/Det/CMakeLists.txt`
- `src/infras/system/Det/Det.c`
- `src/infras/system/Det/Kconfig`
- `src/infras/system/Det/include/Det.h`
- `src/infras/system/EcuM/CMakeLists.txt`
- `src/infras/system/EcuM/EcuM.c`
- `src/infras/system/EcuM/EcuM_Priv.h`
- `src/infras/system/EcuM/Kconfig`
- `src/infras/system/EcuM/include/EcuM.h`
- `src/infras/system/EcuM/include/EcuM_Externals.h`
- `src/infras/system/timer/CMakeLists.txt`
- `src/infras/system/timer/Kconfig`
- `src/infras/system/timer/include/Std_Timer.h`
- `src/infras/system/timer/std_timer.c`
