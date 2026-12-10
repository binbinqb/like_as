# like_as

基于 [autoas/as](https://github.com/autoas/as) 移植到 CVM0146 的裸机车身控制器原型。工程包含双路 CAN、UDS、DFlash Fee/NvM 和 A/B Bootloader。应用通过 RTE 和 IoHwAb 访问通信信号和板级 I/O。

已在台架验证一条完整业务：CAN1 下发控制，LED 状态机驱动输出，CAN0 周期上报状态。验收覆盖启动、停止、无效命令、超时和恢复。详见 [LED 闭环业务](doc/设计评审/LED闭环业务.md)。

## 构建

App、AppB 和 Boot 使用 Kconfig、CMake（3.20 或更新）、Ninja 和 Arm GNU GCC **10.3.1**。将 CMake 和 Ninja 加入 `PATH`，在 Python 3.12 中安装下方依赖。工具链位置**只**从环境变量 `ARMGCC` 读取（例如 `setx ARMGCC C:\app\GCC\10.3.1` 后重开终端），仓库与脚本不内置机器路径；`PYTHON` 可指定解释器。

新电脑从 [Windows 换机搭建手册](doc/Windows换机搭建手册.md) 开始。

```powershell
python -m pip install kconfiglib jinja2 ply cantools
.\build.bat --app=App
.\build.bat --app=AppB
.\build.bat --app=Boot
.\build.bat --app=App --flash        # 构建后直接用 J-Link 烧写并复位运行
```

`--flash` 是显式动作，默认不烧；首次部署或改过 Boot 时用 `--flash-boot`（先烧 Boot 再烧 App）。

`cvm0146_evb` 是默认项目，可显式传入 `--project=cvm0146_evb`。三个固件目标统一由 CMake/Ninja 构建，SCons 已移除。

每个固件工程自带 `CMakePresets.json`，构建入口除了 `build.bat` 还有 preset（工具链、构建目录、Kconfig 输入都由它带出）：

```powershell
cd project/cvm0146_evb/app
cmake --preset app_a          # app_b / app_a-no-shell / app_b-no-shell
cmake --build build/app_a
```

| 目标 | 向量表地址 | 构建目录 |
| --- | --- | --- |
| `Boot` | `0x00000000` | `project/cvm0146_evb/boot/build/` |
| `App` | `0x00020000` | `project/cvm0146_evb/app/build/app_a/` |
| `AppB` | `0x00090000` | `project/cvm0146_evb/app/build/app_b/` |

每个构建树内部分四层：`kconfig/` 配置解析、`generated/` 生成代码、`obj/` 中间目标、`firmware/` 交付固件（`.exe` / `.s19` / `.map`）；CMake 与 Ninja 自己的文件留在构建树根。

三个目录分别输出对应镜像的 ELF、S19、Map 和编译数据库。App 和 AppB 共用 [app.conf](project/cvm0146_evb/app/app.conf)，Boot 使用 [boot.conf](project/cvm0146_evb/boot/boot.conf)。每个固件工程只有一个 `CMakeLists.txt`，构建入口按 [project.json](project/cvm0146_evb/project.json) 声明的镜像归属选择工程目录。可对选定镜像追加 `--generate` 仅生成配置，或追加 `-c` 清理。VS Code 按 **Ctrl+Shift+B** 构建 App，通过任务面板可构建 Boot、AppB 或刷新 clangd 索引。详见 [VS Code 环境手册](doc/VSCode环境使用手册.md)。

## 目录和入口

| 位置 | 内容 |
| --- | --- |
| [项目根](project/cvm0146_evb/) | project.json、两个工程共用的板级与通信配置、板级生成脚本 |
| [App 源码](project/cvm0146_evb/app/) | 应用、RTE、IoHwAb 和业务 |
| [Boot 工程](project/cvm0146_evb/boot/) | Bootloader |
| [src/platform](src/platform/) | CVM0146 平台适配和主机测试 |
| [infras](src/infras/) | 通信、诊断、存储和系统基础软件 |
| [tools](tools/README.md) | 构建、配置生成、主机测试和台架工具 |
| [doc](doc/) | 设计资料、操作手册和[历史验收记录](doc/历史验收记录.md) |

[MCU 与 MCAL 接口](doc/MCU与MCAL接口.md)用 GPIO、CAN 和 ADC 说明通用接口怎样接到 CVM0146。

配置维护和生成入口见[配置层约定](doc/配置层约定.md)。本仓库使用入库的通信配置进行构建；生成器只读入库的 YAML 真源（`project/cvm0146_evb/config/*.yaml` 等），客户 OEM DBC 不再是构建/生成输入，客户资料由项目方单独管理。台架与静态用例见[通信回归基线](doc/设计评审/通信栈回归基线.md)。

本项目用于工程评估和学习。上游 AS 采用 GPLv3 和商业双许可，详见 [AS 许可说明](https://github.com/autoas/as#license)。

> **许可（2026-12-10）：** 本项目自有代码采用 **MIT**，见 [LICENSE](LICENSE)；
> 第三方与过渡期的 AS 派生代码见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
>
> **重构目标：许可自主化。** 仓库要逐步移除全部 AS 派生代码与 AS 生成器，
> 改为自有实现；当前仍处于过渡期，**不要再新增对 AS 代码/生成器的依赖**。
> 替换顺序与许可规则见 [通信栈重构方案](doc/设计评审/CAN协议栈规范符合性与重写方案.md)。
