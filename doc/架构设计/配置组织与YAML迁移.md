# 配置组织与 YAML 迁移

> 2026-12-09 ｜ 基线 `main` @ `865b6c3` ｜ 状态：**Board 试点已完成**，其余分期见 §6

本文回答两个问题：配置该按什么组织，以及为什么从 JSON 换成 YAML。结论先行：

> **真源按"事实"分三层（板级 / 通信 / 裁剪），格式用 YAML；JSON 降级为构建中间产物。
> 同一模块只保留一套生成实现。**

---

## 1 先把现状量清楚

六份配置合计 409 行、约 19.6 KB：

| 文件 | 行数 | `_comment` | DBC 文件引用 |
|---|---|---|---|
| Board.json | 94 | 2 | 0 |
| Can.json | 57 | 1 | 0 |
| CanIf.json | 25 | 0 | 1 |
| PduR.json | 24 | 0 | 1 |
| Com.json | 194 | 0 | 1 |
| Shell.json | 15 | 0 | 0 |

三个测量结果决定了后面的方案：

1. **JSON 不能写注释**，于是出现了 `_comment` 这种把说明塞进数据字段的补丁——3 处。
2. **`../dbc/can1.dbc` 在三个文件里各写一遍**；网络参数（`network`/`device`/`me`）同样重复。
3. **Com 的 10 个信号、每个 16 个字段，其中 9 个在所有信号上取值完全相同**
   （`factor`/`offset`/`sign`/`unit`/`node`/`Timeout`/`FirstTimeout`/`TimeoutSubstitutionValue`/`min`）。
   也就是说 **56% 的字段是样板**，而 YAML 的锚点正是折样板用的。

生成侧同样有分裂：Can 走 `sync_can` → `generator/Can.gen_all`（薄封装），CanIf/PduR 由
`sync_canif`/`sync_pdur` 自己实现（重写），Com 直接调上游生成器再拷入（直用），Board/Shell
在构建期生成（混合）。同一类事四种接法。

## 2 主要矛盾

不是"JSON 不好看"，而是两个结构性问题：

| 矛盾 | 表现 | 后果 |
|---|---|---|
| **按实现切，不按事实切** | 通信被切成四个文件，靠字符串名互引（PduR 引 `COM_*`、`CANIF_*`） | 改一条报文要看四处；没有单一视图 |
| **格式不支持表达** | 无注释、无锚点、无引用 | 说明写成 `_comment`，样板靠复制 |

次要矛盾是生成实现分叉与工具目录血统混乱（另见《构建框架设计方案》§4.7 后的讨论）。

## 3 目标组织

```
project/cvm0146_evb/
  project.json              ← 保留（元数据/镜像/构建目录，稳定且已被工具广泛读取）
  config/
    board.yaml              ← 板级事实：pins / io / rte / 调度
    comm.yaml               ← 通信事实：can / canif / pdur / com 四段，同文件可用锚点
    shell.yaml              ← 裁剪事实
  app/  boot/               ← 固件工程，不含配置真源
```

三条规则：

1. **YAML 是真源**，JSON 只在构建目录里作为上游生成器的输入（`tools/config/config_source.py`
   负责落盘），**不入库**。
2. **comm 合并成一个文件**，理由是它内部交叉引用且样板高度重复；board / shell 各自独立，
   因为它们的变更节奏与消费时机不同（板级几乎不动、裁剪偶尔动）。
3. **`project.json` 暂不迁移**：它是构建期只读的小文件，迁移收益低、影响面大（build.py、
   project.py、CMake 预设都读它）。等 comm 迁移稳定后再评估。

## 4 为什么是 YAML，不是 TOML/INI

- **注释**：配置是给人读的，`_comment` 这种补丁必须消失。
- **锚点与合并**：`<<: *signal_defaults` 能消掉 56% 的样板，这在 TOML 里没有对应物。
- **层级与列表**：信号、路由天然是嵌套结构，INI 表达不了，TOML 的多层表写起来比 YAML 更啰嗦。
- **工具链现成**：PyYAML 读、ruamel.yaml 读写并保留注释与锚点，两者都可 pip 安装。

代价是缩进敏感、需要 `ruamel` 才能保住注释。已在 GUI 侧用 ruamel 处理。

## 5 Board 试点（已完成）

先拿 Board 做一条完整纵切，因为它是唯一"构建期消费且可逐字节验证"的配置：

| 步骤 | 结果 |
|---|---|
| 转换 | `Board.json` → `config/board.yaml`，加分区注释；语义等价断言通过 |
| 加载层 | 新增 `tools/config/config_source.py`：`load()` 认 YAML/JSON，`materialize()` 落 JSON |
| 构建期 | `generate_config.py` 支持 YAML；`likeas_image.cmake` 指向 `board.yaml` |
| 读取方 | `rte_portmap_check`、`config_view`、`tool.py` 切到 YAML（GUI 用 ruamel 保存） |
| **验证** | 清空构建后重建，**8 个生成文件逐字节相同**（Board_Cfg.c/h、IoHwAb_Cfg.c/h、Mux_Cfg.c/h、Rte_Ports.h、Rte_Schedule.h） |
| 回归 | 静态回归 13/13；边界 lint 6/6；`tool --self-test` 六份文档全过 |

逐字节相同是这次迁移的核心证据：**换格式没有改行为**。

## 6 分期

> 阶段的完整划分、排序理由与验收门禁见
> [CAN 协议栈规范符合性与重写方案 §6](../设计评审/CAN协议栈规范符合性与重写方案.md)。

| 期 | 内容 | 验证手段 | 风险 |
|---|---|---|---|
| **1（已完成）** | Board → YAML，加载层与构建期打通 | 8 个生成文件逐字节相同 | 低 |
| 2 | comm 四段合并为 `comm.yaml` + 信号锚点 | 语义等价 + `sync` 重生成后 7 个入库 C 不变（**需要 OEM DBC**） | 中：无 DBC 时只能验语义，不能验生成的 C |
| 3 | Shell → YAML | 现在 CMake 直接 `string(JSON …)` 读 `disabledCmds`，需先把这段解析挪进生成器 | 中：动构建逻辑 |
| 4 | GUI 按语义分组重做（表单 + 表格，不再是原始树） | offscreen 截图 + 人工确认 | 低 |
| 5 | 工具目录合并（`tools/config/gen` + `tools/vendor/as`） | 四镜像 payload + 回归 | 中 |

第 2 期是目前收益最大的一步：它同时解决"四个文件"和"56% 样板"。但**没有客户 DBC 就无法验证重生成的 C**，
所以那一期的验收必须写成"语义等价 + 已入库产物不变"，并把 DBC 在位的完整验证列为待补项。

## 6.1 进展记录

| 日期 | 内容 | 状态 |
|---|---|---|
| 2026-12-09 | 新配置工具首个纵切：`tools/new_config_tool/` 接管 CAN 层，`config/can.yaml` 为真源，渲染 `Can_Cfg.c`；旧 `sync_can.py` 改为薄桥；迁移期用 `compare` 逐字段核对 yaml 与旧 JSON | 完成（构建 + m2/m14/m19 通过） |
| 2026-12-10 | 第二纵切：`canif.yaml` 接管 CanIf 层（CAN1 RX 34 + TX 13）；因 can1.dbc 不在库，`canif-migrate` 从入库配置反向提取；`canif-check` 增加跨层 HTH 断言；旧 `sync_canif.py` 改为薄桥；修复注入不幂等（每次多一空行） | 完成（构建 + m2/m10/m19/m14 通过） |
| 2026-12-10 | 生成物漂移断言：`tool.py drift` 校验 Can_Cfg.c 与 CanIf_Cfg 三个区块等于真源重渲染结果；已接进回归（15 例）；反向验证过手改生成物会报红 | 完成 |
| 2026-12-10 | 第三纵切：`cantrcv.yaml` 接管 CanTrcv 层，`CanTrcv_Cfg.c/h` 整文件生成；跨层断言（通道数=Can 通道数、STB 宏必须在 Dio_Cfg.h 定义）；drift 覆盖该层 | 完成（构建 + m2/m12 通过） |
| 2026-12-10 | CanIf 收口：CAN0 的 21 条 RX 表与 6 个 PduR shim 迁入 canif.yaml（canid 宏按 Can_HwCfg.h 解析成数值）；CanIf_Cfg.c 只剩 extern 声明、控制器配置结构、RX 顺序自检函数是手写；drift 覆盖 CAN0 区块 | 完成（构建 + m2/m8/m14/m19 通过） |
| 2026-12-10 | 阶段 1a：`CanIf_Cfg.h` 整文件生成（编号宏/文档/开关/包池/自检声明）；`canif.yaml` 增 `rxMacros/options/doc/note`；a4 注入清单同步 | 完成（构建 + m2/m10/m14/m19 通过） |
| 2026-12-10 | 阶段 1b-1：`cantp.yaml` 接管 CanTp（共享头 + app/boot 两份 C）；时间参数毫秒→周期数；跨层断言 CanIf TX PDU/PduR 路径宏 | 完成（构建 + m3/m6/m7 通过） |
| 2026-12-10 | 阶段 1b-2：`cansm.yaml` 接管 CanSM（两级 bus-off 参数、模式请求重发） | 完成（构建 + m12/m2 通过） |
| 待办 | CanNm 配置生成（1b-3）、通信合并 comm.yaml | 未开始 |

## 7 回滚

- 每一期一次提交，`git revert` 即可回退；
- YAML 与 JSON 的语义等价有断言兜底，任意时刻都能从 YAML 还原出 JSON；
- 已入库的 `*_Cfg.c/h` 在没跑 `sync` 前不会变，回滚窗口内固件行为不变。
