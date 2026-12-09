# 工具索引

从仓库根目录执行下面的命令。

| 任务 | 入口 |
| --- | --- |
| 构建固件 | `.\build.bat --app=App`、`--app=AppB`、`--app=Boot` 均使用 Kconfig + CMake + Ninja + GCC |
| 烧写与上板验收 | `python tools/build_flash/flash.py`、`tools/build_flash/uds_flash.py`、`tools/build_flash/boot_accept.py` |
| 刷新 VS Code 的 App 索引 | 运行 VS Code 的 `gen compdb` 任务，或执行 `.\build.bat --generate` |
| 核对 PDU 注册 | `python tools/config.py check-pdu` |
| 同步配置 | `python tools/config.py sync`。生成客户通信配置需要本地 DBC |
| 查看或编辑配置 | `python tools/config_view.py --open` 或 `python tools/config_editor.py` |
| 生成开发路线图 | `python tools/roadmap_build.py` |
| 跑通信静态回归 | `python tools/regress_comm.py`（全部为静态用例，不需要硬件） |
| 跑主机业务测试 | `python tools/host_build.py`，需要可用的 Windows 宿主 C 编译器 |
| 体积与栈预算 | `python tools/a6_budget.py`，需要已构建的 App 镜像 |

## 目录

| 位置 | 内容 |
| --- | --- |
| `build_flash/` | 构建、烧写与上板验收脚本 |
| `generator/` | 配置生成器（JSON → `Xxx_Cfg.c/h`） |
| `menuconfig/` | Kconfig 桥（`.conf` → `autoconf.h` / `modules.env`） |
| `json.editor/` | 上游收编的配置编辑器，`config_editor.py` 在其上做适配 |
| `CAN_diagnostic/` | 独立的 CAN 诊断小工具，自带 `requirements.txt` |

`gen_gate.py`、`sync_can.py`、`sync_canif.py`、`sync_pdur.py`、`mat_report.py`、
`can_table_check.py`、`can_table_dump.py`、`a4_gen_check.py` 为配置生成与静态守卫提供
实现，CMake 的生成步骤直接依赖它们，不要单独删除。

上板与业务验收脚本（`m*_check.py`、`a1`~`a9` 系列、LED / Com / CAN 台架用例）已清理；
当时的验收结论保留在[历史验收记录](../doc/历史验收记录.md)。配置格式与生成约定见
[配置层约定](../doc/配置层约定.md)。
