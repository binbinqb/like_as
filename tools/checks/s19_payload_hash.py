# -*- coding: utf-8 -*-
"""S19 镜像 payload 哈希：验证"配置/重构不改变产物"与"四镜像可复现"。

## 为什么要剔除 S0

S19 的 `S0` 记录是文件头（含 "S019..." 之类的工具标识），不属于烧录
payload；其余记录（S1/S2/S3 数据、S5/S6 计数、S7/S8/S9 入口）才是镜像内容。
本项目以"剔除 S0 后逐行哈希"作为 payload 等价判据（见
`doc/架构设计/like_as 架构设计.md` §4.5）。

## 用法

    python tools/checks/s19_payload_hash.py App.s19 AppB.s19 App-no-shell.s19 Boot.s19
    python tools/checks/s19_payload_hash.py --json a.s19 b.s19

输出每行 `<sha256>  <payload_bytes>  <path>`；`--json` 输出机器可读列表。
比较两个构建的指纹：对同一文件分别跑两次，比较 sha256 是否相同即可。
"""

import argparse
import hashlib
import json
import os
import sys


def payload_hash(path):
    """返回 (sha256, payload_bytes, records)。"""
    with open(path, "r", encoding="ascii", errors="replace") as stream:
        lines = [line.strip().upper() for line in stream]
    payload = [line for line in lines if line and not line.startswith("S0")]
    digest = hashlib.sha256("\n".join(payload).encode("ascii")).hexdigest()
    payload_bytes = 0
    for line in payload:
        # S1: 2 字节地址 + 数据 + 1 字节校验；S2: 3 字节地址；S3: 4 字节地址
        if line.startswith(("S1", "S2", "S3")) and len(line) >= 8:
            count = int(line[2:4], 16)          # 记录剩余字节数（地址+数据+校验）
            address = {"S1": 2, "S2": 3, "S3": 4}[line[:2]]
            payload_bytes += max(0, count - address - 1)
    return digest, payload_bytes, len(payload)


def main():
    parser = argparse.ArgumentParser(description="S19 payload 哈希（剔除 S0 头）")
    parser.add_argument("files", nargs="+", help="一个或多个 .s19 文件")
    parser.add_argument("--json", action="store_true", help="输出 JSON")
    args = parser.parse_args()

    results = []
    for path in args.files:
        if not os.path.isfile(path):
            print("找不到文件：%s" % path, file=sys.stderr)
            return 2
        digest, size, records = payload_hash(path)
        results.append({"path": path, "sha256": digest,
                        "payload_bytes": size, "records": records})

    if args.json:
        print(json.dumps(results, ensure_ascii=False, indent=2))
    else:
        for item in results:
            print("%s  %8d B  %s" % (item["sha256"], item["payload_bytes"], item["path"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
