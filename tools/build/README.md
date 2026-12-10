# build/ —— 构建链

## 职责

把**入库的源**变成**构建目录里的物**。这里是 CMake + Ninja + GCC 的驱动与 glue，
以及被 CMake 调用的两类脚本。

## 准入与禁止

**允许**（必须同时满足输入确定 / 产物隔离 / 幂等便宜）：

| 类型 | 脚本 | 产物 |
|---|---|---|
| ① 配置求值 | `kconfig_bridge.py` | `build/<树>/kconfig/` 下的 `autoconf.h`、`modules.env` |
| ② 入库 YAML → 代码 | `generate_config.py`（调 `tools/new_config_tool/boardgen/`） | `build/<树>/generated/` 下的 `.c/.h` |

> 通信配置（`config/*_Cfg.c/h`）是**入库源码**，构建期只读、不在这里生成或同步；
> 漂移由 `tools/config/config.py sync --check` 守门。

**禁止**：

- 任何会改写仓库已跟踪文件的步骤（系统配置同步属于 `config/`，不在这里）；
- 任何依赖外部数据的步骤（客户 DBC 等）；
- 任何校验、验收、烧录（分别属于 `checks/`、`flash/`）。

## 入口命令

```powershell
python tools/build/build.py --app=App          # 或根目录 .\build.bat --app=App
python tools/build/build.py --app=AppB
python tools/build/build.py --app=Boot
python tools/build/build.py --app=App --profile=no-shell
python tools/build/build.py --app=App --flash  # 构建成功后用 J-Link 烧写并运行
python tools/build/build.py --app=App --flash-boot  # 首次部署：先烧 Boot 再烧 App
python tools/build/build.py --app=App --reproducible  # 固定 __DATE__/__TIME__，用于 payload 复现
python tools/build/toolchain_check.py          # 四件套自检
python tools/build/kconfig_gui.py             # 功能开关 GUI（推荐）
python tools/build/kconfig_bridge.py menuconfig  # 终端菜单（无图形环境时用）
python tools/build/kconfig_bridge.py list
```

## 不要做什么

- 不要在 CMakeLists 里用 `DEPENDS` 列一串脚本当"逻辑指纹"——Ninja 只认文件，
  逻辑依赖要靠产物与状态文件表达；
- 不要为了"少一个文件"把校验脚本塞进来：校验不产出任何东西。

## 可复现构建

固件 banner 使用 `__DATE__/__TIME__`，默认构建带真实时间戳。发布/验收需要
"四镜像 payload 逐字节可复现"时加 `--reproducible`（默认 `--source-date-epoch=0`，
可用 `--source-date-epoch <秒>` 指定发行时间戳），GCC 据此固定日期宏；
用 `python tools/checks/s19_payload_hash.py <s19>...` 比对剔除 S0 头后的 payload 哈希。
