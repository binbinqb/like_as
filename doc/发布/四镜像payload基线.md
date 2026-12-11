# 四镜像 payload 基线（P7 收口，2026-12-11）

> 用途：发布前对照、发布复验的 payload 基准。机器可读副本
> [四镜像payload基线.json](四镜像payload基线.json)，可直接交给
> `python tools/build/release_build.py --baseline <json>` 使用。
> 判定口径：四个镜像 `.s19` 剔除 S0（文件头）后逐行 sha256，见
> [like_as 架构设计](../架构设计/like_as%20架构设计.md) §4.5。

## 1. 判定口径

- 镜像：**App / AppB / App-no-shell / Boot**；
- 工具：`tools/checks/s19_payload_hash.py`，输出 sha256、payload 字节数、记录数；
- 一致：sha256、payload 字节数、记录数**三项都相同**才算 SAME。

## 2. 归档基线（P7 收口，release_build.py --clean 单轮；此前 --twice 两轮同值）

| 镜像 | build.py 参数 | payload 字节 | 记录数 | payload sha256（剔除 S0） |
|---|---|---|---|---|
| App | --app=App | 255376 | 7983 | `eae0ed2759f1ea592c9afc5c1a7ffc8cba1e295dfa03cf8c5ea1f0f30d84e700` |
| AppB | --app=AppB | 255376 | 7983 | `3b26ee7177b15a3826fd7b9e5586e28681bff696f69a904cddd6204c33fefa78` |
| App-no-shell | --app=App --profile=no-shell | 209464 | 6547 | `450290430dcfebff3ee157f80320a2d4c773649c3e90f6965117dcc7c4af41cc` |
| Boot | --app=Boot | 54148 | 1694 | `6f9b622408cb9806607d4beaf4eaf7b5a470df78b546a05f06a8ed0fd4c4cca4` |

构建条件：

- `HEAD = a9bd725`（P7 收口：Com 快照/发送重试修复、H4/H8、CanAc 注释）；
- 基线报告在 **干净 worktree** 中生成（`dirty=false`），避免工作树里 CanAc 平台重构的
  未提交改动混入；该重构落地后需要重跑并更新本基线；
- `SOURCE_DATE_EPOCH = 0`（`build.py --reproducible`，GCC 据此固定 `__DATE__/__TIME__`）；
- 归档报告：[release_report_2026-12-11.json](release_report_2026-12-11.json)；
- 同批验证：四镜像 `--twice --clean` 两轮 SAME（修复前 payload 255,352 / 255,352 /
  209,440 / 54,148）；Com TX 重试修复后 `com_retry` 10/10、`m10` 22/22、
  `full_suite` 第 1 遍 20/20；
- F-05 起构建模式/epoch 还以 `LIKEAS_REPRODUCIBLE` / `LIKEAS_SOURCE_DATE_EPOCH`
  编译宏参与命令行（用于触发增量重编）；宏不被源码引用，不进入 payload。

## 3. 一键验收

```powershell
python tools/build/release_build.py --twice --clean
python tools/build/release_build.py --twice --baseline doc/发布/四镜像payload基线.json
python tools/build/release_build.py --skip-build --out build/release_report.json
```

发布复验基线时若因合法代码改动导致 DIFF，应：确认改动已验收 →
重新跑 `--twice` → 更新本文与 JSON 基线，并在提交说明中记录差异原因。
