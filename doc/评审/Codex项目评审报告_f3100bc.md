# CVM0146 BCM 项目独立评审报告

**Verdict: REQUEST_CHANGES**  
评审快照为 `main @ f3100bc`，代码与任务书指定的 `1f0fa83` 一致。复核于 2026-12-10，报告整理于 2026-12-11。整理时仓库已到 `83afe2e`，后续提交的整改状态需另行复核。[评审任务书](Codex项目评审任务书.md)

## 一、交付判断

工程可作为 CVM0146 原型和二次开发基线。四个固件在独立副本清理重建两轮，轮间与归档比较均为 4/4 SAME。建议暂缓签收当前快照的通信恢复、异常帧处理和诊断数据持久化能力。

主要矛盾在于测试通过的条件与现场故障条件存在差异。CanSM 台架用例观察到总线恢复，但普通状态转换也能造成这个结果（F-01）。Com 主机用例开启了默认 App 关闭的保护，串行测试也未覆盖接收中断打断解包（F-02、F-03）。NvM 假后端在受理时就完成模拟写入，掩盖了受理后失败的窗口（F-04）。

## 二、发现与验收条件

位置均相对于仓库根，行号对应评审快照。P1 表示特定条件下可导致功能故障，P2 表示边界、交付或维护风险。

| ID | 级别／领域 | 位置与证据 | 影响 | 最小修复与验收 | 置信度 |
|---|---|---|---|---|---|
| F-01 | P1 · CanSM 实现与判据 | `src/infras/communication/CanSM/CanSM.c:108–119` 窗口函数减计数后调用自身，真正的纠正函数无人调用。干净构建给出 unused-function 警告。 | 一次调用耗尽窗口，正常恢复动作后残留的 TX_OFFLINE 可能持续阻止发送。 | 每拍检查实际 PDU 模式一次。在普通恢复转换完成后单独制造模式偏离，验证窗口内纠正、窗口外手动离线保持。无需改变配置 ABI。 | 高 |
| F-02 | P1 · Com 短帧处理 | `src/infras/communication/Com/Com.c:726–751` 长度检查完全依赖 DET；`tools/host/host_build.py:107–115` 为 com_pack 开启 DET，默认 App 关闭。 | 组启用时，定长短帧可能将有效载荷以外的字节带入信号缓冲，并刷新接收超时。 | 无条件检查最低长度，错误上报仍由 DET 控制。在 DET 开关两种配置下检查缓冲与超时均保持原状，保留动态 PDU 的长度规则。 | 高 |
| F-03 | P1 · Com 中断并发 | `src/platform/cvm0146/src/CanAc.c:630` 在中断内向上分发，`CanIf.c:515` 默认同步处理；`Com.c:55` 从共享缓冲分字节解包。 | 主循环读取跨字节信号时遇到中断覆盖，结果可能来自两帧。调用链已核实，现场发生率未测。 | 在短临界区取得一致快照并保护更新位，再在区外解包。用两组帧值做受控交错，验证无混合值并测量关中断时间。可保留信号 API。 | 中高 |
| F-04 | P1 · NvM／Dem 异步持久化 | `src/infras/memory/NvM/NvM.c:209、288` 在受理后清脏；`src/infras/diagnostic/Dem/Dem.c:574` 同样在受理后清脏。 | 后端随后写失败时，下一次 WriteAll 可能跳过该块，RAM 中可见的 DTC 更新可能无法跨重启保留。 | 跟踪在途块及修改代次，最终成功才清对应代次。补测受理后失败、再次 WriteAll，以及等待期间同块再次修改。保留异步受理 API。 | 高 |
| F-05 | P2 · 增量发布 | `tools/build/build.py:72` 只设置 epoch 环境变量。普通构建切换固定 epoch 后四次 Ninja 均无工作，哈希仍为 DIFF；清理后均为 SAME。 | 已有开发构建树可能让发布命令沿用带真实时间戳的旧对象。 | 将模式及 epoch 纳入编译依赖或构建目录。以普通构建切换固定 epoch 后四镜像匹配现有归档为验收条件。无需更新基线。 | 高 |
| F-06 | P2 · CanTp 互操作 | `src/infras/communication/CanTp/CanTp.c:147、501` 将 0xF1 至 0xF9 的 STmin 解为零；Host 间隔用例使用 5 ms。 | 软件无法保证对端要求的非零亚毫秒最小间隔；总线实际时序未测。 | 使用能保证下限的等待时间，验证零及两个端点。低分辨率时基向上取整时需复核吞吐与超时余量。 | 高 |
| F-07 | P2 · 第三方清单 | `project/cvm0146_evb/{app,boot}/linker/` 中三份 .ld 带 CVA 版权，`THIRD_PARTY_NOTICES.md:23` 的 CVA 路径未列它们；`tools/checks/license_check.py:62` 限定扫描目录及后缀。 | 单独复用工程目录时可能漏带文件来源说明。AS 标记扫描通过不能覆盖这一遗漏。 | 将三份脚本列入 CVA 清单，按实际分发路径核对来源与声明。无固件 ABI 影响。 | 高 |
| F-08 | P2 · 检查工具副作用 | `tools/checks/a4_gen_check.py:69、251` 在当前工程运行两遍生成，多个子命令带 --write。 | 遇到已有漂移时，报告失败的同时可能改写待审现场。本次运行结束后无跟踪文件差异。 | 在临时副本生成，与原树只读比较。预置漂移，验证返回非零且原文件哈希不变。保留现有退出码契约。 | 高 |

**三条可独立复核的证据。** B3 同时置 bus-off 与 TX_OFFLINE，而普通 BOR 转换本身会设置目标模式，足以解释 F-01 与历史 12/12 并存。Com 已有“短帧被拒后缓冲不变”断言，可直接扩至默认配置。NvM 假后端在写受理函数中直接复制到模拟非易失区，测试时须将受理结果与最终写结果分开控制。见 `tools/bench/busoff_recover_check.py:319`、`src/platform/host/test/test_com_pack.c:1149`、`src/platform/host/test/test_nvm.c:217`。

## 三、覆盖范围及结论边界

- Board/Shell 生成规则显式依赖输入和生成器。通信配置 drift、跨层 PDU 检查和干净构建通过。Com 的位置化配置初始化仍依赖私有结构布局，com_pack 使用合成配置。未穷举全部条件编译组合。台架观测代码 `project/cvm0146_evb/app/src/com_app.c:188` 直接读取私有发送计时器，提取业务层时要处理这个依赖。
- CanTp 忙重试缓存当前帧，成功提交后再推进偏移。全套台架的两遍比较按用例核对 PASS/FAIL/SKIP 状态，不能单靠状态相同推断某一分支已经执行。P6 归档记载两遍各 20/20、bus-off 用例 12/12，本环境未复核硬件。
- Boot 源码包含槽内入口、镜像长度和 CRC 检查；Boot Map 未检出 Com_Init、Dem_Init、EcuM_Init。App Map 给出 4 KiB 栈预留。Boot 掉电回滚、跳转时外设状态、栈高水位、最坏中断延迟、Dcm 全部会话组合及 OEM 依赖项未实测。

## 四、复现记录

Windows 10 10.0.19045，Python 3.12.10，Arm GNU GCC 10.3.1，CMake 4.2.3，Ninja 1.11.1，ARMGCC=C:/app/GCC/10.3.1。表中命令均以 `python -X utf8` 为前缀。未操作 J-Link、Kvaser 或 COM4。

| 命令 | 退出码 | 关键输出 |
|---|---:|---|
| `tools/checks/regress_comm.py --static-only` | 0 | 15/15 |
| `tools/host/host_build.py` | 0 | 14/14 suites passed |
| `tools/checks/license_check.py --self-test` | 0 | 6 项断言通过，清单命中 0 |
| `tools/new_config_tool/tool.py drift` | 0 | 16 项生成物一致 |
| `tools/checks/a4_gen_check.py` | 0 | 6 项断言通过，副作用见 F-08 |
| `tools/checks/gen_gate_check.py` | 0 | 15 个场景通过 |
| `tools/checks/tool_boundary_check.py` | 0 | 6 项通过，0 告警 |
| `tools/config/config.py check-pdu` | 0 | 无重复、悬空引用、ID 冲突，路由索引一致 |
| `tools/checks/example_config_check.py` | 0 | 10 项断言通过 |
| `tools/build/build.py --app=App` | 0 | 生成 S19 |
| `tools/build/build.py --app=AppB` | 0 | 生成 S19 |
| `tools/build/build.py --app=Boot` | 0 | 生成 S19 |
| `tools/build/build.py --app=App --profile=no-shell` | 0 | 生成 S19 |
| `tools/build/release_build.py --skip-build --baseline doc/发布/四镜像payload基线.json` | 1 | 读取普通构建产物，4/4 DIFF |
| `tools/build/release_build.py --baseline doc/发布/四镜像payload基线.json` | 1 | 固定 epoch 增量未重编，4/4 DIFF |
| `tools/build/release_build.py --twice --clean --baseline doc/发布/四镜像payload基线.json` | 0 | 独立副本两轮 4/4 SAME，与归档 4/4 SAME |

本机忽略目录保留了[Host 输出](../../build/review_current_1.log)、[增量发布输出](../../build/review_current_release.log)和[双轮重建日志](../../build/review_current_clean.log)。新克隆可用上表命令复核，归档参照见[四镜像基线](../发布/四镜像payload基线.json)。

## 五、给维护者的 Top 5

1. **先验证 CanSM 窗口。** 在正常恢复转换后观察每拍实际模式与剩余计数。同时确认窗口外手动离线保持。
2. **让默认固件通过短帧拒收用例。** 同一帧输入分别运行 DET 开关两种配置，核对数据和接收超时。
3. **明确谁负责受理后的落盘失败。** 让模拟后端能延迟报告失败，验证 NvM 和 Dem 能保留最新修改并重试。
4. **验证跨字节信号来自同一帧。** 用确定的中断交错检查数据一致性，并为修复记录最长关中断时间。
5. **验证从开发目录切换发布模式。** 直接对照现有四个归档哈希，将这条转换路径加入构建回归。
