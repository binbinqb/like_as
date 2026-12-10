# config/ —— 系统配置工具

## 职责

生产并维护**入库的系统配置资产**（CAN / CanTrcv / CanIf / PduR / CanTp /
CanSM / Com 的配置表）。这一层的产物是仓库里的文件，不是构建中间物。

## 准入与禁止

**允许**：编排生成链（调 `tools/new_config_tool`）、校验、对账、只读可视化。

**禁止**：

- 不进构建图——构建期最多只允许**只读守门**（发现配置真源与入库产物不一致就报错，
  并提示跑 `sync`），绝不在构建里生成或改写文件；
- 不依赖构建产物（本层只读仓库文件）；
- 不 import 已删除的旧生成器包（P4-3 起不存在）。

## 真源格式

配置真源是 **YAML**（可注释、可锚点），一份真源对一个渲染器：

| 层 | 真源 |
|---|---|
| Can | `config/can.yaml` |
| CanTrcv | `config/cantrcv.yaml` |
| CanIf | `config/canif.yaml` |
| PduR | `config/pduR.yaml` |
| CanTp | `config/cantp.yaml` |
| CanSM | `config/cansm.yaml` |
| Com | `config/com.yaml` |
| Board / Shell | `config/board.yaml` / `app/config/Shell/Shell.json` |

`config/Can|CanIf|PduR|Com/*.json` 已在 **P6a-2（2026-12-10）删除**：它们是
YAML 迁移期的旧真源，旧校验脚本（`pdu_route_check`、`hardcode_check`）已切到
`can.yaml` / `canif.yaml` / `pduR.yaml`，`tool.py migrate/compare` 这类一次性迁移
入口只保留代码、不再有默认输入。真源以对应 YAML 为准（新增改动只改 YAML）。

## 入口命令

```powershell
python -X utf8 tools/config/config.py generate     # 调新工具生成七层 + 静态复核，产物入库
python -X utf8 tools/config/config.py sync         # 先算指纹：配置变了才生成（构建前置门禁）
python -X utf8 tools/config/config.py sync --check # 只读漂移判定：OK / UNKNOWN / DRIFT，DRIFT 退出 2
python -X utf8 tools/config/config.py check-pdu    # PDU 注册一致性（只读）
python -X utf8 tools/config/config_view.py         # 只读：把配置渲染成单文件 HTML（build/config_view.html）
```

`validate` / `import-dbc` **已退役**（P6a-2 落文）：**客户 DBC 不随仓库分发**，
DBC 导入随旧生成器（含 DBC 解析器）一起退役；**生成真源是 YAML**。两条命令会打印
退役说明并返回非 0（退役 ≠ 通过）。需要矩阵对账时，用 `tool.py drift`（生成物 vs
真源）与 `config.py check-pdu`（三方 PDU 一致性）。**如需 DBC 导入需另立任务**，
先补客户 DBC 导入器，不要在本入口临时绕回旧解析器。

## 图形入口

- **唯一 GUI**：`tools/new_config_tool/`（Phase 4 由 CLI 起步）；
- 本层不提供图形入口；编辑真源请改 YAML 后跑 `config.py sync`。

**功能开关不在这里**：Kconfig 属于构建层，图形入口是
`python tools/build/kconfig_gui.py`（勾选后只改 `.conf` 的值，注释与顺序保留）。
两个平面两个工具，互不嵌入。

## 可视化（只读）

`config_view.py` 生成一张离线面板，**只读**、不引入第二份配置：端口表读
`board.yaml` + 生成的 `Rte_Ports.h`，调度表读 `Rte_Schedule.h`，邮箱与信号
分别读 `can.yaml` 和 `Com_Cfg.h`，IO 与引脚读 `board.yaml`。缺生成目录时对应
区块为空，不报错。

```powershell
python -X utf8 tools/config/config_view.py --open   # 生成并打开
```

## 模块职责

| 文件 | 职责 |
|---|---|
| `config.py` | 对外入口：generate / sync / check-pdu（validate、import-dbc 已退役） |
| `gen_gate.py` | 指纹门禁：YAML 真源 + 新工具源码 + 14 份入库产物；持有锁与状态 |
| `can_table_check.py` | 校验 `can.yaml` 与 `Can_Cfg.c` / `CanIf_Cfg.c` 逐字段等价（掩码规则用新工具 model） |
| `can_table_dump.py` | 把手写/生成的邮箱表、HTH 表解析成结构化数据 |
| `mat_report.py` | 矩阵清单与对账实现（DBC 解析器已移除，`load_dbc()` 恒返回 None） |
| `config_view.py` | 只读 HTML 面板 |
| `config_source.py` | YAML/JSON 统一加载（YAML 真源、JSON 仅迁移兼容） |
| `sync_can.py` / `sync_canif.py` / `sync_pdur.py` | 过渡期薄桥：单独调用时转调新工具；生成链已由 `config.py` 直接调 `tool.py` |

## 不要做什么

- 不要在构建里调用本层去"顺手同步"——那会让构建改写仓库，破坏可复现性；
- 不要在缺输入时假装通过：`validate`/`import-dbc` 退役后明确返回非 0，
  `sync` 缺 YAML 真源时 `blocked`（rc=2），都不允许"跳过=通过"。
