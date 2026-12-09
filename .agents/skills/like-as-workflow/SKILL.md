---
name: like-as-workflow
description: >-
  在 like_as 仓库定位 CVM0146 BCM 改动、构建 App、Boot 或 AppB、运行主机和通信回归，或准备固件交付、台架验证时使用。
---

# like_as 开发与验证

1. 从仓库根目录读取 `AGENTS.md`，按任务确定 App、Boot、AppB、平台适配、公共 BSW 或配置生成入口。处理自有嵌入式 C 代码时加载 `like-as-c-style`。修改配置时先查 [配置层约定](../../../doc/配置层约定.md)，从维护中的输入或生成器着手。
2. 先看现有差异和目标调用链。App 业务从 RTE 端口追到服务或平台，通信信号按需追到项目配置和 BSW，启动与分区改动同时核对 Boot 与受影响的 App 槽位。

## 在仓库根目录验证

| 改动范围 | 入口与产物 |
| --- | --- |
| App / AppB | `./build.bat --app=App`（或 `--app=AppB`）。产物在 `project/cvm0146_evb/app/build/{app_a,app_b}/firmware/`，核对 `App.exe`（ELF）、`App.s19` 和 `App.map`。 |
| 裁剪变体 | `./build.bat --app=App --profile=no-shell`，产物在 `project/cvm0146_evb/app/build/app_a-no-shell/firmware/`。 |
| Boot | `./build.bat --app=Boot`。产物在 `project/cvm0146_evb/boot/build/firmware/Boot.exe`。 |
| 业务、RTE 或宿主可验证的逻辑 | `python -X utf8 tools/host/host_build.py`，需要 Windows 宿主 C 编译器。 |
| 通信配置一致性 | `python -X utf8 tools/config/config.py check-pdu`。 |
| 通信、配置生成或跨模块回归 | 先在同一 PowerShell 设置 `$env:PYTHONUTF8 = '1'`，再执行 `python -X utf8 tools/checks/regress_comm.py --static-only`，使子进程也使用 UTF-8。两项 RTE 变体检查需要 Host GCC，并且端口映射检查需要匹配的 `nm`。查看 `build/regress/run_*/` 中本次日志。 |

- 构建使用 [README](../../../README.md) 指定的 Arm GNU GCC 10.3.1。镜像布局变更要对照当前链接脚本和 Map 验证。现有 Boot、App、AppB 向量表分别位于 `0x00000000`、`0x00020000`、`0x00090000`。
- 按现有配置流程使用入库通信产物。缺少本地 OEM DBC 时，报告受影响的生成与核验步骤，保留已入库的通信表；不要将客户 DBC 或客户文档内容加入模型请求、日志摘要或提交。
- 仅在任务包含板上操作时，按 [工具索引](../../../tools/README.md) 和 [历史验收记录](../../../doc/历史验收记录.md) 核对固件、板卡、串口与 Kvaser，再运行对应台架步骤。
- 交付时列出实际运行的命令、结果、产物或日志位置。遇到基线失败，记录其具体原因及是否已在改动前复现。
- Harness 若报 grantWrite 或 SetNamedSecurityInfoW (Win32 5)，说明命令在 Windows 沙箱初始化阶段被拦截。报告该命令尚未运行，保留当前权限策略，并区分 Harness 执行结果与工作区外另行验证的结果。
