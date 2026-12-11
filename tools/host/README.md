# host/ —— 宿主侧构建

## 职责

把同一份业务源码在 PC 上编成可执行文件并跑用例。判据是
"**同一份业务代码能在 PC 上编过并跑出预期**"，不是"构建方式与固件统一"。

## 准入与禁止

**允许**：调用宿主编译器、组织用例源、运行用例。

**禁止**：

- 不产出固件镜像，不进 CMake 固件构建图；
- 不把固件专属依赖拖进**业务**用例（业务用例用 `src/platform/host/src/` 的替身）；
- 需要真编 BSW 模块时单独建 standalone 套件：被测模块照编，平台/上下层依赖在
  测试源里用强符号 stub 接住（如 `com_pack` 的 PduR/Det、`cantp` 的
  PduR/CanIf、`nvm` 的 `NvM_Port*` 假后端）。

## 入口命令

```powershell
python tools/host/host_build.py          # 需要可用的 Windows 宿主 C 编译器
```

## 模块职责

| 文件 | 职责 |
|---|---|
| `host_build.py` | 宿主构建驱动：编用例、跑用例 |
| `source_layout.py` | 解析 `src/infras` 各模块的公共头路径（被 `host_build` 与校验脚本复用） |

## 套件（15）

| 套件 | 被测代码 | 说明 |
|---|---|---|
| `bcm` / `rte` / `led_biz` | 业务源码 | BcmSig 四态、去抖、RTE 端口、LED 状态机 |
| `boot_meta` / `boot_dev` / `boot_prod` | BootMeta / boot_choice | 元数据校验、开发/量产选槽 |
| `iohwab` / `adc_sampler` / `mux` / `sched` | IoHwAb / 采样 / MUX / 调度表 | 内存后端 + 真实生成配置 |
| `com_pack` | 真 `Com.c` | 合成小配置钉位打包（小端/大端/符号扩展）、更新位一次性、首超时/超时动作、组门控、触发发送 |
| `det` | 真 `Det.c` | 计数/最后三元组/强符号 `Det_Log`；`DET_VALIDATE` 开/关两种编译状态 |
| `nvm` | 真 `NvM.c` | fake `NvM_Port*` 后端（4 块假 Flash）钉状态映射、脏块 WriteAll 游标/DET |
| `cantp` | 真 `CanTp.c` | PduR/CanIf stub 钉 SF/FF/CF、FC、SN 错误、N_As/N_Bs/N_Cr 超时、STmin/BS；R0 补长度/padding/功能寻址/FC 细节与已知偏差（`R1 待改：` 前缀断言） |
| `dcm` | 真 `Dcm.c`/`Dcm_Dsl.c`/`Dcm_Dsd.c`/`Dcm_Dsp.c` | 测试内最小 `Dcm_Config` + PduR/Det stub；钉 0x10/0x22/0x27/0x3E、会话切换、S3=500 拍超时、P2 到期 0x78、响应重试/状态释放；不编 app/boot 的 `Dcm_Cfg.c` |

`com_pack` / `det` / `cantp` / `dcm` 用 `-DUSE_DET` 编，DET 通过测试源里的
`Det_ReportError` stub 断言"报了什么"；`nvm` 的 `NvM.c` 无条件调用
`Det_ReportError`，同样由测试源 stub 接住，不把 `Det.c` 拖进无关套件。

`dcm` 的两个 Host 侧约定：

- 最小开关头在 `src/platform/host/test/Dcm_Cfg.h`（等价 app 的
  0x10/0x22/0x27/0x3E 裁剪），配置表在 `test_dcm.c` 内按 `Dcm_Priv.h`
  字段顺序定义；app 的 0x2E/0x14/0x19/0x31 依赖 NvM/Dem/FlashLoader，
  刻意不链接，因此不需要这些后端 stub。
- `Dcm.c` 的 `Dcm_MainFunction_Request/Response` 没有前向声明（GCC 14
  视为错误），Host 用 `-include src/platform/host/test/Dcm_HostCompat.h`
  只在测试套件内补齐声明，不改 `src/infras/`；R1 修运行时后应删除。

## 不要做什么

- 不要为了"统一"把宿主构建塞进 CMake 固件链——两者的产物与判据都不同；
- 每个用例是独立可执行文件（各自 main、各自全局状态），不要合并成一个进程跑多个 suite：
  BcmSig / RTE 都有静态影子，同进程会互相污染。
