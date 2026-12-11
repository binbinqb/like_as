# build/ —— 构建链

## 职责

把**入库的源**变成**构建目录里的物**。这里是 CMake + Ninja + GCC 的驱动与 glue，
以及被 CMake 调用的两类脚本。`release_build.py` 是面向发布的**编排入口**（不参与
日常构建）：依次调用 `build.py`、复用 `checks/` 的 payload 哈希，不复制构建逻辑。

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
- 构建期做校验、验收、烧录（校验在 `checks/`，烧录在 `flash/`；发布验收的
  编排入口 `release_build.py` 见下文）。

## 入口命令

```powershell
python tools/build/build.py --app=App          # 或根目录 .\build.bat --app=App
python tools/build/build.py --app=AppB
python tools/build/build.py --app=Boot
python tools/build/build.py --app=App --profile=no-shell
python tools/build/build.py --app=App --flash  # 构建成功后用 J-Link 烧写并运行
python tools/build/build.py --app=App --flash-boot  # 首次部署：先烧 Boot 再烧 App
python tools/build/build.py --app=App --reproducible  # 固定 __DATE__/__TIME__，用于 payload 复现
python tools/build/release_build.py --twice   # 四镜像可复现验收：两轮构建 + 逐镜像比较
python tools/build/release_build.py --skip-build  # 不构建，只对现有 S19 出报告
python tools/build/release_build.py --baseline doc/发布/四镜像payload基线.json  # 与归档基线比较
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

构建模式与 epoch 也是**编译指纹**：`build.py` 每次 configure 都传
`-DLIKEAS_REPRODUCIBLE=ON|OFF` 与 `-DLIKEAS_SOURCE_DATE_EPOCH=<秒>`，
`cmake/likeas_image.cmake` 把它们落成 `LIKEAS_REPRODUCIBLE` /
`LIKEAS_SOURCE_DATE_EPOCH` 编译宏。于是普通构建切到 `--reproducible`、切回普通
构建、或改 `--source-date-epoch`，Ninja 都会因命令行变化重编受影响的 TU，
**不需要手工 `--clean`**。这两个宏不被任何源码引用，只作命令行指纹，不改变
payload。绕过 `build.py` 直接 `cmake --preset` 时，要自己传这两个 cache 变量并
设置 `SOURCE_DATE_EPOCH` 环境变量，否则指纹与实际时间戳会对不上。

`release_build.py` 是发布验收的**编排入口**：依次调 `build.py` 构建 App / AppB /
App-no-shell / Boot，复用 `checks/s19_payload_hash.py` 的 payload 口径算哈希，
输出报告并打印表格；它不含构建逻辑，也不改入库文件。

```powershell
python tools/build/release_build.py                    # 构建四镜像，出 build/release_report.json
python tools/build/release_build.py --twice --clean    # 两轮"清理+重建"，任一 DIFF 返回非 0
python tools/build/release_build.py --baseline <json>  # 与归档报告比较（发布复验）
python tools/build/release_build.py --skip-build       # 只用现有 S19 生成报告
```

- 报告含 git HEAD、SOURCE_DATE_EPOCH、工具版本、每镜像 sha256 / payload 字节数 /
  记录数、生成时间；`--out` 改路径（默认 `build/release_report.json`），`--jobs`
  透传给 `build.py`；
- 退出码：`0` 一致、`1` 存在 DIFF、`2` 参数/IO/构建失败；
- 基线归档与发布步骤见 [四镜像payload基线](../../doc/发布/四镜像payload基线.md)
  与 [发布流程](../../doc/发布/发布流程.md)；
- `--skip-build` 读的是当前构建目录的现成 S19：若目录被默认构建（真实时间戳）
  或台架占用，结果不代表发布件；发布复验应在构建目录空闲时跑 `--twice`。
- `--twice` 不带 `--clean` 时，第一轮在现有（可能是开发模式）对象上增量构建，
  第二轮清理重建；两轮 SAME 就同时验证了"开发切发布自动重编"与可复现。

