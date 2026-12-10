# 第三方与历史代码声明（THIRD PARTY NOTICES）

本项目**自有代码**采用 **MIT** 许可，条款见 [LICENSE](LICENSE)。

以下内容**不属于** MIT 覆盖范围，随源码分发时请保留各自的版权与许可声明。
仓库当前处于"许可自主化"过渡期，目标是逐步把 AS 派生的基础软件替换为自有实现；
替换顺序与规则见 [通信栈重构方案](doc/设计评审/CAN协议栈规范符合性与重写方案.md)。

## 1. 过渡期：上游 AS 派生代码（GPLv3 + 商业双许可）

| 位置 | 内容 | 当前许可 |
|---|---|---|
| `src/` 下部分文件（以 `tools/checks/as_legacy_allowlist.txt` 为准） | 从 [autoas/as](https://github.com/autoas/as) 派生/整理的基础软件 | GPLv3 与商业双许可 |

- 这些文件的文件头仍保留 `SSAS - Simple Smart Automotive Software` / 上游作者版权，
  版权与许可归上游，**不能用 MIT 重新许可**；
- 本项目正在按模块替换它们（见方案 §6 阶段 P0–P5），替换完成后立即删除旧文件；
- 在移除完成前，对外分发包含这些文件的版本时，需同时遵守 GPLv3 的义务；
- 判断某个文件是否受影响：看文件头版权行，或运行
  `python tools/checks/license_check.py`。

> P4-3 起，旧生成器目录（上游 AS 配置/代码生成器，73 个文件）已整体删除。
> 配置生成改由自研 `tools/new_config_tool/`（含 `boardgen/`）完成，
> 许可清单中不再有该类文件；`as_legacy_allowlist.txt` 现为空。

## 2. CVA 芯片 SDK（专有）

位置：`src/platform/cvm0146/sdk/`

> Copyright (c) 2022, Shenzhen CVA Innovation CO.,LTD. All rights reserved.
> This file can be freely distributed within development tools that are
> supporting CVA's microcontroller products. Provided "AS IS", without warranty.

仅用于 CVA 微控制器产品；不适用 MIT 条款。

## 3. LwRB 环形缓冲（MIT）

位置：`src/infras/libraries/lwrb/`

> Copyright (c) 2024 Tilen MAJERLE — MIT License.

## 4. 仅作参照、未包含在本仓库代码中的资料

- 开源小满 XMen（LGPL-2.1）：只做行为对照，**未复制其代码**；
- AUTOSAR CP 规范/学习文档：位于 `doc/`，其版权归各自发布方，代码实现按规范独立编写。

## 维护方式

- 新增第三方代码必须在此登记，并说明许可与来源；
- AS 派生文件清单更新：`python tools/checks/license_check.py --update`；
- 每次替换掉一个 AS 模块，应在同一提交里更新清单与本文档。
