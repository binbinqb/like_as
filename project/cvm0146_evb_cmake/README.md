# CVM0146 EVB 固件构建

默认入口是仓库根目录的 `.\build.bat`。也可以从根目录直接调用 CMake。使用 Ninja、Python 3.12（安装 `kconfiglib`）和 Arm GNU GCC 10.3.1。

```powershell
.\build.bat --app=App
.\build.bat --app=AppB
.\build.bat --app=Boot
```

裁剪版构建命令如下。它在默认 `app.conf` 上加载 `profiles/no-shell.conf`，关闭 `CONFIG_MODULE_SHELL`，产物放在 `build/cmake_app_no_shell/`。

```powershell
.\build.bat --profile=no-shell
```

裁剪版保留 UART 启动日志以及 CAN0 控灯、CAN1 回报功能。Shell 模块、命令源码、Shell 参数生成和运行入口都随开关关闭。直接使用 CMake 时，可通过 `-DLIKEAS_APP_CONFIG_FRAGMENT=<绝对路径>` 指定配置片段。

GCC 默认位于 `C:/app/GCC/10.3.1`。其他安装位置可在首次配置时传入 `-DTOOLCHAIN_DIR=<工具链根目录>`。

| 镜像 | 构建目录 | 向量表地址 |
| --- | --- | --- |
| App | `build/cmake_app/` | `0x00020000` |
| AppB | `build/cmake_app_b/` | `0x00090000` |
| Boot | `build/cmake_boot/` | `0x00000000` |

每个目录产出对应镜像的 `.exe`（ELF）、`.s19`、`.map` 和 `compile_commands.json`。直接调用 CMake 时，首次配置传入 `-DLIKEAS_IMAGE=AppB` 或 `-DLIKEAS_IMAGE=Boot` 并选择对应构建目录。

- `app.conf` 是 App 和 AppB 的 Kconfig 输入。通过 `-DLIKEAS_APP_CONFIG=<绝对路径>` 可选其他配置文件。现有 App 的初始化、调度与通信表依赖的模块和平台能力须启用，CMake 在配置阶段检查这些依赖。可选的通用 DET 参数检查默认关闭，与旧 App 的构建宏一致。
- `cmake/` 存放工具链、配置生成规则和 App 的模块装配。App 指定使用哪些模块、向模块传入哪份项目配置。模块目录各自维护 `Kconfig`、`CMakeLists.txt`、公共头和源码，CVM0146 平台维护适配及 SDK 的源码清单。
- 业务源码、模块参数和链接脚本来自 `../cvm0146_evb`。默认 App 的初始化和调度顺序由 `app/src/runtime/EcuM_Cfg.c` 维护。模块配置源可显式使用所属模块的私有类型。Board、Shell 和 Kconfig 的生成物位于构建目录。
- Boot 使用 `boot.conf`、自有的诊断配置和链接脚本，沿用 `-Os` 与最小平台初始化。可用 `BOOT_FORCE_UDS=1` 构建停留在 UDS 的开发镜像。追加 `--prod` 可关闭开发启动回退。
- 通信参数沿用 `tools/config.py sync` 的校验和生成流程。缺客户 DBC 时，按该流程的规则使用已入库的配置产物。要重新生成实际通信表，需要提供项目对应的 DBC。
