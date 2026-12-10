# 四镜像 payload 基线（P6 收尾，2026-12-10）

> 用途：发布前对照、发布复验的 payload 基准。机器可读副本
> [四镜像payload基线.json](四镜像payload基线.json)，可直接交给
> `python tools/build/release_build.py --baseline <json>` 使用。
> 判定口径：四个镜像 `.s19` 剔除 S0（文件头）后逐行 sha256，见
> [构建框架设计方案](../架构设计/构建框架设计方案.md) G1。

## 1. 判定口径

- 镜像：**App / AppB / App-no-shell / Boot**；
- 工具：`tools/checks/s19_payload_hash.py`，输出 sha256、payload 字节数、记录数；
- 一致：sha256、payload 字节数、记录数**三项都相同**才算 SAME。

## 2. 归档基线（P6 收尾，release_build.py --twice 两轮清理重建一致）

| 镜像 | build.py 参数 | payload 字节 | 记录数 | payload sha256（剔除 S0） |
|---|---|---|---|---|
| App | --app=App | 251224 | 7853 | `e6c82ca3591758be13c13da5720979681a5f3d1594370706c90dd4537e4525d2` |
| AppB | --app=AppB | 251224 | 7853 | `7e290009b9f583a0091610c5607ee8dda6d15388ab95164c9678dcb38c0e5788` |
| App-no-shell | --app=App --profile=no-shell | 204928 | 6405 | `8915775a6d1d7c22d20a238586e2409d815c3c1857f034a01334faa802f3a36e` |
| Boot | --app=Boot | 51916 | 1625 | `b3f7adf2ebfe8e51d35a20eab5d387362e4d07eb8890f617759ec9ae4db42007` |

构建条件：

- `HEAD = aaa05d4`（P6 收尾：CanSM + CanTp 修复；可复现验证与本文同批）；
- `SOURCE_DATE_EPOCH = 0`（`build.py --reproducible`，GCC 据此固定 `__DATE__/__TIME__`）；
- 两轮均为"清理后重建"，两轮 payload 哈希相同。

> 相对 P6b-1 基线（App 251112 / App-no-shell 204824 / Boot 51852）：
> 本次 CanTp 忙重试缓存修复使 App/AppB +112 B、App-no-shell +104 B、
> Boot +64 B；均为预期内的代码变化。

## 3. 一键验收（P6a-3）

```powershell
# 两轮构建 + 逐镜像比较：四镜像全 SAME 才退出 0，任一 DIFF 退出 1
python tools/build/release_build.py --twice --clean

# 与本文基线比较（发布复验）；也可加 --twice
python tools/build/release_build.py --twice --baseline doc/发布/四镜像payload基线.json

# 只对现有 S19 出报告，不触发构建
python tools/build/release_build.py --skip-build --out build/release_report.json
```

发布复验基线时若因合法代码改动导致 DIFF，应：确认改动已验收 →
重新跑 `--twice` → 更新本文与 JSON 基线，并在提交说明中记录差异原因。
