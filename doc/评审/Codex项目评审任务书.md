# Codex 项目评审任务书（like_as / CVM0146 BCM）

> 生成日期：2026-12-10 ｜ 被评审仓库快照：`main @ 1f0fa83`（工作区干净，`main == origin/main`）
> 用途：把本文件**整份**交给 Codex（或其它独立评审代理）作为评审输入；
> 文末附可直接复制的提示词。评审对象是代码与工程质量，不是文档写作质量。

---

## 0. 一句话背景

这是一个 **AUTOSAR 风格、裸机、C 语言**的车身控制器（BCM）固件工程：
CVM0146（Cortex-M4F）+ CAN0/CAN1，包含 App/AppB 双槽应用、A/B Bootloader、
UDS 诊断、NvM/FEE 存储、Shell 台架、Host 仿真测试。

**本项目刚完成一次"许可自主化 + 可信度补强"的大改造（P0–P6）**：

- 上游 SSAS（autoas/as，GPLv3+商业双许可）派生代码已全部替换为自有实现，
  `tools/checks/as_legacy_allowlist.txt` 为空（AS 派生文件 = 0）；
- 配置生成器 `tools/generator/`（51 个 AS 派生脚本）已整体删除，
  改由自研 `tools/new_config_tool/` 从 YAML 真源生成；
- 仓库自有代码许可为 **MIT**，第三方/厂商代码在 `THIRD_PARTY_NOTICES.md` 登记。

**你的任务：独立审查这套代码是否真的达到了它声称的质量，找出被"绿灯"掩盖的问题。**
不要默认文档和测试结论可信——文档是评审对象的一部分。

---

## 1. 评审目标与成功标准

请回答三个问题，并按 §7 的格式交付：

1. **能不能交付/复用？** 架构分层、许可合规、构建可复现、配置生成链是否成立。
2. **代码是否可信？** 运行时正确性（状态机、并发/中断、超时单位、边界值、
   错误路径）是否有实质缺陷；重点找"测试覆盖不到但会现场炸"的问题。
3. **测试是否有效？** 现有 Host/静态/台架证据是否存在**假绿**（false green）：
   判定过宽、被 stub 掩盖、依赖执行顺序、没有负向用例、覆盖不到目标配置。

成功标准不是"给出很多意见"，而是：**每条发现都有可复核证据（文件:行/命令输出），
能区分"缺陷/偏差/缺测试/风格"，并给出可执行的修复建议与优先级。**

---

## 2. 评审边界（必须遵守）

- **只读仓库**：不要修改源码/配置/生成物；需要临时文件放 `build/`（已 gitignore）。
  不要 `git commit/push`，不要删除文件。
- **不要刷写/操作真实硬件**（J-Link、Kvaser、COM4）。台架类证据按 §5.3 标注
  "本环境不可复核"，不要因为跑不了就判它错。
- **不要重新引入 AS/上游代码**，不要从 `doc/AUTOSAR 学习文档` 复制实现；
  规范只作判据。
- **厂商代码不在评审范围**（只审接口与集成边界）：
  `src/platform/cvm0146/sdk/`（CVA SDK）、`src/infras/memory/vendor/{nvm,fee}/`
  （CVA 厂商 NvM/FEE 引擎）、`src/infras/libraries/lwrb/`（LwRB）。
- **不要以历史交接文档为事实基线**：`doc/设计评审/框架就绪度评估_交接Codex.md`
  是 2026-11 的旧快照（仍写 `H:\as`、SCons、`tools/generator`），已过期，仅作历史。
  当前事实以仓库代码、`doc/发布/模块差异记录.md`、`doc/设计评审/P6系统可信度与交付验收.md`
  和你在本机的命令输出为准。
- **不要做纯风格/命名/注释的批量意见**（除非它导致误读、误用或维护事故）；
  也不要把"项目未实现 OEM 功能"当缺陷——见 §6 的 BLOCKED 清单。

---

## 3. 仓库地图与分层契约

```
src/infras/          自有 BSW（AUTOSAR 风格）：communication、diagnostic、memory、
                     system、mcal、libraries、common
src/platform/        平台抽象：include/platform.h + cvm0146 适配 + host 后端
project/cvm0146_evb/ 项目：app/、boot/、config/（YAML 真源 + 入库生成的 *_Cfg.c/h）
tools/               构建、校验、台架、配置生成、Host 测试
doc/                 设计评审/发布/架构/学习资料（部分为历史快照，注意日期）
```

关键约束（评审时请验证是否被破坏）：

1. **依赖方向**：`src/infras` 不得 include 厂商/平台私有头；平台能力经
   `src/platform/include/platform.h` 或模块私有 `*Ac` 接口注入
   （如 `DioAc/PortAc/CanAc`）。`project/` 配置可以使用模块私有类型
   （显式 include 路径），但业务层不应直接依赖 `Com`/`CanIf` 类型。
2. **配置真源**：`project/cvm0146_evb/config/*.yaml` + `board.yaml` + `app/config/Shell/Shell.json`
   是唯一真源；`*_Cfg.c/h` 是**入库生成物**，由 `tools/new_config_tool` 渲染。
   手改生成物应被检查拦住（`a4_gen_check`、`gen_gate`、`tool.py drift`）。
3. **`Com_Priv.h` 是配置 ABI**：字段顺序/条件编译分支被 `Com_Cfg.c` 的位置化初始化
   强依赖，改字段会静默错位（不报编译错）。评审生成链时必须检查这一点。
4. **构建期生成**：`cmake/likeas_image.cmake` 调 `tools/build/generate_config.py`
   → `tools/new_config_tool/boardgen/`，产物落 `build/<image>/generated/{Board,Shell}/GEN`。
   构建期**不**调用配置同步脚本。
5. **镜像/工程**：`project/cvm0146_evb/project.json` 定义 App/AppB/Boot 与
   `no-shell` profile；每个工程一个 CMakeLists，App/AppB 是两个链接变体。

---

## 4. 复现命令（评审时请实际执行并记录）

环境：Windows + PowerShell，`ARMGCC=C:/app/GCC/10.3.1`，Python 3.12。
所有命令在仓库根目录执行；加 `-X utf8` 避免 Windows 控制台编码问题。

### 4.1 构建（写 `build/`，不动源码）

```powershell
$env:ARMGCC='C:/app/GCC/10.3.1'
python -X utf8 tools/build/build.py --app=App
python -X utf8 tools/build/build.py --app=AppB
python -X utf8 tools/build/build.py --app=Boot
python -X utf8 tools/build/build.py --app=App --profile=no-shell
```

### 4.2 静态/Host/许可/配置门禁（评审主战场）

```powershell
python -X utf8 tools/checks/regress_comm.py --static-only   # 15 例
python -X utf8 tools/host/host_build.py                     # 14 套 Host
python -X utf8 tools/checks/license_check.py --self-test    # 许可证伪 + 账本
python -X utf8 tools/new_config_tool/tool.py drift          # 16 项生成物 vs YAML
python -X utf8 tools/checks/a4_gen_check.py                 # 生成物一致性 6 项
python -X utf8 tools/checks/gen_gate_check.py               # 生成门禁自测 15 场景
python -X utf8 tools/checks/tool_boundary_check.py          # 工具边界 6 项
python -X utf8 tools/config/config.py check-pdu             # PDU 注册/路由一致性
python -X utf8 tools/checks/example_config_check.py         # 合成最小配置示例
```

### 4.3 四镜像可复现（约 8–12 分钟；两次清理重建）

```powershell
python -X utf8 tools/build/release_build.py --twice --clean
# 或与归档基线比较：
python -X utf8 tools/build/release_build.py --skip-build --baseline doc/发布/四镜像payload基线.json
```

### 4.4 上板台架（本环境可能无硬件，跑不了就标"未复核"）

需要：CVM0146 板 + J-Link + Kvaser 双通道（CAN0/CAN1 500k）+ CH343 串口 COM4。

```powershell
python -X utf8 tools/bench/full_suite.py --port COM4 --twice   # 20 例 ×2，约 23 分钟
python -X utf8 tools/bench/busoff_recover_check.py --port COM4 --cycles 3
```

---

## 5. 当前工程声称的证据（请你独立复核，不要照抄）

### 5.1 许可与生成链

- AS 派生账本为空：`tools/checks/as_legacy_allowlist.txt` 0 条；
  `license_check.py` 扫描 `src/` + 各工程 `config/` 的 AS 版权标记。
- 第三方声明：`THIRD_PARTY_NOTICES.md`（CVA SDK、厂商 NvM/FEE、LwRB、BSD `sys/queue.h`、
  pycrc 生成的 CRC 查表）。
- 生成链：`tools/new_config_tool/` 接管 Can/CanIf/PduR/CanTrcv/CanTp/CanSM/Com
  + Board/Shell；`tools/generator/` 已删除；`drift` 16/16。
- Com 配置从入库 C 反向迁移为 `config/com.yaml`，正文与旧产物逐字节一致（仅文件头）。

### 5.2 测试证据（提交/文档中的说法）

- 静态回归 15/15；Host 14 套（新增 Com 194、Det 46、NvM 108、CanTp 137 断言）；
- 四镜像 payload 两轮 SAME（`doc/发布/四镜像payload基线.json`）；
- `full_suite --twice`：两遍各 20/20 PASS、结果一致（2026-12-10，硬件 COM4/Kvaser）；
- CanSM bus-off 修复：注入用例 12/12，修复前 B3 永久失败；
- CanTp `CAN_BUSY` 重试缺陷已修（缓存当前帧重发）；
- 具体历史与偏差见：`doc/设计评审/P6系统可信度与交付验收.md`、
  `doc/发布/模块差异记录.md`、`doc/发布/release_report_2026-12-10.json`。

### 5.3 明确不可复核/环境相关

- 上板台架依赖硬件；Host/静态/构建/可复现可复核。
- `config.py sync --check` 可能显示 `[UNKNOWN] 无同步记录`（新克隆无 `.genstate.json`），
  这是门禁状态文件缺失，不代表漂移；以 `tool.py drift` 为准。

---

## 6. 已声明偏差与 BLOCKED（不要重复报为新问题，但要审"是否可接受"）

来源：`doc/发布/模块差异记录.md`（逐模块）与 `docs/设计评审/P6…`。要点：

- **EcuM**：裸机无 OS/BswM，`EcuM_Init` 不返回语义由 main 序列替代；状态值保持项目契约；
- **Com**：只做周期发送 + 组门控 + 失败重试；无事件/直接发送、无 TOS/MDT、信号组仅保留接口；
- **NvM/MemIf**：保留 CVA 厂商 NvM/FEE 引擎，自有 AUTOSAR 外观；MemIf 只保留状态类型；
- **Det**：无 hook 列表/无"停止执行"，`Det_ReportTransientFault` 为项目扩展；
- **Dcm/Dem**：0x27 仍为固定桩（OEM 资产），0x11/0x14/0x78 有简化；
- **Std_Types**：仍保留 `STD_VENDOR_ID_AS`、`E_BUSY` 等项目扩展；
- **CanTp**：功能寻址/扩展寻址/取消传输未实现；
- **BLOCKED（硬件/OEM）**：RS2260 实测、I2C 扩展器、HSD/LSD 诊断、Boot 掉电注入、
  0x27 真实算法、DTC/DID 映射；
- **validate/import-dbc 已退役**（客户 DBC 不随仓库分发）。

评审可以质疑"这些偏差是否写清楚、是否影响交付"，但不要把"未实现 OEM 功能"当代码缺陷。

---

## 7. 评审重点：红队检查清单

请按下面分组逐项审，**优先找会导致现场故障的问题**。

### A. 许可与合规

1. `license_check.py` 是否有盲区：二进制/生成物/文档/脚本/CMake/链接脚本是否可能含上游版权？
   扫描根是否漏掉 `tools/`、`project/**/src`、`cmake/`？账本为空的结论是否可信？
2. `THIRD_PARTY_NOTICES.md` 与源码中的实际第三方代码是否一一对应（CVA SDK、vendor NvM/FEE、
   LwRB、BSD queue.h、pycrc 生成表）？有无遗漏（如编译器启动文件、链接脚本、字体/图标）？
3. `Com_Cfg.c/h`、`Board/Shell` 生成物的来源与许可是否清楚（生成数据 vs 生成器代码）？
4. `tools/new_config_tool` 是否还残留对已删除 `tools/generator` 的隐式依赖/复制片段？

### B. 架构与分层

5. `src/infras` 是否有 include 厂商/平台私有头、反向依赖 `project/` 的情况？
6. `project` 配置使用私有头（如 `Com_Priv.h`、`NvM_Port.h`）是否被限制在配置/集成层？
   有没有业务代码直接碰 Com/CanIf 内部状态（例如 `com_app.c`、`can_test.c`）？
7. App/AppB/Boot 共享源码与配置是否正确隔离（Boot 不含 Com/Dem/EcuM，配置复用是否安全）？
8. `cmake/likeas_image.cmake`、`tools/build/generate_config.py` 的构建图是否真的不依赖
   外部数据/DBC/网络？增量构建是否正确依赖 YAML（改 YAML 重编）？
9. 生成的 `*_Cfg.c/h` 入库是否必要？"生成物=真源"的漂移检查覆盖是否完整
   （`drift` 16 项 vs 全部生成物；Board/Shell 产物只靠 payload 基线？）。

### C. 运行时正确性（重点）

10. **Com**：`Com_Priv.h` ABI 与 `Com_Cfg.c` 位置化初始化是否仍一致？
    位打包/解包边界（bitPos 跨字节、大端 MSB、符号扩展、更新位一次性、UINT8N/OPAQUE）
    是否有 Host 未覆盖的边界？`Com_RxIndication` 的长度/组/DCM 门控是否会丢帧或越界？
11. **CanTp**：缓存重试修复是否引入新问题（SN/偏移/CRC、多帧 FC/BS/STmin、N_As/N_Bs/N_Cr
    单位与 tick、功能寻址未实现下的行为、取消传输路径）？
12. **CanSM**：bus-off 恢复窗口（`pduModeRepairTimer`）与手动 `can pdu offline/online`、
    控制器 stop/start、NM 睡眠/唤醒交叉时是否还有粘滞/抖动？定时器回绕、重复 bus-off 计数？
13. **CanIf/PduR**：RX/TX 回调上下文（ISR）、TX pool 满、CAN_BUSY、确认丢失、PDU 模式门控；
    三套句柄编号（Com IPdu/PduR path/CanIf PDU）是否有混用风险？
14. **NvM**：包装层对 vendor 引擎的状态映射/脏块掩码/WriteAll 游标/Job 通知是否与
    vendor 真实时序一致？NvM 忙时 Dcm/Dem 行为？掉电窗口（即使无法实测，代码路径是否可推理）？
15. **Dcm/Dem/Det**：NRC、会话/安全/编程条件、0x78、S3、DTC 持久化；`DET_VALIDATE`
    默认关闭是否让参数校验形同虚设？递归/重入/ISR 上下文？
16. **Boot/Flash**：A/B 元数据 CRC、槽边界、回滚、跳转前外设状态、量产/开发模式差异；
    `BootMeta`/`FlashLoader` 与 App 的契约是否有未定义行为？
17. **通用 C 风险**：未初始化变量、整型提升/溢出、位域/对齐、`volatile` 缺失、
    结构体 packing/ABI、`memcpy` 越界、空指针、返回值忽略、静态缓冲竞态。
18. **并发/中断**：临界区是否覆盖所有共享数据（mempool、CAN 计数、NvM 状态、shell 环）；
    中断里调用非可重入函数/长操作？

### D. 测试有效性（假绿检查）

19. Host 用例是否真的编目标源码（不是复制/stub 掉核心逻辑）？stub 与真实平台行为差异是否
    会掩盖缺陷（PduR/CanIf/NvM_Port/Det_Log）？
20. 台架脚本判定是否过宽（正则、超时、允许丢帧、只看部分断言）；是否依赖执行顺序/残留状态？
    `full_suite --twice` 的"一致"是否足以证明可复现？
21. 漂移/一致性检查是否可能"自己证明自己"（用同一渲染器生成再比较）？有没有独立回读/
    跨层断言（Com↔PduR↔CanIf↔can.yaml）？负向注入是否覆盖每个检查？
22. `a4_gen_check` 是否仍依赖未跟踪生成物/本地残留？`gen_gate` 状态文件缺失时是否正确
    降级而不是假绿？`license_check` 的证伪用例是否真能抓到新增 AS 文件？
23. 四镜像可复现只固定了 `SOURCE_DATE_EPOCH`；还有哪些不确定性（绝对路径/`__FILE__`、
    编译器/链接器版本、locale、并行构建顺序、未初始化 padding、map 顺序）？

### E. 可维护性与交付

24. 生成器/检查器本身的质量：错误处理、边界、可读性、重复逻辑、隐式约定；
    `tool.py` 子命令是否有会误写真实配置的路径（`--write` 保护）？
25. 文档与代码是否一致（尤其 `doc/设计评审/框架就绪度评估_交接Codex.md` 已过期；
    各 README 的构建/测试命令是否可照做）？新机器按文档能否复现？
26. 大文件/复杂度热点：`Com_Cfg.c`（入库生成物）、`Dcm_Dsp.c`、`storage_app.c`、
    `can_test.c`、`providers`；是否有死代码、测试逻辑进生产路径、条件编译迷宫？
27. 资源预算：Flash/RAM/栈/最坏中断延迟是否有可复现测量？新增修复（CanTp 缓存、
    CanSM 窗口）对预算的影响有没有记录？

---

## 8. 交付格式（请严格按此输出）

先给**总判定**，再给发现清单，最后给复现记录。

### 8.1 总判定

```
Verdict: APPROVE / APPROVE_WITH_CHANGES / REQUEST_CHANGES
理由（≤5 条，每条对应发现 ID）
本次评审覆盖范围（执行了哪些命令；哪些未执行及原因）
```

### 8.2 发现清单（表格 + 明细）

| ID | 严重级 | 领域 | 位置 | 证据 | 影响 | 建议 | 置信度 |
|---|---|---|---|---|---|---|---|
| F-01 | P0/P1/P2/P3 | 许可/架构/Com/CanSM/... | file:line 或命令 | 可复核输出/代码片段 | 现场后果 | 最小修复 | 高/中/低 |

严重级定义：

- **P0 阻断**：安全/许可/数据损坏/必然现场故障；
- **P1 严重**：特定条件下故障、测试假绿掩盖、交付不可复现；
- **P2 一般**：边界/错误路径/维护风险；
- **P3 建议**：可读性、重复、文档（不作为 REQUEST_CHANGES 的唯一理由）。

每条发现必须写清：**能否复现**（命令/输入）、**为什么现有测试没抓到**（若能判断）、
**修复是否会引入兼容风险**（如 ABI/配置/生成物）。

禁止：

- 没有文件:行/命令证据的"感觉式"结论；
- 把"未实现 OEM 功能/BLOCKED 硬件项"当代码缺陷；
- 同一问题拆成多条凑数；
- 只给笼统建议（"加强测试""补充文档"）而不说具体测什么/改哪里。

### 8.3 复现记录

```
环境：OS/Python/GCC/CMake/Ninja 版本；ARMGCC 路径；是否连接硬件
命令与结果：逐条命令 + 退出码 + 关键输出（截断到关键行）
未能复核项：原因（无硬件/无 Kvaser/缺供应商资料/超时）
```

### 8.4 给维护者的 Top-5 问题

按"修复收益/风险比"排序，每条 2–3 句：问题、证据、建议动作、验证方式。

---

## 9. 可直接粘贴给 Codex 的提示词

```text
你是独立代码评审代理。请阅读仓库根目录 doc/评审/Codex项目评审任务书.md，
严格按其中 §2 边界、§4 命令、§7 红队清单、§8 格式对 like_as 仓库做评审。

硬性要求：
1) 只读源码/配置；临时文件放 build/；不 commit/push、不删文件、不刷写真实硬件。
2) 先跑 §4.2 的全部静态/Host/许可/配置门禁，再跑 §4.3 可复现验收（如时间允许）；
   记录每条命令的退出码与关键输出。台架类命令（§4.4）若无硬件则标注“未复核”，
   不要据此判错。
3) 不要照抄文档结论：文档、注释、测试与提交说明都是评审对象。对“15/15、14/14、
   16/16、四镜像 SAME、全量台架两遍一致”等声称，至少抽查其判定逻辑是否可能假绿。
4) 重点找：假绿测试、配置 ABI/生成物漂移、中断/并发、超时单位、状态机边界、
   错误路径、许可遗漏、可复现性隐患。不要报纯风格问题，除非会误导或致错。
5) 输出严格用 §8 格式：总判定 + 发现表（含 file:line/命令证据、影响、建议、置信度）
   + 复现记录 + Top-5。没有证据的结论不要写；无法验证就标“未验证”。
6) 已知偏差/BLOCKED 清单见任务书 §6，不要重复报；但可评价其记录是否准确。
```

---

## 10. 参考文档（评审时按需查阅，注意日期）

| 文档 | 用途 |
|---|---|
| `doc/发布/模块差异记录.md` | AS→自有替换总览、仍存项目扩展 |
| `doc/设计评审/P6系统可信度与交付验收.md` | P6 验收证据、全量台架/可复现结果 |
| `doc/设计评审/P6b-1 CanSM bus-off后TX_OFFLINE不自愈修复.md` | CanSM 修复根因/窗口收敛 |
| `doc/设计评审/Com自研方案与评审.md` | Com 实现与 8 条偏差 |
| `doc/设计评审/Dcm自研方案与评审.md` | Dcm 偏差与验证 |
| `doc/设计评审/P4配置生成器替换方案.md` | 生成器接管的边界与验证 |
| `doc/发布/四镜像payload基线.md` / `.json` | 可复现基线与判定口径 |
| `doc/发布/发布流程.md` | 发布/复验流程 |
| `doc/设计评审/通信栈回归基线.md` | 台架用例与判据 |
| `doc/设计评审/框架就绪度评估_交接Codex.md` | **历史快照，已过期，仅参照** |

---

## 11. 评审环境提示

- 仓库约 328 个 `src/**/*.{c,h}`（约 5.8 MB）+ 103 个项目 C/H（约 1.3 MB，不含 build）；
  全量阅读不现实，建议先读本文件 §3/§6 + 关键模块，再按 §7 定向深入。
- 构建/Host 测试会写 `build/` 与 `project/**/build/`（已 gitignore），不影响工作区；
  但**不要**运行 `tools/config/config.py generate/sync` 的写路径（会改入库配置），
  评审需要时用 `sync --check` 只读模式。
- 若你的环境没有 Windows/ARM GCC，可只做静态阅读 + Host（需 MinGW gcc）；
  无法执行的检查请明确列入"未复核"。
