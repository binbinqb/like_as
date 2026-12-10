# -*- coding: utf-8 -*-
"""
@file    release_build.py
@brief   四镜像可复现交付验收：构建、payload 哈希、报告、两轮与基线比较
@details 发布前的一键验收。对 App / AppB / App-no-shell / Boot 四个镜像依次调用
         `tools/build/build.py --reproducible` 构建，复用
         `tools/checks/s19_payload_hash.py` 的 payload 口径（剔除 S0 头）计算
         sha256 / payload 字节数 / 记录数，输出报告（默认
         `build/release_report.json`）并打印表格。

         - 默认：构建四镜像并出报告；
         - `--twice`：第一轮后清理重建一轮，逐镜像比 SAME/DIFF，任一 DIFF 返回非 0；
         - `--baseline <json>`：与归档报告比较，用于发布复验；
         - `--skip-build`：不构建，只对现有 S19 出报告（可与 --baseline 组合）。

         本脚本只做编排，不复刻构建逻辑，也不改任何入库文件。

@author  binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import datetime
import json
import os
import re
import subprocess
import sys

from tools.checks.s19_payload_hash import payload_hash  # noqa: E402
from tools.common.project import default_name, firmware, load  # noqa: E402

ROOT = _ROOT

SCHEMA = "likeas.release_build/1"
DEFAULT_OUT = "build/release_report.json"
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")

# 发布验收的四个镜像：标签、build.py 的 --app、profile、产物文件名。
# 顺序即构建顺序；路径一律由 project.json 推导，不在这里写死目录。
RELEASE_IMAGES = (
    ("App", "App", None, "App.s19"),
    ("AppB", "AppB", None, "AppB.s19"),
    ("App-no-shell", "App", "no-shell", "App.s19"),
    ("Boot", "Boot", None, "Boot.s19"),
)


# ── 路径与命令 ──────────────────────────────────────────────────────────
def rel(path):
    """仓库内绝对路径 → 正斜杠相对路径；跨盘等无法 relativize 时返回原串。"""
    try:
        return os.path.relpath(path, ROOT).replace(os.sep, "/")
    except ValueError:
        return str(path)


def resolve_path(path):
    """相对路径按仓库根解析，保证从任意工作目录调用行为一致。"""
    return os.path.abspath(path if os.path.isabs(path) else os.path.join(ROOT, path))


def display_command(command):
    """把真实命令渲染成可归档的形式：解释器写 python，仓库内路径写相对路径。"""
    shown = []
    for token in command:
        if token == sys.executable:
            shown.append("python")
            continue
        text = str(token)
        if os.path.isabs(text):
            text = rel(text)
        shown.append(text)
    return " ".join(shown)


def run(command):
    """执行命令并返回 rc；输出直接继承到控制台。"""
    print("    $ %s" % display_command(command))
    try:
        completed = subprocess.run(command, cwd=ROOT, check=False)
    except FileNotFoundError:
        print("[ERROR] 命令不存在：%s" % command[0], file=sys.stderr)
        return 2
    return completed.returncode


def release_images(project_name):
    """按 RELEASE_IMAGES 生成四个镜像的路径描述（路径来自 project.json）。"""
    images = []
    for name, image, profile, filename in RELEASE_IMAGES:
        absolute = firmware(image, filename, profile, project_name)
        images.append({
            "name": name,
            "image": image,
            "profile": profile,
            "path": rel(absolute),
            "abs": absolute,
        })
    return images


def build_command(spec, args, project_name):
    """单个镜像的 build.py 命令；--reproducible 固定 __DATE__/__TIME__。"""
    command = [sys.executable, "-B",
               os.path.join(ROOT, "tools", "build", "build.py"),
               "--project", project_name,
               "--app", spec["image"]]
    if spec["profile"]:
        command += ["--profile", spec["profile"]]
    command += ["--reproducible", "--source-date-epoch", str(args.source_date_epoch)]
    if args.jobs:
        command += ["-j", str(args.jobs)]
    return command


def planned_commands(images, args, project_name, force_clean):
    """本轮将执行的命令（归档进报告）；build.py 的 -c 只清不建，故清理单独一次。"""
    commands = []
    for spec in images:
        command = build_command(spec, args, project_name)
        if force_clean or args.clean:
            commands.append(display_command(command + ["--clean"]))
        commands.append(display_command(command))
    return commands


# ── 构建与产物采集 ──────────────────────────────────────────────────────
def collect_payloads(images):
    """读取四个 S19，计算 payload 指纹；缺文件抛 FileNotFoundError。"""
    rows = []
    for spec in images:
        if not os.path.isfile(spec["abs"]):
            raise FileNotFoundError(spec["path"])
        digest, size, records = payload_hash(spec["abs"])
        rows.append({
            "name": spec["name"],
            "image": spec["image"],
            "profile": spec["profile"],
            "path": spec["path"],
            "sha256": digest,
            "payload_bytes": size,
            "records": records,
        })
    return rows


def build_round(images, args, project_name, label, force_clean):
    """构建一轮并采集哈希；失败时打印原因并返回 None。"""
    total = len(images)
    for index, spec in enumerate(images, 1):
        profile = " --profile=%s" % spec["profile"] if spec["profile"] else ""
        print("[%s %d/%d] %s%s" % (label, index, total, spec["name"], profile))
        if force_clean or args.clean:
            rc = run(build_command(spec, args, project_name) + ["--clean"])
            if rc:
                print("[ERROR] 清理失败：%s rc=%d" % (spec["name"], rc), file=sys.stderr)
                return None
        rc = run(build_command(spec, args, project_name))
        if rc:
            print("[ERROR] 构建失败：%s rc=%d" % (spec["name"], rc), file=sys.stderr)
            return None
    try:
        return collect_payloads(images)
    except FileNotFoundError as error:
        print("[ERROR] 构建后找不到产物：%s" % error, file=sys.stderr)
        return None


# ── 比较 ────────────────────────────────────────────────────────────────
def normalize_path(path):
    """基线里的路径统一成仓库相对、正斜杠形式，方便跨报告匹配。"""
    if not path:
        return ""
    text = str(path).replace("\\", "/")
    if os.path.isabs(text):
        text = rel(text)
    if text.startswith("./"):
        text = text[2:]
    return text


def compare(current, reference):
    """逐镜像比较；按 name 优先、path 兜底匹配基线条目。"""
    by_name = {item["name"]: item for item in reference if item.get("name")}
    by_path = {}
    for item in reference:
        key = normalize_path(item.get("path"))
        if key:
            by_path[key] = item

    rows = []
    for item in current:
        expected = by_name.get(item["name"]) or by_path.get(normalize_path(item["path"]))
        if expected is None:
            rows.append({
                "name": item["name"], "status": "MISSING", "same": False,
                "sha256": item["sha256"], "reference_sha256": None,
                "payload_bytes": item["payload_bytes"], "reference_payload_bytes": None,
                "payload_bytes_same": None,
                "records": item["records"], "reference_records": None,
                "records_same": None,
            })
            continue
        reference_sha = expected.get("sha256")
        sha_same = item["sha256"] == reference_sha
        reference_bytes = expected.get("payload_bytes")
        reference_records = expected.get("records")
        # 基线缺字节数/记录数时只比哈希，避免把"没记"误判成"不一致"。
        bytes_same = True if reference_bytes is None else item["payload_bytes"] == reference_bytes
        records_same = True if reference_records is None else item["records"] == reference_records
        same = bool(sha_same and bytes_same and records_same)
        rows.append({
            "name": item["name"],
            "status": "SAME" if same else "DIFF",
            "same": same,
            "sha256": item["sha256"],
            "reference_sha256": reference_sha,
            "payload_bytes": item["payload_bytes"],
            "reference_payload_bytes": reference_bytes,
            "payload_bytes_same": bytes_same,
            "records": item["records"],
            "reference_records": reference_records,
            "records_same": records_same,
        })
    return rows


def load_baseline(path):
    """读取归档基线；兼容 release 报告（dict.images）与 s19 工具的 JSON 列表。"""
    with open(path, "r", encoding="utf-8-sig") as stream:
        data = json.load(stream)
    if isinstance(data, dict):
        entries = data.get("images") or []
        meta = data
    elif isinstance(data, list):
        entries = data
        meta = {}
    else:
        raise ValueError("基线格式无法识别（应为 release 报告或 s19 JSON 列表）")
    if not entries:
        raise ValueError("基线中没有镜像记录")
    for entry in entries:
        if not isinstance(entry, dict):
            raise ValueError("基线条目不是对象：%r" % (entry,))
        digest = str(entry.get("sha256", ""))
        if not SHA256_RE.match(digest):
            raise ValueError("基线 sha256 非法：%r" % (entry.get("path") or entry.get("name"),))
    git = meta.get("git") or {}
    return entries, {
        "path": rel(path),
        "generated_at": meta.get("generated_at"),
        "git_head": git.get("head") if isinstance(git, dict) else None,
        "source_date_epoch": meta.get("source_date_epoch"),
        "mode": meta.get("mode"),
    }


# ── 环境信息 ────────────────────────────────────────────────────────────
def _git(*args):
    try:
        completed = subprocess.run(["git", "-C", ROOT] + list(args),
                                   capture_output=True, encoding="utf-8",
                                   errors="replace", timeout=30)
    except (OSError, subprocess.SubprocessError):
        return None
    return completed.stdout.strip() if completed.returncode == 0 else None


def git_info():
    """报告里记录 HEAD / 分支 / 是否脏，便于复现时对账。"""
    head = _git("rev-parse", "HEAD")
    branch = _git("rev-parse", "--abbrev-ref", "HEAD")
    status = _git("status", "--porcelain")
    return {
        "head": head,
        "branch": branch,
        "subject": _git("show", "-s", "--format=%s"),
        "dirty": None if status is None else bool(status),
    }


def _probe(*command):
    """取工具版本首行；缺失或出错返回 unavailable，不影响验收本身。"""
    try:
        completed = subprocess.run(command, capture_output=True, encoding="utf-8",
                                   errors="replace", stdin=subprocess.DEVNULL, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return "unavailable"
    if completed.returncode:
        return "unavailable"
    lines = (completed.stdout or "").strip().splitlines()
    return lines[0].strip() if lines else "unavailable"


def environment_info():
    """记录复现相关的工具版本（只查 --version，不触发构建）。"""
    environment = {
        "python": sys.version.split()[0],
        "cmake": _probe("cmake", "--version"),
        "ninja": _probe("ninja", "--version"),
    }
    arm_gcc = os.environ.get("ARMGCC")
    if arm_gcc:
        environment["arm_gcc"] = _probe(os.path.join(arm_gcc, "bin", "arm-none-eabi-gcc.exe"),
                                        "--version")
    else:
        environment["arm_gcc"] = "ARMGCC 未设置"
    return environment


# ── 输出 ────────────────────────────────────────────────────────────────
def short(digest):
    return (digest or "-")[:12]


def print_payload_table(rows):
    print("")
    print("四镜像 payload（剔除 S0 头）：")
    print("镜像            payload字节  记录数  sha256")
    for row in rows:
        print("%-14s %12d  %6d  %s" % (row["name"], row["payload_bytes"],
                                       row["records"], row["sha256"]))


def print_compare_table(title, rows, reference_label, current_label):
    if title:
        print("")
        print(title)
    print("镜像            %-12s %-12s 结论" % (reference_label, current_label))
    for row in rows:
        print("%-14s %-12s %-12s %s" % (row["name"], short(row["reference_sha256"]),
                                       short(row["sha256"]), row["status"]))


def write_report(report, path):
    directory = os.path.dirname(path)
    if directory:
        os.makedirs(directory, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as stream:
        json.dump(report, stream, ensure_ascii=False, indent=2)
        stream.write("\n")


# ── 主流程 ──────────────────────────────────────────────────────────────
def build_parser():
    parser = argparse.ArgumentParser(
        description="四镜像可复现交付验收：构建 + payload 哈希 + 两轮/基线比较",
        epilog="示例：\n"
               "  python tools/build/release_build.py --twice\n"
               "  python tools/build/release_build.py --twice --clean\n"
               "  python tools/build/release_build.py --skip-build\n"
               "  python tools/build/release_build.py --twice "
               "--baseline doc/发布/四镜像payload基线.json",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--project", help="项目名（默认取 project.py 的默认项目）")
    parser.add_argument("--twice", action="store_true",
                        help="第一轮后清理重建一轮并逐镜像比较，任一 DIFF 返回非 0")
    parser.add_argument("--baseline", metavar="JSON",
                        help="与归档的 release 报告比较（发布复验）")
    parser.add_argument("--out", default=DEFAULT_OUT,
                        help="报告输出路径（默认 %s）" % DEFAULT_OUT)
    parser.add_argument("-j", "--jobs", type=int, help="传给 build.py 的并行数")
    parser.add_argument("--source-date-epoch", type=int, default=0, metavar="SECONDS",
                        help="配合 --reproducible 的时间戳，默认 0")
    parser.add_argument("--clean", action="store_true",
                        help="第一轮构建前先清理（--twice 的第二轮总是先清理）")
    parser.add_argument("--skip-build", action="store_true",
                        help="不构建，只对现有 S19 生成报告（可配合 --baseline）")
    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)

    if args.jobs is not None and args.jobs < 1:
        parser.error("--jobs 必须为正整数")
    if args.source_date_epoch < 0:
        parser.error("--source-date-epoch 不能为负")
    if args.twice and args.skip_build:
        parser.error("--twice 需要实际构建，不能与 --skip-build 同时使用")
    if args.skip_build and args.clean:
        parser.error("--clean 只对构建生效，不能与 --skip-build 同时使用")

    out_path = resolve_path(args.out)
    baseline_path = resolve_path(args.baseline) if args.baseline else None
    if baseline_path and out_path == baseline_path:
        parser.error("--out 不能覆盖 --baseline 指向的归档报告")
    if baseline_path and not os.path.isfile(baseline_path):
        parser.error("找不到基线报告：%s" % args.baseline)

    project_name = args.project or default_name()
    try:
        load(project_name)
        images = release_images(project_name)
    except FileNotFoundError:
        print("[ERROR] 找不到项目 %s 的 project.json" % project_name, file=sys.stderr)
        return 2
    except KeyError as error:
        print("[ERROR] project.json 缺少镜像/profile 定义：%s" % error, file=sys.stderr)
        return 2
    except ValueError as error:
        print("[ERROR] project.json 无法解析：%s" % error, file=sys.stderr)
        return 2

    baseline_entries = None
    baseline_meta = None
    if baseline_path:
        try:
            baseline_entries, baseline_meta = load_baseline(baseline_path)
        except (OSError, ValueError) as error:
            print("[ERROR] 读取基线失败：%s" % error, file=sys.stderr)
            return 2

    git = git_info()
    environment = environment_info()
    generated_at = datetime.datetime.now().astimezone().isoformat(timespec="seconds")
    dirty = "" if git.get("dirty") is None else ("（工作区有改动）" if git["dirty"] else "")
    head = (git.get("head") or "unknown")[:8]

    print("== 四镜像可复现验收 ==")
    print("项目：%s  HEAD：%s%s" % (project_name, head, dirty))
    print("时间：%s" % generated_at)
    if args.skip_build:
        mode = "skip-build"
        print("模式：skip-build（直接对现有 S19 计算 payload 哈希，不触发构建）")
        print("SOURCE_DATE_EPOCH=%d（仅记录，未参与构建）" % args.source_date_epoch)
    else:
        mode = "build-twice" if args.twice else "build"
        print("模式：%s  SOURCE_DATE_EPOCH=%d  reproducible=on" % (mode, args.source_date_epoch))

    commands = []
    if args.skip_build:
        try:
            round1 = collect_payloads(images)
        except FileNotFoundError as error:
            print("[ERROR] 找不到 S19：%s；--skip-build 需要四个产物都在" % error,
                  file=sys.stderr)
            return 2
    else:
        commands += planned_commands(images, args, project_name, force_clean=False)
        round1 = build_round(images, args, project_name, "第一轮", force_clean=False)
        if round1 is None:
            return 2
        if args.twice:
            commands += planned_commands(images, args, project_name, force_clean=True)
            round2 = build_round(images, args, project_name, "第二轮", force_clean=True)
            if round2 is None:
                return 2

    print_payload_table(round1)
    mismatches = []

    twice_rows = None
    if args.twice:
        twice_rows = compare(round2, round1)
        twice_same = all(row["same"] for row in twice_rows)
        print_compare_table("两轮重建比较（第二轮清理后重建）：", twice_rows, "第一轮", "第二轮")
        if not twice_same:
            mismatches += [row["name"] for row in twice_rows if not row["same"]]

    baseline_rows = None
    if baseline_entries is not None:
        baseline_rows = compare(round1, baseline_entries)
        baseline_same = all(row["same"] for row in baseline_rows)
        meta_parts = []
        if baseline_meta.get("git_head"):
            meta_parts.append("HEAD=%s" % baseline_meta["git_head"][:8])
        if baseline_meta.get("source_date_epoch") is not None:
            meta_parts.append("SOURCE_DATE_EPOCH=%s" % baseline_meta["source_date_epoch"])
        if baseline_meta.get("generated_at"):
            meta_parts.append("生成于 %s" % baseline_meta["generated_at"])
        print("")
        print("与基线比较：%s%s" % (baseline_meta.get("path"),
                                   "（%s）" % "，".join(meta_parts) if meta_parts else ""))
        print_compare_table("", baseline_rows, "基线", "当前")
        if not baseline_same:
            mismatches += [row["name"] for row in baseline_rows if not row["same"]]
        reasons = []
        if baseline_meta.get("git_head") and git.get("head") \
                and baseline_meta["git_head"] != git["head"]:
            reasons.append("HEAD 不同")
        if baseline_meta.get("source_date_epoch") is not None \
                and baseline_meta["source_date_epoch"] != args.source_date_epoch:
            reasons.append("SOURCE_DATE_EPOCH 不同")
        if reasons:
            print("[WARN] 基线环境与当前不同（%s），差异可能来自预期内的源码/时间戳变化；"
                  "核对后更新基线。" % "、".join(reasons), file=sys.stderr)

    report = {
        "schema": SCHEMA,
        "tool": "tools/build/release_build.py",
        "generated_at": generated_at,
        "mode": mode,
        "project": project_name,
        "reproducible": None if args.skip_build else True,
        "source_date_epoch": args.source_date_epoch,
        "clean": None if args.skip_build else args.clean,
        "jobs": args.jobs,
        "git": git,
        "environment": environment,
        "commands": commands,
        "images": round1,
    }
    if twice_rows is not None:
        report["twice"] = {
            "same": all(row["same"] for row in twice_rows),
            "round2": round2,
            "comparisons": twice_rows,
        }
    if baseline_rows is not None:
        report["baseline"] = {
            "path": baseline_meta.get("path"),
            "generated_at": baseline_meta.get("generated_at"),
            "git_head": baseline_meta.get("git_head"),
            "source_date_epoch": baseline_meta.get("source_date_epoch"),
            "same": all(row["same"] for row in baseline_rows),
            "comparisons": baseline_rows,
        }
    compared = twice_rows is not None or baseline_rows is not None
    report["result"] = {
        "same": (not mismatches) if compared else None,
        "compared": compared,
        "mismatches": sorted(set(mismatches)),
    }

    try:
        write_report(report, out_path)
    except OSError as error:
        print("[ERROR] 写报告失败：%s" % error, file=sys.stderr)
        return 2

    print("")
    if mismatches:
        print("[FAIL] 不一致镜像：%s" % ", ".join(sorted(set(mismatches))), file=sys.stderr)
        if args.skip_build:
            print("[WARN] --skip-build 读的是现有产物：若构建目录被默认构建（真实时间戳）"
                  "占用，DIFF 不代表发布件；发布复验请在构建目录空闲时跑 --twice。",
                  file=sys.stderr)
    elif twice_rows is not None or baseline_rows is not None:
        print("[PASS] %d/%d 镜像一致" % (len(round1), len(round1)))
    else:
        print("报告已生成；发布验收请用 --twice 做两轮复现，或用 --baseline 对照归档报告。")
    print("报告：%s" % rel(out_path))
    return 1 if mismatches else 0


if __name__ == "__main__":
    sys.exit(main())
