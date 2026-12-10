# 新配置工具（从零重写）

## 为什么另起一套

旧链路是"JSON 真源 + 注入式生成 + 多脚本拼接"，能跑，但读起来要先弄清
各层脚本、旧生成器目录与 `tools/config` 的分工。这套工具换一个前提：

> **一层配置 = 一份 YAML 真源 = 一个渲染器 = 一份 C 文件。**

数据与约束在 `model*.py`，代码形态在 `render_*.py`，入口只有 `tool.py`。
不引用旧工具的任何代码，迁移靠"逐字段比对 + 台架复验"而不是靠兼容层。

## 第一纵切：CAN 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/can.yaml` |
| 生成物 | `project/cvm0146_evb/config/Can_Cfg.c` |
| 数据 | 通道（索引）、邮箱（mb/name/id/ext/dir/mask/hth/len/dlc/int/pf/note） |
| 派生 | HTH 表由 TX 邮箱的 `hth` 展开；标准帧掩码按 `(mask & 0x7FF) << 18` 转硬件布局 |

波特率**不在**这份 YAML 里：唯一来源是 `board.yaml`，生成时引用
`BOARD_CANx_BITRATE`，避免第二真源。

## 用法

```powershell
# 校验 YAML（字段范围、mb 唯一、TX/RX 规则、HTH 连续且数量匹配 CAN_HW_HOH_NUM）
python tools/new_config_tool/tool.py check

# 迁移期：从旧 Can.json 生成 can.yaml
python tools/new_config_tool/tool.py migrate

# 迁移期：逐字段确认 yaml 与旧 JSON 一致
python tools/new_config_tool/tool.py compare

# 渲染（打印到 stdout）
python tools/new_config_tool/tool.py generate

# 写回入库生成物
python tools/new_config_tool/tool.py generate --out project/cvm0146_evb/config/Can_Cfg.c

# 漂移断言：生成物必须等于"从真源重渲染"的结果（回归用例已接）
python tools/new_config_tool/tool.py drift
```

七层生成链由 `tools/config/config.py generate` 按依赖顺序统一编排：
Can → CanTrcv → CanIf → PduR → CanTp → CanSM → Com（各层调用本工具的
`generate --out` / `*-generate --write`）。单独生成某一层也可以直接调上面的命令。

## 第二纵切：CanIf 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/canif.yaml` |
| 生成物 | `CanIf_Cfg.h` 整文件生成；`CanIf_Cfg.c` 三个注入块（CAN0 RX 21+6 shim、CAN1 RX 34、TX 13） |
| 特殊点 | CAN1 的 RX 原本由 `can1.dbc` 生成，DBC 不在库；`canif-migrate` 从**入库配置反向提取**成 yaml |
| 手写壳 | `CanIf_Cfg.c` 只保留 extern 声明、控制器配置结构、`CanIfCfg_CheckRxOrder()`；头文件已无手写部分 |
| 跨层断言 | `canif-check` 校验 TX 的 `hoh/canid/controller` 必须与 `can.yaml` 的 HTH 表一致 |
| 切换 | 由 `config.py generate` 直接按序调用 `canif-generate --write`；`sync_canif.py` 只保留单独调用入口 |

```powershell
python tools/new_config_tool/tool.py canif-migrate   # 入库配置 -> canif.yaml
python tools/new_config_tool/tool.py canif-check     # 含跨层 HTH 断言
python tools/new_config_tool/tool.py canif-compare   # 渲染回读与模型比对
python tools/new_config_tool/tool.py canif-generate --write
```

## 第五纵切：CanSM 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/cansm.yaml` |
| 生成物 | `app/config/CanSM_Cfg.c/h` 整文件生成 |
| 特殊点 | 两级 bus-off 恢复时间写毫秒、渲染换主函数拍数 |
| 跨层断言 | ControllerId/TransceiverId 必须在 Can/CanTrcv 通道范围内 |

## 第四纵切：CanTp 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/cantp.yaml`（通道/ISO 15765-2 时序/行为开关） |
| 生成物 | 共享 `config/CanTp_Cfg.h` + `config/CanTp_Cfg.c`（app）+ `boot/config/CanTp_Cfg.c` |
| 特殊点 | App/Boot 各一份 C（PDU 编号属于各自镜像），时序头文件共享；时间字段写毫秒，渲染换周期数 |
| 跨层断言 | `canIfTxPdu` 必须在 `canif.yaml` 的 TX 表；PduR 路径宏必须在 `PduR_Cfg.h` |

```powershell
python tools/new_config_tool/tool.py cantp-migrate   # 入库配置 -> cantp.yaml
python tools/new_config_tool/tool.py cantp-check
python tools/new_config_tool/tool.py cantp-compare
python tools/new_config_tool/tool.py cantp-generate --write
```

## 第三纵切：CanTrcv 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/cantrcv.yaml` |
| 生成物 | `CanTrcv_Cfg.c` / `CanTrcv_Cfg.h` 整文件生成 |
| 数据 | 每通道 `controller` / `stbPin`（Dio 宏）/ `normalLevel` |
| 跨层断言 | 通道数必须等于 Can 通道数；`stbPin` 必须在 `Dio_Cfg.h` 有定义 |

```powershell
python tools/new_config_tool/tool.py cantrcv-migrate   # 入库配置 -> cantrcv.yaml
python tools/new_config_tool/tool.py cantrcv-check
python tools/new_config_tool/tool.py cantrcv-compare
python tools/new_config_tool/tool.py cantrcv-generate --write
```

## Com 层

| 项 | 内容 |
|---|---|
| 真源 | `project/cvm0146_evb/config/com.yaml` |
| 生成物 | `project/cvm0146_evb/config/Com_Cfg.c/h` 整文件生成 |
| 特殊点 | 客户 DBC 不在库，CAN1 的 40 条报文只能从入库 `Com_Cfg.c/h` 反向提取；CANTEST 内联 `Com.json` 只做交叉核对 |
| 跨层断言 | TX 的 `PDUR_*` 必须在 `PduR_Cfg.h`；每条 `COM_*` 必须在 `PduR_Cfg.c` 有路由；组号必须在 `ComM_Cfg.c` 被引用 |
| 对拍 | 除 8 行文件头外，新渲染与旧产物逐字节一致；CANTEST 内联 JSON 与 C 提取逐字段一致 |

```powershell
python tools/new_config_tool/tool.py com-migrate   # 入库 Com_Cfg.c/h -> com.yaml
python tools/new_config_tool/tool.py com-check     # 编号/位布局/类型 + PduR/ComM 跨层断言
python tools/new_config_tool/tool.py com-compare   # 渲染回读与 com.yaml 逐字段比对
python tools/new_config_tool/tool.py com-generate --out build/tmp_com_gen   # 临时目录对拍
python tools/new_config_tool/tool.py com-generate --write                   # 写回 config/
```

## 迁移状态（2026-12-10）

- [x] 工具骨架、数据模型、校验、渲染器
- [x] `can.yaml` 生成，与旧 `Can.json` 逐字段一致
- [x] `Can_Cfg.c` 改由本工具渲染，构建 + 台架通过
- [x] 旧 `tools/config/sync_can.py` 改为薄桥（校验 + 转调本工具），`config.py sync` 不再走旧注入路径
- [x] `canif` 层（第二纵切）：canif.yaml + 渲染/注入 + 薄桥；生成幂等
- [x] `cantrcv` 层（第三纵切）：cantrcv.yaml + 整文件生成，已进 drift 断言
- [x] CAN0 的 RX 表与 6 个 PduR shim 收进 canif.yaml（生成块接管，手写壳只剩配置结构）
- [x] 生成物漂移断言（`tool.py drift`）接进回归：手改生成物会立刻红
- [x] `com` 层：com.yaml + 反向提取 + 渲染/回读 + drift；新产物与旧产物除文件头外逐字节一致，m10/m23/com_retry 台架通过
- [x] **P4-3（2026-12-10）**：七层生成链统一由 `config.py generate` 调本工具；
      删除 `GEN/` 中间目录与"拷入 config/"步骤；`a4_gen_check` / `gen_gate` /
      `can_table_check` 全部切到本工具 API；旧生成器目录（73 文件）删除，
      许可账本归零；Board/Shell 构建期生成迁入 `boardgen/`
- [x] 生成物头部统一带 `@generated`，`a4_gen_check --static` 不再依赖任何 `GEN/` 残留

## 约束

- 生成物头部写明"不要手改"；CI 会在后续步骤加"生成物与真源一致"的断言。
- 新增字段先在 `model.py` 定义并校验，再改 `render_can.py`；不允许渲染器兜底猜测。
