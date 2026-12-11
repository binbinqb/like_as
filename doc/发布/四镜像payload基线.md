# 四镜像 payload 基线（P6 最终，2026-12-10）

> 用途：发布前对照、发布复验的 payload 基准。机器可读副本
> [四镜像payload基线.json](四镜像payload基线.json)，可直接交给
> `python tools/build/release_build.py --baseline <json>` 使用。
> 判定口径：四个镜像 `.s19` 剔除 S0（文件头）后逐行 sha256，见
> [like_as 架构设计](../架构设计/like_as%20架构设计.md) §4.5。

## 1. 判定口径

- 镜像：**App / AppB / App-no-shell / Boot**；
- 工具：`tools/checks/s19_payload_hash.py`，输出 sha256、payload 字节数、记录数；
- 一致：sha256、payload 字节数、记录数**三项都相同**才算 SAME。

## 2. 归档基线（P6 最终，release_build.py --twice 两轮清理重建一致）

| 镜像 | build.py 参数 | payload 字节 | 记录数 | payload sha256（剔除 S0） |
|---|---|---|---|---|
| App | --app=App | 251248 | 7854 | `b67d35392e9369c90a425c5b2fd5c24bbc05cffbc0f6e69fc191408f3f533a84` |
| AppB | --app=AppB | 251248 | 7854 | `c0f5d00e17656cd4b31ec331482f083d392afe98cb48deb7b08081c350114ee2` |
| App-no-shell | --app=App --profile=no-shell | 204912 | 6405 | `4d4e30bb1d6d0eb6e21027c8bda4374dd4bf90d814cf9977a872cd61f909a557` |
| Boot | --app=Boot | 51916 | 1625 | `b3f7adf2ebfe8e51d35a20eab5d387362e4d07eb8890f617759ec9ae4db42007` |

构建条件：

- `HEAD = fe7c60c`（P6 最终：CanSM 修复窗口收敛，m2 手动 pdu offline 不再被覆盖）；
- `SOURCE_DATE_EPOCH = 0`（`build.py --reproducible`，GCC 据此固定 `__DATE__/__TIME__`）；
- 两轮均为"清理后重建"，两轮 payload 哈希相同；
- 同批验证：`full_suite --twice` 两遍 20/20 一致（总 1402.6 s）。
- F-05 起构建模式/epoch 还以 `LIKEAS_REPRODUCIBLE` / `LIKEAS_SOURCE_DATE_EPOCH`
  编译宏参与命令行（用于触发增量重编）；宏不被源码引用，不进入 payload，
  源码不变时本基线仍可直接对照。

## 3. 一键验收

```powershell
python tools/build/release_build.py --twice --clean
python tools/build/release_build.py --twice --baseline doc/发布/四镜像payload基线.json
python tools/build/release_build.py --skip-build --out build/release_report.json
```

发布复验基线时若因合法代码改动导致 DIFF，应：确认改动已验收 →
重新跑 `--twice` → 更新本文与 JSON 基线，并在提交说明中记录差异原因。
