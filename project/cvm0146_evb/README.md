# CVM0146 EVB 固件构建

默认入口是仓库根目录的 `.\build.bat`。也可以从根目录直接调用 CMake。使用 Ninja、Python 3.12（安装 `kconfiglib`、`PyYAML`）和 Arm GNU GCC 10.3.1。

```powershell
.\build.bat --app=App
.\build.bat --app=AppB
.\build.bat --app=Boot
```

裁剪版构建命令如下。它在默认 `app/app.conf` 上加载 `app/profiles/no-shell.conf`，关闭 `CONFIG_MODULE_SHELL`，产物放在 `app/build/app_a-no-shell/`。

```powershell
.\build.bat --profile=no-shell
```

裁剪版保留 UART 启动日志以及 CAN0 控灯、CAN1 回报功能。Shell 模块、命令源码、Shell 参数生成和运行入口都随开关关闭。直接使用 CMake 时，可通过 `-DLIKEAS_APP_CONFIG_FRAGMENT=<绝对路径>` 指定配置片段。

工具链位置只由环境变量 `ARMGCC` 决定。每个工程自带 `CMakePresets.json`，也可以直接用 preset 构建：`cmake --preset app_a`（或 `app_b` / `app_a-no-shell` / `app_b-no-shell` / `boot`），构建目录由 preset 指定。

| 镜像 | 构建目录 | 向量表地址 |
| --- | --- | --- |
| App | `app/build/app_a/` | `0x00020000` |
| AppB | `app/build/app_b/` | `0x00090000` |
| Boot | `boot/build/` | `0x00000000` |

每个构建树内部分四层：`kconfig/`（配置解析）、`generated/`（板级 / Shell 生成物）、`obj/`（BSW 与平台的中间目标）、`firmware/`（唯一交付物：`.exe` / `.s19` / `.map`）。CMake 与 Ninja 自己的文件留在构建树根。

每个目录产出对应镜像的 `.exe`（ELF）、`.s19`、`.map` 和 `compile_commands.json`。直接调用 CMake 时，首次配置传入 `-DLIKEAS_IMAGE=AppB` 或 `-DLIKEAS_IMAGE=Boot` 并选择对应构建目录。

- `app/app.conf` 与 `boot/boot.conf` 是各自的 Kconfig 输入。通过 `-DLIKEAS_APP_CONFIG=<绝对路径>` 可选其他配置文件。现有 App 的初始化、调度与通信表依赖的模块和平台能力须启用，CMake 在配置阶段检查这些依赖。可选的通用 DET 参数检查默认关闭，与旧 App 的构建宏一致。
- 每个固件工程只有一个 `CMakeLists.txt`：只声明源、模块、槽位与编译宏。工具链、Kconfig 求值、板级 / Shell 生成、链接与产物机制由仓库根的 [cmake/likeas_image.cmake](../../cmake/likeas_image.cmake) 统一提供，App 与 Boot 共用。模块目录各自维护 `Kconfig`、`CMakeLists.txt`、公共头和源码，CVM0146 平台维护适配及 SDK 的源码清单。`tools/build/generate_config.py` 是两个工程共用的板级生成入口（实现位于 `tools/new_config_tool/boardgen/`）。
- 业务源码、模块参数和链接脚本在本目录的 `app/`、`boot/` 下。默认 App 的初始化和调度顺序由 `app/src/runtime/EcuM_Cfg.c` 维护。模块配置源可显式使用所属模块的私有类型。Board、Shell 和 Kconfig 的生成物位于构建目录。
- Boot 使用 `boot.conf`、自有的诊断配置和链接脚本，沿用 `-Os` 与最小平台初始化。可用 `BOOT_FORCE_UDS=1` 构建停留在 UDS 的开发镜像。追加 `--prod` 可关闭开发启动回退。
- 通信参数沿用 `tools/config/config.py sync` 的生成流程：真源是本目录 `config/*.yaml` 与 `app/config/Shell/Shell.json`，产物直接写回入库路径。生成不需要客户 DBC；DBC 只是历史迁移输入，客户资料由项目方单独管理。
