# CVM0146 EVB 单 App

默认入口是仓库根目录的 `.\build.bat`。也可以从根目录直接调用 CMake。使用 Ninja、Python 3.12（安装 `kconfiglib`）和 Arm GNU GCC 10.3.1。

```powershell
cmake -S project/cvm0146_evb_cmake -B build/cmake_app -G Ninja
cmake --build build/cmake_app --parallel
```

GCC 默认位于 `C:/app/GCC/10.3.1`。其他安装位置可在首次配置时传入 `-DTOOLCHAIN_DIR=<工具链根目录>`。

构建目录产出 `App.exe`（ELF）、`App.s19`、`App.map` 和 `compile_commands.json`。镜像沿用现有 App 的向量表地址 `0x00020000`，适用于同一应用烧录地址。

- `app.conf` 是此 App 的 Kconfig 输入。通过 `-DLIKEAS_APP_CONFIG=<绝对路径>` 可选其他配置文件。现有 App 的初始化、调度与通信表依赖的模块和平台能力须启用，CMake 在配置阶段检查这些依赖。可选的通用 DET 参数检查默认关闭，与旧 App 的构建宏一致。
- `cmake/` 存放工具链、配置生成规则和 App 的模块装配。App 指定使用哪些模块、向模块传入哪份项目配置。模块目录各自维护 `Kconfig`、`CMakeLists.txt`、公共头和源码，CVM0146 平台维护适配及 SDK 的源码清单。
- 业务源码、模块参数和链接脚本来自 `../cvm0146_evb`。默认 App 的初始化和调度顺序由 `app/src/runtime/EcuM_Cfg.c` 维护。模块配置源可显式使用所属模块的私有类型。Board、Shell 和 Kconfig 的生成物位于构建目录。
- 通信参数沿用 `tools/config.py sync` 的校验和生成流程。缺客户 DBC 时，按该流程的规则使用已入库的配置产物。要重新生成实际通信表，需要提供项目对应的 DBC。
