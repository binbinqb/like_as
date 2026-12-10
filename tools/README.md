# 工具索引

`tools/` 按职责分六层，每层一个目录、一条边界、一份 README。不设平铺杂货铺。

## 五条工具边界

| 工具 | 只负责 | 明确不做 |
|---|---|---|
| GCC | `.c → .o → .exe` | 不生成配置、不做代码生成、不做校验 |
| Ninja | 按**文件依赖图**调度命令 | 不表达逻辑依赖——不要用 `DEPENDS` 列脚本当指纹 |
| CMake | 把"入库源 → 构建目录产物"翻译成 Ninja 可执行的依赖图 | 不生产系统配置、不校验、不烧录、不改写仓库 |
| 系统配置工具 | 生产**入库的**配置资产，显式触发 | 不进构建图；构建期只允许只读守门 |
| `tools/` | 按职责分层 | 不平铺、不混放 |

## 构建图准入三判据

同时满足才能进构建图：**输入确定**（只读已跟踪文件）、**产物隔离**（只写构建目录）、
**幂等便宜**（逐字节可复现、秒级）。

> 红线：任何会写仓库的步骤，一律链外且必须显式。

## 路由表

| 我想做… | 去哪层 | 入口 |
|---|---|---|
| 构建固件 | `build/` | `python tools/build/build.py --app=App`（或根 `build.bat`） |
| 检查工具链是否就绪 | `build/` | `python tools/build/toolchain_check.py` |
| 改功能开关 | `build/` | `python tools/build/kconfig_bridge.py menuconfig` |
| 看当前启用了什么 | `build/` | `python tools/build/kconfig_bridge.py list` |
| 更新通信配置（入库） | `config/` | `python tools/config/config.py sync` |
| 校验配置一致性 | `config/` | `python tools/config/config.py check-pdu` |
| 跑静态回归 | `checks/` | `python tools/checks/regress_comm.py` |
| 许可边界（禁止新增 AS 依赖） | `checks/` | `python tools/checks/license_check.py` |
| 烧录固件 | `flash/` | `python tools/flash/flash.py --image App --run` |
| 上板验收 | `bench/` | `python tools/bench/led_loop_check.py` |
| 跑宿主业务用例 | `host/` | `python tools/host/host_build.py` |

## 依赖方向

只允许：`build → config`、`checks → config`、`flash → config`、`bench → config`、
`host → config`。**禁止反向依赖**（`config` 不得 import `build` / `checks`）。
跨层一律写全路径（`from tools.common.project import ...`），依赖关系一眼可见。

## 关于 `generator/`

`tools/generator/` 是从上游 autoas 收编的生成器目录，**只读、不改**：文件头带 SSAS
版权，适配一律写在 `tools/config/` 与 `tools/build/` 侧，这样以后重新收编只需覆盖
该目录。

## 历史说明

上板与业务验收脚本（`m*_check.py`、`a1`~`a9` 系列、LED / Com / CAN 台架用例）已清理，
当时的验收结论保留在[历史验收记录](../doc/历史验收记录.md)。配置格式与生成约定见
[配置层约定](../doc/配置层约定.md)。
