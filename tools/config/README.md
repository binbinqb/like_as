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

## 入口命令

```powershell
python tools/config/config.py sync        # 生成 + 注入 + 拷入 + 静态复核，产物入库
python tools/config/config.py sync --check  # 只读漂移判定：OK / UNKNOWN / DRIFT，DRIFT 退出 2
python tools/config/config.py validate    # 矩阵 / 邮箱 / CanIf / Hoh 对账
python tools/config/config.py check-pdu   # PDU 注册一致性（只读）
python tools/config/config.py import-dbc  # 解析 DBC 并核对 JSON 引用（只读）
python tools/config/config_view.py        # 只读：把配置渲染成单文件 HTML（build/config_view.html）
```

## 可视化

`config_view.py` 生成一张离线面板，**只读**、不引入第二份配置：端口表读
`Board.json` + 生成的 `Rte_Ports.h`，调度表读 `Rte_Schedule.h`，邮箱与信号
分别读 `Can.json` 和 `Com_Cfg.h`，IO 与引脚读 `Board.json`。缺生成目录时对应
区块为空，不报错。

```powershell
python tools/config/config_view.py --open   # 生成并打开
```

> 带图形界面的配置**编辑器**（PyQt5 + 上游 `json.editor`，GPLv3）在 `0474d2c`
> 中作为"越界工具"删除：它会从 GUI 直接触发 `generate`，与"配置只有一个显式
> 入口"的边界冲突。需要 GUI 编辑时，先在 `doc/架构设计/构建框架设计方案.md`
> 里补一条边界再恢复。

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
