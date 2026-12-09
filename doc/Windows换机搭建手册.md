# like_as Windows 换机搭建手册

适用于 Windows x64 上的 CVM0146 开发。首次迁移先完成三个固件目标的本地构建，再接 J-Link、串口和 Kvaser 做台架验证。平时使用 CMake/Ninja、Arm GNU GCC 和 VS Code。

## 1. 安装工具

| 用途 | 工具 | 与当前仓库配置一致的路径 |
| --- | --- | --- |
| 拉取仓库 | [Git for Windows](https://git-scm.com/install/windows) | `git` 可在 PowerShell 中运行 |
| 运行构建脚本 | [Python 3.12 Windows x64](https://www.python.org/downloads/release/python-31210/) | `%LOCALAPPDATA%\Programs\Python\Python312\python.exe` |
| 交叉编译 | [Arm GNU Embedded Toolchain 10.3-2021.10](https://armkeil.blob.core.windows.net/developer/Files/downloads/gnu-rm/10.3-2021.10/gcc-arm-none-eabi-10.3-2021.10-win32.zip)，GCC 版本 **10.3.1** | `C:\app\GCC\10.3.1\bin\arm-none-eabi-gcc.exe` |
| 编辑和代码跳转 | [VS Code Windows x64](https://code.visualstudio.com/Download) 和 [clangd 21.1.8](https://github.com/clangd/clangd/releases/tag/21.1.8) | `C:\app\clangd\clangd_21.1.8\bin\clangd.exe` |

GCC 压缩包解压后，把含 `bin`、`arm-none-eabi` 和 `lib` 的整层目录放到 `C:\app\GCC\10.3.1`。工具链位置**只**由环境变量 `ARMGCC` 决定，构建脚本不内置默认值：

```powershell
setx ARMGCC C:\app\GCC\10.3.1      # 装到别处就改这里，之后重开终端
```

`PYTHON` 可选，不设时默认用 `%LOCALAPPDATA%\Programs\Python\Python312\python.exe`。若要用 clangd 跳转，再把 `%ARMGCC%\bin` 加入 `PATH`（构建本身不需要，clangd 需要它来查系统头）。仓库内已有构建所用的 CVM0146 SDK 源码。

## 2. 克隆并构建

在计划存放仓库的目录打开 PowerShell。目录可以换盘，先选路径较短且不含空格的位置。

```powershell
git clone https://github.com/binbinqb/like_as.git
Set-Location like_as

$python = Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'
& $python -m pip install jinja2 ply cantools kconfiglib
& $python -c "import kconfiglib; print('kconfiglib ok')"
cmake --version
ninja --version
& 'C:\app\GCC\10.3.1\bin\arm-none-eabi-gcc.exe' --version

.\build.bat --app=Boot -j8
.\build.bat --app=App -j8
.\build.bat --app=AppB -j8
```

构建完成后，App 的产物在 `project/cvm0146_evb/app/build/app_a/firmware/`，AppB 在 `project/cvm0146_evb/app/build/app_b/firmware/`，Boot 在 `project/cvm0146_evb/boot/build/firmware/`。同名 `.exe` 是 ARM ELF，目录内也有 `.s19` 和 `.map`。用 Map 或 `arm-none-eabi-readelf -S` 核对 `.interrupts` 地址。

| 目标 | 向量表地址 |
| --- | --- |
| `Boot` | `0x00000000` |
| `App` | `0x00020000` |
| `AppB` | `0x00090000` |

新克隆缺客户 DBC 时，配置检查可能显示 `DEGRADE`。此时上面的命令使用仓库已提交的通信配置构建。需要改通信矩阵或重新生成相关配置时，按第 5 节准备输入。

## 3. VS Code

以下命令适用于 VS Code 的 Windows 用户安装。如果用系统安装，可以从扩展面板按同样的扩展 ID 安装。

```powershell
$code = Join-Path $env:LOCALAPPDATA 'Programs\Microsoft VS Code\bin\code.cmd'
& $code --install-extension llvm-vs-code-extensions.vscode-clangd
& $code --install-extension marus25.cortex-debug
& $code --install-extension ms-vscode.vscode-serial-monitor

& $python tools/gen_compdb.py
& $code .
```

按 **Ctrl+Shift+B** 构建 `App`。通过 **运行任务** 可选 `build Boot`、`build AppB` 和 `gen compdb`。后者在本机生成 `compile_commands.json`，换机后重新生成一份。工具安装路径和示例不同时，核对 [.clangd](../.clangd) 的 `Compiler`（需要 `%ARMGCC%\bin` 在 PATH，clangd 靠它查系统头），以及 [launch.json](../.vscode/launch.json) 里由 `${env:ARMGCC}` 展开的 GDB 与 J-Link 路径。

## 4. 台架、调试和烧录

| 用途 | 安装和接线 | 检查 |
| --- | --- | --- |
| J-Link 调试下载 | [SEGGER J-Link Software and Documentation Pack](https://www.segger.cn/downloads/jlink/)、J-Link 探针和 CVM0146 的厂商器件支持 | 当前 VS Code 配置使用 `C:\app\Jlink\JLink_V898\JLinkGDBServerCL.exe` 和 JTAG。软件装到其他位置时更新 `launch.json`。识别不到 `CVM0146` 或找不到 PFlash 烧录算法时，先部署匹配的器件支持 |
| 外设寄存器视图 | 从授权的厂商 SDK 取 `CVM014x.svd`，放到 `%LOCALAPPDATA%\CVA\CVM014x.svd` | VS Code 按 F5 后在 Peripheral Viewer 查看寄存器。SVD 用于显示寄存器，烧录算法由器件支持提供 |
| UART2 控制台 | 板卡 USB 串口驱动或 USB 转串口适配器，Python 包 `pyserial` | 在本机确认实际 COM 口，按 **115200、8N1、无流控** 打开 |
| CAN 台架 | [Kvaser Windows 驱动和 CANlib](https://kvaser.com/downloads/)，双通道 Kvaser，Python 包 `python-can` | 接 **索引 0 → CAN0，索引 1 → CAN1**，两路 **500 kbit/s**。按台架接线配置终端电阻 |

```powershell
& $python -m pip install pyserial python-can
& $python -m serial.tools.list_ports -v
& $python -c "import can; print(can.detect_available_configs(interfaces='kvaser'))"
& $python tools/led_loop_check.py --static
```

接好独立 EVB 台架并确认已启动相应镜像后，运行 `& $python tools/led_loop_check.py`，核对控制、输出状态、超时和恢复。空白板的调试下载先用 Boot，再按槽位下载 App；日常刷新应用时选择对应槽位的镜像。完整操作见 [VS Code 环境使用手册](VSCode环境使用手册.md)和 [LED 闭环业务](设计评审/LED闭环业务.md)。

仓库还保留两类需要核对本机路径的入口。部分台架脚本的自动复位仍使用旧的 J-Link 安装路径和 SWD 参数，应按本机探针与接线核对，或按用例支持的选项手动复位。VS Code 中带 `CSpyBat` 的烧录任务依赖 IAR EWARM、对应参考工程和器件支持，仅在需要复用那套验收流程时准备。

## 5. 可选环境和要迁移的资料

| 任务 | 额外准备 |
| --- | --- |
| 主机单元测试 | Windows x64 宿主 C 编译器。`rte_portmap` / `rte_sched` 两项回归需要 `gcc.exe`，端口绑定检查还要同目录的 `nm.exe`。推荐 [WinLibs](https://winlibs.com/) 的独立构建解压到 `C:\app\mingw`（`tools/host/host_build.py` 会先找 PATH，再到该目录）；Arm GNU GCC 只用于固件交叉编译 |
| 配置编辑器 | `& $python -m pip install PyQt5` |
| Excel 通信矩阵转换 | `& $python -m pip install openpyxl` |
| 重生成客户通信配置 | 从授权渠道恢复 `project/cvm0146_evb/config/dbc/can0.dbc` 和 `can1.dbc`，核对矩阵版本后执行 `& $python tools/config/config.py generate`。详细流程见[配置层约定](配置层约定.md) |

换机前记录当前固件对应的 Git 提交、客户矩阵版本、J-Link 接口和 Kvaser 通道映射。客户 DBC、诊断资料和厂商器件包通过授权渠道单独迁移。目标固件、生成的板级配置、编译数据库和索引缓存由新电脑按步骤重建。

改了通信 JSON 后，先生成并核对对应 C 配置，再把该镜像用于验收。全新克隆缺 DBC 和本地生成记录时，构建成功本身无法证明新 JSON 已进入固件。

## 6. 验收

- 三个构建目标成功，向量表地址与第 2 节一致。
- VS Code 能通过快捷键编译，clangd 能从应用入口跳到项目头文件。
- 有台架时，分别确认 J-Link 能连接、UART2 有启动输出、Kvaser 枚举出两个通道，再跑 LED 闭环。
- 全量静态回归可用 `& $python tools/checks/regress_comm.py --static-only` 检查。没有 OEM DBC 生成产物或宿主 MinGW 的电脑，相关用例可能因输入或工具缺失而失败。回归日志在 `build/regress/`。

2026-12-07 用 `ce61980` 的干净检出和新建的 Python 3.12 虚拟环境验证了 Boot、App、AppB 的构建和向量表地址。该次验证使用已入库的通信配置，重新生成了 160 条编译数据库记录，clangd 检查 `led_biz.c` 通过。台架验收在新机接好设备后单独执行。
