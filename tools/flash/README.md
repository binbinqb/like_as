# flash/ —— 烧录与上板

## 职责

把镜像写进 Flash，并在板子上验收行为。**依赖硬件与探针，天然不可复现**，
因此完全在构建链之外。

## 现状

本层当前是**归档状态**：脚本来自早期台架验收，尚未按现行分层重写。
使用前请先读脚本头部注释确认接线、探针与前置条件。

## 准入与禁止

**允许**：调用 J-Link / CSpyBat / Kvaser、写 Flash、读串口、跑上板断言。

**禁止**：

- 不参与构建（不要在 CMake 里调用本层）；
- 不产出仓库文件；
- 不把硬件相关常量写回 `src/` 或 `project/`（板级事实归 `project/<工程>/config/`）。

## 入口命令

```powershell
python tools/flash/jlink_flash.py --image App --run        # J-Link SWD 烧写（无需 IAR）
python tools/flash/jlink_flash.py --image App --boot --run # 首次部署：Boot + App
python tools/flash/jlink_flash.py --image App --dry-run    # 只打印命令脚本
python tools/flash/flash.py --elf <路径> --run     # CSpyBat 烧写 + 复位运行（需 IAR）
python tools/flash/flash.py --boot --run           # 首次部署：Boot + App 一起烧
python tools/flash/uds_flash.py --elf <路径> --verify   # UDS 刷写
python tools/flash/boot_accept.py                  # 上板验收（独占串口与 J-Link）
```

两条烧写路径的差别只在"谁驱动 Flash 算法"：`flash.py` 用 IAR 的器件描述，
`jlink_flash.py` 用 J-Link 自带的器件库（`-device CVM0146`，SWD 4 MHz）。
**镜像必须是 `.s19`**——J-Link Commander 认不出本工程的 `.exe`（实为 ELF），
会报 `File is of unknown / unsupported format`。

## 互斥提醒

调试会话、`boot_accept.py`、JLink.exe 不要同时开——都抢探针。

## 不要做什么

- 不要在 CI 里跑本层；
- 不要因为"能烧进去"就认为镜像正确——烧写成功只证明 Flash 写入成功。
