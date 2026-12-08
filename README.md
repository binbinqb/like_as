# like_as

基于 [autoas/as](https://github.com/autoas/as) 移植到 CVM0146 的裸机车身控制器原型。工程包含双路 CAN、UDS、DFlash Fee/NvM 和 A/B Bootloader。应用通过 RTE 和 IoHwAb 访问通信信号和板级 I/O。

已在台架验证一条完整业务：CAN1 下发控制，LED 状态机驱动输出，CAN0 周期上报状态。验收覆盖启动、停止、无效命令、超时和恢复。详见 [LED 闭环业务](doc/设计评审/LED闭环业务.md)。

## 构建

默认 App 使用 Kconfig、CMake（3.20 或更新）、Ninja 和 Arm GNU GCC **10.3.1**。将 CMake 和 Ninja 加入 `PATH`，在 Python 3.12 中安装下方依赖。构建脚本默认从 `C:/app/GCC/10.3.1` 查找工具链，可通过 `PYTHON` 和 `ARMGCC` 指定本机安装位置。

新电脑从 [Windows 换机搭建手册](doc/Windows换机搭建手册.md) 开始。

```powershell
python -m pip install kconfiglib jinja2 ply cantools
.\build.bat --app=App
```

`cvm0146_evb` 是默认项目。可显式传入 `--project=cvm0146_evb`，也可进入项目的 `app/` 或 `boot/` 直接运行工程内的 `build.bat`。Boot、AppB 和单库目标仍使用 SCons，构建这些目标时另装 `scons==4.11.1`。

| 目标 | 向量表地址 | 用途 |
| --- | --- | --- |
| `Boot` | `0x00000000` | 启动、选槽和更新 |
| `App` | `0x00020000` | A 槽应用，默认构建目标 |
| `AppB` | `0x00090000` | B 槽应用 |

App 的 ELF、S19、Map 和编译数据库位于 `build/cmake_app/`。功能配置入口是 [app.conf](project/cvm0146_evb_cmake/app.conf)。运行 `.\build.bat --generate` 只生成 App 配置，运行 `.\build.bat -c` 清理 App 构建产物。AppB 和 Boot 的固件仍分别输出到原 app 和 boot 目录的 `build/nt/CM4GCC/<目标>/`。VS Code 按 **Ctrl+Shift+B** 构建 App，通过任务面板可构建 Boot、AppB 或刷新 clangd 索引。详见 [VS Code 环境手册](doc/VSCode环境使用手册.md)。

## 目录和入口

| 位置 | 内容 |
| --- | --- |
| [App 构建工程](project/cvm0146_evb_cmake/) | Kconfig 配置、CMake 入口和工具链定义 |
| [App 源码](project/cvm0146_evb/app/) | 应用、RTE、IoHwAb 和业务 |
| [Boot 工程](project/cvm0146_evb/boot/) | Bootloader |
| [src/platform](src/platform/) | CVM0146 平台适配和主机测试 |
| [infras](src/infras/) | 通信、诊断、存储和系统基础软件 |
| [tools](tools/README.md) | 构建、配置生成、主机测试和台架工具 |
| [doc](doc/) | 设计资料、操作手册和[历史验收记录](doc/历史验收记录.md) |

[MCU 与 MCAL 接口](doc/MCU与MCAL接口.md)用 GPIO、CAN 和 ADC 说明通用接口怎样接到 CVM0146。

配置维护和生成入口见[配置层约定](doc/配置层约定.md)。本仓库使用已入库的通信配置进行构建。重新生成客户通信配置需要本地 OEM DBC，客户资料由项目方单独管理。台架与静态用例见[通信回归基线](doc/设计评审/通信栈回归基线.md)。

本项目用于工程评估和学习。上游 AS 采用 GPLv3 和商业双许可，详见 [AS 许可说明](https://github.com/autoas/as#license)。
