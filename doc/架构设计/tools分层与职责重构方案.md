# tools 分层与职责重构方案

> **状态（2026-12-09）**：本文记录阶段一（目录分层）的设计判断，其后续阶段已由 [构建框架设计方案](构建框架设计方案.md) 取代并全部实施：工具链单源、CMakePresets、镜像机制抽取、边界 lint（B1~B5）、通信同步移出构建图。本文保留当时的依据与风险清单，**不再作为执行依据**。

> 目的：`tools/` 不做杂货铺。每层一个目录、一条边界、一份 README；每个文件只有一个职责；
> 构建链（CMake + Ninja + GCC）能被独立固化，平台配置与烧录都在链外。

## 1. 五条工具边界

| 工具 | 只负责 | 明确不做 |
|---|---|---|
| GCC | `.c → .o → .exe` | 不生成配置、不做代码生成、不做校验 |
| Ninja | 按**文件依赖图**调度命令 | 不懂语义——"改了要重跑"只能靠文件时间戳表达；用 `DEPENDS` 列脚本当指纹属于错用法 |
| CMake | 把"入库源 → 构建目录产物"翻译成 Ninja 可执行的依赖图 | 不生产系统配置、不校验、不烧录、不改写仓库 |
| 系统配置工具 | 生产**入库的**系统配置资产，显式触发 | 不进构建图；构建期只允许只读守门 |
| `tools/` | 按职责分层，每层一目录一边界一 README | 不平铺、不混放 |

## 2. 构建图准入三判据

同时满足才允许进构建图：

1. **输入确定**——只读仓库已跟踪文件，不依赖外部数据（客户 DBC、网络、机器状态）；
2. **产物隔离**——只写构建目录，绝不改写仓库已跟踪文件；
3. **幂等便宜**——重复执行逐字节一致，秒级完成，不需要门禁与降级分支。

**红线**：任何会写仓库的步骤一律链外且必须显式。

## 3. 目标目录树

```
tools/
├── README.md      总索引：五层边界 + 「我想做 X 该去哪层」路由表
├── build/         构建链：CMake/Ninja/GCC 的驱动与 glue
│   ├── README.md
│   ├── build.py             唯一构建入口：读 project.json/preset → 调 cmake
│   ├── toolchain_check.py   cmake / ninja / gcc / python 自检
│   ├── kconfig_bridge.py    ① 配置求值（configure 阶段）
│   └── generate_config.py   ② 板级 / Shell 生成（build 阶段）
├── config/        系统配置工具：生产入库配置资产（链外，显式）
│   ├── README.md
│   ├── paths.py             只放路径与产物定位常量
│   ├── gate.py              只做指纹、门禁、锁
│   ├── inject_block.py      只做 @generated 区块替换
│   ├── sync_can.py / sync_canif.py / sync_pdur.py   各自只生成内容 + 调 inject_block
│   ├── can_table.py         解析 + 比对两个函数组，一个 CLI
│   ├── dbc.py               DBC 解析与导入
│   ├── validate.py          矩阵 / 邮箱 / CanIf / Hoh 对账
│   ├── pdu.py               PDU 注册一致性（只读）
│   ├── sync.py              生成 + 注入 + 拷入的编排
│   └── config.py            只做子命令分发（对外入口不变）
├── checks/        校验与验收：只判断、不产出、不写仓库
│   ├── README.md
│   ├── regress_comm.py      静态回归驱动
│   ├── hardcode_check.py / gen_gate_check.py
│   ├── mux_cfg_check.py / rte_cfg_check.py / rte_portmap_check.py / rte_sched_check.py
│   ├── pdu_route_check.py / can_table_check.py（并入 can_table.py 后只留 CLI 壳）
│   └── a6_budget.py
├── flash/         烧录与上板：链外，依赖硬件，待重写
│   ├── README.md
│   ├── flash.py / uds_flash.py / boot_accept.py / isotp_lite.py
│   └── CAN_diagnostic/
├── host/          宿主侧：另一套构建，独立判据
│   ├── README.md
│   └── host_build.py / source_layout.py
└── generator/     上游 SSAS 收编目录：只读，不改
    └── README.md  来源、许可、为什么不能改
```

每层 README 统一四段：**职责** / **准入与禁止** / **入口命令** / **不要做什么**。

## 4. 逐文件动作

| 目标路径 | 来源 | 动作 | 职责 |
|---|---|---|---|
| `build/build.py` | `build_flash/build_firmware.py` | 重写 | 只做"读配置 → 调 cmake"；旧入口分支删除 |
| `build/toolchain_check.py` | 新增 | 新增 | 四件套版本与路径校验 |
| `build/kconfig_bridge.py` | `menuconfig/kconfig_bridge.py` | 移入 + 内部分段 | 求值 / 渲染产物 / 交互菜单三段 |
| `build/generate_config.py` | `project/cvm0146_evb/tools/generate_app_config.py` | 移入 | 薄驱动，调 `generator/` |
| `config/paths.py` | `gen_gate.py` 前半 | 拆出 | `PROJECT_REL` `CFG_REL` `FIRMWARE_BUILD_REL` `FIRMWARE_OUT_DIR` `APP_BUILD_REL` `APP_BOARD_GEN_REL` `firmware_artifact()` |
| `config/gate.py` | `gen_gate.py` 后半 | 拆出 | `INPUT_*` `ARTIFACTS` `STATE_REL` `LOCK_REL` `compute()` `check()` `load_state()` `save_state()` `acquire_lock()` `release_lock()` |
| `config/inject_block.py` | 三个 `sync_*` 的重复实现 | 抽出 | 定位 `@generated` 区块、替换、缺标记报错、`newline="\n"` 写回 |
| `config/can_table.py` | `can_table_dump.py` + `can_table_check.py` | 合并 | 解析函数组 + 比对函数组，一个 CLI |
| `config/{dbc,validate,pdu,sync}.py` | `config.py` 486 行 | 拆包 | 各自单一职责；`config.py` 只分发 |
| `checks/*` | 现 9 个校验脚本 | 移入 | 只判断 |
| `flash/*` | `build_flash/` 其余 4 个 + `CAN_diagnostic/` | 归档 | 标注链外与待重写 |
| `host/*` | `host_build.py` `source_layout.py` | 移入 | 宿主构建 |
| **删除** | `config_editor.py` + `json.editor/`、`config_view.py`、`roadmap_build.py`、`gen_compdb.py` | 删 | 无代码依赖；`json.editor` 另含上游 GPLv3 代码 |

## 5. import 改法（阶段 1 的关键决策）

移动后跨层引用必须显式。方案采用**包式导入**：

```python
# 每个脚本头部统一三行引导
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, ROOT)

from tools.config import paths          # 跨层：写全路径，依赖关系一眼可见
```

- 依赖方向只允许：`build → config/paths`；`checks → config`；`flash → config/paths`；`host → config/paths`。
- **禁止反向依赖**：`config` 不得 import `build`/`checks`；`generator/` 保持上游原样（它内部是相对导入）。
- 备选方案是"每层 `sys.path` 注入"，改动小但依赖关系仍然隐式——不推荐。

## 6. 五个阶段

| 阶段 | 内容 | 验证 | 回滚 |
|---|---|---|---|
| 1 结构 | 建层级、移文件、改 import 与 `ROOT`、写 7 份 README | 四个构建 + 静态回归 | `git checkout` 阶段分支 |
| 2 拆常量与公共实现 | `gen_gate` → `paths` + `gate`；抽 `inject_block`；合并 `can_table` | 同上 + `a4_gen_check` 验注入逐字节不变 | 同上 |
| 3 `config.py` 拆包 | 486 行拆四个职责模块，入口只分发 | `sync` / `validate` / `check-pdu` / `import-dbc` 逐条对比输出 | 同上 |
| 4 校验约定 | 统一输出格式；`regress_comm` 判定简化为只信退出码 | 静态回归全绿 | 同上 |
| 5 CMake 边界 | 通信同步移出构建图 + 只读守门 + presets + IDE/入口同步 | 四个构建 + 守门正反例 | 同上 |

每阶段单独提交，失败即回退该阶段，不影响已完成的阶段。

## 7. 阶段 2 细节：`gen_gate` 拆分

| 归属 | 名字 | 使用者 |
|---|---|---|
| `paths.py` | `PROJECT_REL` `CFG_REL` `FIRMWARE_BUILD_REL` `FIRMWARE_OUT_DIR` `APP_BUILD_REL` `APP_BOARD_GEN_REL` `firmware_artifact()` | 18 个脚本 |
| `gate.py` | `INPUT_JSON` `INPUT_DBC` `INPUT_GEN_DIR` `INPUT_TOOLS` `ARTIFACTS` `STATE_REL` `LOCK_REL` `STATE_VERSION` `LOCK_STALE_SEC` `cfg_dir()` `compute()` `state_path()` `load_state()` `save_state()` `check()` `acquire_lock()` `release_lock()` | `config.py`、`gen_gate_check.py` |

`gate.py` 只 import `paths`，不反向。改动面：18 处 `from gen_gate import …` 改成 `from tools.config.paths import …`，2 处改成 `gate`。

## 8. 阶段 3 细节：`config.py` 拆包

| 模块 | 职责 | 关键函数 |
|---|---|---|
| `dbc.py` | 解析 DBC、核对 JSON 引用 | `cmd_import` 相关 |
| `validate.py` | 矩阵 / 邮箱 / CanIf / Hoh 对账 | `cmd_validate` |
| `pdu.py` | PDU 注册一致性（只读） | `cmd_check_pdu` |
| `sync.py` | 生成 → 注入 → 拷入 → 静态复核的编排 | `cmd_generate` / `cmd_sync` |
| `config.py` | 只做子命令分发 | `main()` |

对外命令行**完全不变**（`sync` / `validate` / `generate` / `check-pdu` / `import-dbc` + 新增 `verify`）。

## 9. 阶段 4 细节：校验约定

**查证结论**：9 个校验脚本已全部是"失败返回非零"，`regress_comm` 的双重判定是历史包袱。

统一规范：

1. 失败必须非零退出；
2. 末行打印 `N 项失败` 或 `N passed, M failed`；
3. 每条断言带 `[PASS]` / `[FAIL]` 前缀。

`regress_comm` 判定简化为：退出码为准，输出兜底仅保留 `[FAIL]` 关键字检查。

## 10. 阶段 5 细节：CMake 边界

| 改动 | 内容 |
|---|---|
| `app/CMakeLists.txt`、`boot/CMakeLists.txt` | 删除 `config.py sync` 步骤与 `communication.stamp`；删除 7 个脚本 `DEPENDS` 指纹；新增只读守门 |
| 只读守门 | `config.py verify`：复用 `gate.check()`，需要重新生成即判为不一致，报错并提示 `python tools/config.py sync`；无状态文件时只告警（照顾新克隆） |
| `CMakePresets.json` | 项目根，四个 preset：`app_a` / `app_b` / `boot` / `app_a-no-shell`，固定 generator=Ninja、binaryDir、工具链、cache 变量 |
| `.clangd` | `CompilationDatabase` 改为 `project/cvm0146_evb/app/build/app_a`（现指向已不存在的 `build/cmake_app`，索引是坏的） |
| `build.bat` | 指向 `tools/build/build.py`，补 cmake / ninja 检查 |
| `.vscode/tasks.json` | 全部改走 preset |

## 11. 明确不做

- 不改 `tools/generator/`（上游 SSAS，按收编口径保持原样）；
- 不重写 `flash/`（只归档 + README 标注待重写）；
- 不改 C 源码、不改板级配置；
- 不动历史文档（`历史验收记录.md`、`roadmap.json` 里对已删脚本的引用保持原样）。

## 12. 风险

| 风险 | 缓解 |
|---|---|
| import 改法触及 20+ 脚本 | 阶段 1 只搬不改逻辑，四个构建 + 回归兜底 |
| `config.py` 拆包影响日常命令 | 对外 CLI 不变；阶段 3 逐条对比输出 |
| 守门在无状态文件时误报 | 无状态只告警不失败 |
| `regress_comm` 判定简化后漏判 | 保留 `[FAIL]` 关键字兜底 |
