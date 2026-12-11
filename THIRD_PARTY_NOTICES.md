# 第三方与历史代码声明（THIRD PARTY NOTICES）

本项目**自有代码**采用 **MIT** 许可，条款见 [LICENSE](LICENSE)。

以下内容**不属于** MIT 覆盖范围，随源码分发时请保留各自的版权与许可声明。
许可自主化（P0–P5）已完成：上游 AS（SSAS）派生代码已全部替换为自有实现，
当前 `tools/checks/as_legacy_allowlist.txt` 为空；审计由 `license_check.py`
纳入通信栈静态回归（`tools/checks/regress_comm.py` 的 `license` 用例）。

## 1. 历史：上游 AS 派生代码（GPLv3 + 商业双许可）

| 位置 | 内容 | 当前许可 |
|---|---|---|
| `src/`（2026-12-10 之前） | 从 [autoas/as](https://github.com/autoas/as) 派生/整理的基础软件 | 已全部删除/重写，**当前仓库不含此类文件** |

- 历史文件曾保留 `SSAS - Simple Smart Automotive Software` / 上游作者版权；
  这些文件在 P0–P5 中按模块替换，替换完成的同一提交删除旧文件；
- 旧生成器目录（`tools/generator/`，73 个文件）已在 P4 整体删除，配置生成改由
  自研 `tools/new_config_tool/`（含 `boardgen/`）完成；
- 判断某个文件是否受影响：看文件头版权行，或运行
  `python tools/checks/license_check.py`。

## 2. CVA 芯片 SDK 与厂商存储引擎（专有）

位置：
- `src/platform/cvm0146/sdk/`（CVA 芯片 SDK）
- `src/infras/memory/vendor/nvm/`、`src/infras/memory/vendor/fee/`
  （MCU 厂家提供的 NvM/FEE 存储引擎，经 `NvM_Port.h` 隔离后由项目包装使用）
- `project/cvm0146_evb/app/linker/*.ld`、`project/cvm0146_evb/boot/linker/*.ld`
  （CVA 示例工程链接脚本，含 CVA 版权头；随工程分发时保留声明）

> Copyright (c) 2022, Shenzhen CVA Innovation CO.,LTD. All rights reserved.
> This file can be freely distributed within development tools that are
> supporting CVA's microcontroller products. Provided "AS IS", without warranty.

仅用于 CVA 微控制器产品；不适用 MIT 条款。

## 3. LwRB 环形缓冲（MIT）

位置：`src/infras/libraries/lwrb/`

> Copyright (c) 2024 Tilen MAJERLE — MIT License.

用于 Shell 收发与平台 UART 环形缓冲。

## 4. BSD 3-Clause 队列宏（FreeBSD/Regents）

位置：`src/infras/common/include/sys/queue.h`

> Copyright (c) 1991, 1993 The Regents of the University of California.
> All rights reserved.
> BSD 3-Clause（保留版权声明、二进制分发附带声明、不得用 University 名义背书）。

用于 `mempool` 的侵入式空闲链表（`SLIST/STAILQ`）。

## 5. pycrc 生成的 CRC 查表实现（工具 MIT，生成物随本项目）

位置：`src/infras/libraries/crc/src/crc{8,8h2f,16,32,32p4}/`

- 查表代码由 [pycrc](https://pycrc.org/)（MIT）按 `REGENERATE.md` 的参数生成；
- 生成结果已入库、构建不需要 pycrc；AUTOSAR 分段语义封装
  （`Crc_*.c`）为本项目自有实现；
- 重新生成命令与参数见 `src/infras/libraries/crc/REGENERATE.md`。

## 6. 仅作参照、未包含在本仓库代码中的资料

- 开源小满 XMen（LGPL-2.1）：只做行为对照，**未复制其代码**；
- AUTOSAR CP 规范/学习文档：位于 `doc/`，其版权归各自发布方，代码实现按规范独立编写。

## 维护方式

- 新增第三方代码必须在此登记，并说明许可与来源；
- AS 派生文件清单更新：`python tools/checks/license_check.py --update`；
- 每次替换掉一个 AS 模块，应在同一提交里更新清单与本文档；
- 可复现构建：`python tools/build/build.py --app=App --reproducible`（固定
  `SOURCE_DATE_EPOCH`，四镜像 `.s19` payload 可逐字节复现，见
  `tools/checks/s19_payload_hash.py`）。
