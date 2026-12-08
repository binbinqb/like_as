# 工具索引

从仓库根目录执行下面的命令。

| 任务 | 入口 |
| --- | --- |
| 构建固件 | `.\build.bat --app=App`、`--app=AppB`、`--app=Boot` 均使用 Kconfig + CMake + Ninja + GCC |
| 刷新 VS Code 的 App 索引 | 运行 VS Code 的 `gen compdb` 任务，或执行 `.\build.bat --generate` |
| 核对 PDU 注册 | `python tools/config.py check-pdu` |
| 同步配置 | `python tools/config.py sync`。生成客户通信配置需要本地 DBC |
| 查看或编辑配置 | `python tools/config_view.py --open` 或 `python tools/config_editor.py` |
| 生成开发路线图 | `python tools/roadmap_build.py` |
| 跑通信静态回归 | `python tools/regress_comm.py --static-only` |
| 跑台架回归 | `python tools/regress_comm.py --hw-only`。用 `--only led_loop` 可单跑 LED 闭环 |
| 跑主机业务测试 | `python tools/host_build.py`，需要可用的 Windows 宿主 C 编译器 |

台架用例需要对应固件、串口和 Kvaser。单项 `m*_check.py` 用于查特定模块的行为，按[历史验收记录](../doc/历史验收记录.md)核对它的固件、接线和前置条件。通信回归当前执行的用例列表以 [regress_comm.py](regress_comm.py) 为准。

`building.py`、`gen_gate.py`、`generator/`、`sync_*.py` 和 `json.editor/` 为构建或配置入口提供实现。`tests/fixtures/` 和 `syn_dbc/` 提供合成测试输入。配置格式与生成约定见[配置层约定](../doc/配置层约定.md)。
