# 四镜像 payload 基线（P6b-1 后，2026-12-10）

> 用途：发布前对照、发布复验的 payload 基准。机器可读副本
> [四镜像payload基线.json](四镜像payload基线.json)，可直接交给
> `python tools/build/release_build.py --baseline <json>` 使用。
> 判定口径：四个镜像 `.s19` 剔除 S0（文件头）后逐行 sha256，见
> [构建框架设计方案](../架构设计/构建框架设计方案.md) G1。

## 1. 判定口径

- 镜像：**App / AppB / App-no-shell / Boot**；
- 工具：`tools/checks/s19_payload_hash.py`，输出 sha256、payload 字节数、记录数；
- 一致：sha256、payload 字节数、记录数**三项都相同**才算 SAME。

## 2. 归档基线（P6b-1 后，release_build.py --twice 两轮清理重建一致）

| 镜像 | build.py 参数 | payload 字节 | 记录数 | payload sha256（剔除 S0） |
|---|---|---|---|---|
| App | `--app=App` | 251112 | 7850 | `29f14c0f4af9beacf425e2fc9b9a6e6e857e6749133e52588ef27ccf2e0c8226` |
| AppB | `--app=AppB` | 251112 | 7850 | `c2842bdf225da88843b69b7c5774c54ecf946bf9ad816b4a91f2a95b6e729032` |
| App-no-shell | `--app=App --profile=no-shell` | 204824 | 6402 | `16d51be614819455c5ad17a14d0ff3bf85c9c84ef7aa038c91510634f0aa39d2` |
| Boot | `--app=Boot` | 51852 | 1623 | `a87c96bfa2c0b79b4772826e6a9fc6c5d2b91273ca9f934d13ace517399f7b92` |

构建条件：

- `HEAD = d1506fd`（P6b-1 CanSM 修复提交；四镜像可复现验证与本文同批）；
- `SOURCE_DATE_EPOCH = 0`（`build.py --reproducible`，GCC 据此固定 `__DATE__/__TIME__`）；
- 两轮均为"清理后重建"，两轮 payload 哈希相同。

> 与 P5 基线（App 250872 / App-no-shell 204536 / Boot 51852）相比：
> App/AppB +240 B、App-no-shell +288 B，来自 P6b-1 CanSM 修复代码；
> Boot 未变（不含 CanSM）。

## 3. 一键验收（P6a-3）

```powershell
# 两轮构建 + 逐镜像比较：四镜像全 SAME 才退出 0，任一 DIFF 退出 1
python tools/build/release_build.py --twice --clean

# 与本文基线比较（发布复验）；也可加 --twice
python tools/build/release_build.py --twice --baseline doc/发布/四镜像payload基线.json

# 只对现有 S19 出报告，不触发构建
python tools/build/release_build.py --skip-build --out build/release_report.json
```

发布复验基线时若因 P6b 之后的合法代码改动导致 DIFF，应：确认改动已验收 →
重新跑 `--twice` → 更新本文与 JSON 基线，并在提交说明中记录差异原因。
