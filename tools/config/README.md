# config/ —— 系统配置工具

## 职责

生产并维护**入库的系统配置资产**（CAN / CanIf / PduR / Com 的配置表）。
这一层的产物是仓库里的文件，不是构建中间物。

## 准入与禁止

**允许**：解析矩阵、生成配置、注入手写文件的 `@generated` 区块、拷入产物、对账。

**禁止**：

- 不进构建图——构建期最多只允许**只读守门**（发现配置源与入库产物不一致就报错，
  并提示跑 `sync`），绝不在构建里生成或改写文件；
- 不依赖构建产物（本层只读仓库文件）。

## 真源格式

配置真源用 **YAML**（可注释、可锚点）。上游生成器只认 JSON，所以构建期由
`tools/config/config_source.py` 在构建目录里落一份 JSON 中间产物，仓库不放 JSON。
目前完成迁移的是板级 `config/board.yaml`；通信四份与 Shell 仍在 JSON，分期见
[配置组织与 YAML 迁移](../../doc/架构设计/配置组织与YAML迁移.md)。

## 入口命令

```powershell
python tools/config/tool.py               # 图形入口：改 JSON + 生成 + 校验 + 查看
python tools/config/config.py sync        # 生成 + 注入 + 拷入 + 静态复核，产物入库
python tools/config/config.py sync --check  # 只读漂移判定：OK / UNKNOWN / DRIFT，DRIFT 退出 2
python tools/config/config.py validate    # 矩阵 / 邮箱 / CanIf / Hoh 对账
python tools/config/config.py check-pdu   # PDU 注册一致性（只读）
python tools/config/config.py import-dbc  # 解析 DBC 并核对 JSON 引用（只读）
python tools/config/config_view.py        # 只读：把配置渲染成单文件 HTML（build/config_view.html）
```

## 配置工具（GUI）

`tool.py` 是唯一的图形入口：一个窗口改完板级、通信与裁剪配置。

```powershell
python tools/config/tool.py              # 打开窗口
python tools/config/tool.py --self-test  # 无界面：六个 JSON 加载/序列化自检
python tools/config/tool.py --screenshot build/tool.png   # 离屏截图，验证界面能起来
```

| 动作 | 做什么 | 走哪个入口 |
|---|---|---|
| 保存 | 写回 JSON（LF、沿用原缩进、末尾换行） | 本工具 |
| 生成 | JSON → C 入库产物 | `config.py sync`（唯一入口） |
| 校验 | PDU 注册一致性 + 漂移判定 | `check-pdu`、`sync --check` |
| 查看 | 渲染只读面板并打开 | `config_view.py` |

**设计前提：文档即模型。** 上游 `json.editor` 的思路是"schema 白名单 + 保存前比对
字段树"，因为 schema 外的键会被静默丢掉。本工具直接把 JSON 读成 Python 对象，在树上
改，保存时序列化同一个对象——不认识的字段从来没被过滤，**丢字段在构造上不可能发生**。
保存前仍会提示"这次删掉了哪些字段路径"，那是给你确认删除动作，不是补救。

**功能开关是 Kconfig 平面**：`tool.py` 的"功能开关"页把 Kconfig 树渲染成表单
（bool 勾选框、choice 下拉），保存时**只改 `.conf` 里对应的那一行**，注释与顺序原样保留
（见 `kconfig_model.py`），随后生成 `autoconf.h` / `modules.env` 做即时预览。构建时
CMake 会按各镜像重新求值，页面上改了开关仍需要重新构建才进固件。

不做的是"在 JSON 里再存一份开关"——那会造出第二个真源。

## 可视化（只读）

`config_view.py` 生成一张离线面板，**只读**、不引入第二份配置：端口表读
`Board.json` + 生成的 `Rte_Ports.h`，调度表读 `Rte_Schedule.h`，邮箱与信号
分别读 `Can.json` 和 `Com_Cfg.h`，IO 与引脚读 `Board.json`。缺生成目录时对应
区块为空，不报错。

```powershell
python tools/config/config_view.py --open   # 生成并打开
```

## 模块职责

| 文件 | 职责 |
|---|---|
| `config.py` | 对外入口与子命令分发 |
| `gen_gate.py` | 指纹门禁：判断这一轮要不要重新生成；持有锁与状态 |
| `sync_can.py` / `sync_canif.py` / `sync_pdur.py` | 各自生成内容并注入手写文件 |
| `mat_report.py` | 矩阵清单与对账实现（被 `config.py` 复用） |
| `can_table_dump.py` | 把手写邮箱表 / HTH 表解析成结构化数据 |
| `can_table_check.py` | 校验 `Can.json` 与 `Can_Cfg.c` 两张表逐字段等价 |

## 不要做什么

- 不要在构建里调用本层去"顺手同步"——那会让构建改写仓库，破坏可复现性；
- 客户 DBC 缺失时不要假装通过：要么用已入库产物并明确告警，要么失败。
