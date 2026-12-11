# checks/ —— 校验与验收

## 职责

**只判断，不产出，不写仓库。** 每个脚本回答一个明确的问题，失败必须非零退出。

## 准入与禁止

**允许**：静态断言、规则自测、对账、预算核算。

**禁止**：

- 不产出构建需要的任何文件（否则它属于 `build/`）；
- 不改写仓库（`a4_gen_check` 在临时沙箱里重跑生成链，原树只读）；
- 不依赖硬件——需要板子的用例属于 `flash/`。

## 入口命令

```powershell
python tools/checks/regress_comm.py                       # 静态回归基线（全部用例）
python tools/checks/regress_comm.py --only can_table,hardcode
python tools/checks/hardcode_check.py                     # 项目参数不许写回通用脚本
python tools/checks/gen_gate_check.py                     # 门禁自测（15 场景）
python tools/checks/a4_gen_check.py --static              # 生成物一致性（静态段）
python tools/checks/a4_gen_check.py                       # 沙箱连跑两遍七层生成链（幂等）
python tools/checks/a4_gen_check.py --self-test           # 预置漂移必须判红且原树不变
python tools/checks/a6_budget.py                          # Flash / RAM / 栈预算
python tools/checks/tool_boundary_check.py                # 工具边界 B1~B5（--root 可指向另一份仓库做负例）
```

## 用例与职责

| 脚本 | 回答的问题 |
|---|---|
| `can_table_check`（在 `config/`） | 邮箱表 / HTH 表 / CanIf TX 表与 `can.yaml` 是否逐字段等价 |
| `pdu_route_check.py` | PduR 50 条路由的模块 / 句柄 / API / 索引是否正确 |
| `hardcode_check.py` | 项目参数有没有被写回通用脚本 |
| `tool_boundary_check.py` | 五条工具边界 + 活文档本地链接（B1~B6）是否守住 |
| `config.py sync --check`（在 `config/`） | 配置真源改动后有没有忘跑 `sync`（只读，DRIFT 非零退出） |
| `gen_gate_check.py` | 门禁在 15 个场景下是否逐条证伪（YAML 真源 / 产物漂移 / 缺输入 / 锁） |
| `a4_gen_check.py` | 沙箱重生成是否逐字节不变（C0~C3、C5、C6）；`--self-test` 证伪"预置漂移不改原树" |
| `mux_cfg_check.py` / `rte_cfg_check.py` | MUX、RTE 端口的生成规则是否"合法能过、非法必拒"（直接喂新工具 `boardgen`） |
| `rte_portmap_check.py` | 换项目是否真的只改 `board.yaml` |
| `rte_sched_check.py` | 调度表规则与变体运行是否正确 |
| `a6_budget.py` | 资源是否还有余量 |

## 不要做什么

- 不要让脚本"顺手修一下"——发现问题就报告，修是另一件事；
- 不要用退出码 0 掩盖失败：回归基线会因此把红的说成绿的。
