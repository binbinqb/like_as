# -*- coding: utf-8 -*-
"""工具边界检查：把设计文档里的规则变成可执行断言。

## 为什么需要它

《like_as 架构设计》§5 里的边界此前只写在文档里，靠人记。规则一旦不可执行，
重构几轮就会重新长出重复定义。本脚本把五条规则变成可判定的断言，进静态回归。

## 断言

| 编号 | 规则 | 级别 | 违规后果 |
|------|------|------|----------|
| B1 | 工具链绝对路径只允许出现在 `cmake/toolchain/` | 错误 | 换机器要改多处，漏改即漂移 |
| B2 | `tools/config/` 不得 import `tools/checks/` | 错误 | 依赖成环，checks 不再能独立跑 |
| B3 | 构建期不得写仓库（CMake 调 `config.py sync`） | 错误 | 构建不再是纯函数 |
| B4 | 项目名字面量只允许在 `tools/common/project.py` | 错误 | 换项目要逐个脚本改 |
| B5 | `SKILL.md` 里引用的源码路径必须存在 | 错误 | 文档指路指向已删除的文件 |
| B6 | 活文档（根/工具/项目 README、`doc/README`）的本地链接必须可解析 | 错误 | 重构后文档互相指空 |

## B3 的历史

P4 时 B3 是告警：通信同步还挂在构建图里，移出需要 `sync --check` 兜底。
P5 把同步移出、补上只读守门后，B3 切成错误——构建期写仓库重新成为硬违规。

## 用法

    python tools/checks/tool_boundary_check.py
    python tools/checks/tool_boundary_check.py --root <另一份仓库>   # 负例验证用

@author binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import argparse
import os
import re
import sys
import urllib.parse

ROOT = _ROOT

MD_LINK_RE = re.compile(r"\]\(([^)\s]+)\)")

SKIP_DIRS = {".git", "build", ".cache", ".workbuddy", "__pycache__", "node_modules"}
CODE_SUFFIX = (".py", ".cmake", ".bat", ".json", ".txt")
CMAKELISTS = "CMakeLists.txt"

# ── B1：工具链绝对路径 ───────────────────────────────────────────────────
# 本文件必须包含这些模式本身，因此 B1 与 B4 都会跳过自身。
SELF = os.path.join("tools", "checks", "tool_boundary_check.py")
TOOLCHAIN_HOME = os.path.join("cmake", "toolchain")
TOOLCHAIN_RE = re.compile(
    r"(?:[A-Za-z]:[\\/](?:app|soft)[\\/][Gg][Cc][Cc])"          # 常见安装根目录
    r"|(?:[A-Za-z]:[\\/][^\s\"']*arm-none-eabi-(?:gcc|objcopy|gdb))"  # 绝对路径调用
)

# ── B2：反向依赖 ────────────────────────────────────────────────────────
REVERSE_IMPORT_RE = re.compile(r"^\s*(?:from|import)\s+tools\.checks\b")

# ── B4：项目名 ──────────────────────────────────────────────────────────
PROJECT_NAME = "cvm0146_evb"
PROJECT_HOME = os.path.join("tools", "common", "project.py")

# ── B5：skill 里的路径 ──────────────────────────────────────────────────
SKILL_ROOT = os.path.join(".agents", "skills")
BACKTICK_RE = re.compile(r"`([^`]+)`")
PATH_PREFIXES = ("tools/", "project/", "cmake/", "src/", "doc/")
SKIP_PATH_CHARS = set("*?<>{}|$\\ ")

results = []  # (编号, 级别, 是否通过, 说明)


def walk(root):
    """遍历仓库文件，跳过构建产物、缓存与 VCS 目录。"""
    for current, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for name in sorted(files):
            yield os.path.join(current, name)


def rel(root, path):
    return os.path.relpath(path, root).replace(os.sep, "/")


def read(path):
    # utf-8-sig：Windows 编辑器可能写 BOM，带 BOM 会让 ^ 锚点失效、漏判。
    with open(path, encoding="utf-8-sig", errors="replace") as stream:
        return stream.read()


def check_b1(root):
    """工具链绝对路径只允许出现在 cmake/toolchain/。"""
    offenders = []
    for path in walk(root):
        if path.endswith(".md"):
            continue                      # 文档里的安装路径是正常内容
        if not (path.endswith(CODE_SUFFIX) or os.path.basename(path) == CMAKELISTS):
            continue
        if rel(root, path).startswith(TOOLCHAIN_HOME + "/"):
            continue
        if rel(root, path) == SELF.replace(os.sep, "/"):
            continue
        for number, line in enumerate(read(path).splitlines(), 1):
            if TOOLCHAIN_RE.search(line):
                offenders.append("%s:%d" % (rel(root, path), number))
    results.append(("B1", "ERROR", not offenders,
                    "工具链绝对路径只出现在 cmake/toolchain/" if not offenders
                    else "工具链路径泄漏：%s" % ", ".join(offenders[:6])))


def check_b2(root):
    """tools/config 不得 import tools.checks。"""
    config_dir = os.path.join(root, "tools", "config")
    offenders = []
    for path in walk(config_dir):
        if not path.endswith(".py"):
            continue
        for number, line in enumerate(read(path).splitlines(), 1):
            if REVERSE_IMPORT_RE.match(line):
                offenders.append("%s:%d" % (rel(root, path), number))
    results.append(("B2", "ERROR", not offenders,
                    "tools/config 未反向依赖 checks" if not offenders
                    else "反向依赖：%s" % ", ".join(offenders)))


def cmake_code(path):
    """去掉 CMake 注释后的代码文本。

    @note 规则约束的是"构建期是否真的调用了配置同步"，不是注释里能不能提它。
          按行截掉 # 之后的内容，避免说明文字把断言误判成违规。
    """
    return "\n".join(line.split("#", 1)[0] for line in read(path).splitlines())


def check_b3(root):
    """构建期不得写仓库：CMake 里不应同时出现 config.py 与 sync。"""
    offenders = []
    for path in walk(root):
        if not (path.endswith(".cmake") or os.path.basename(path) == CMAKELISTS):
            continue
        code = cmake_code(path)
        if "config.py" in code and "sync" in code:
            offenders.append(rel(root, path))
    results.append(("B3", "ERROR", not offenders,
                    "构建图未调用配置同步" if not offenders
                    else "构建期调用 sync（应改为链外）：%s" % ", ".join(offenders)))


def check_b4(root):
    """项目名字面量只允许在 tools/common/project.py。"""
    tools_dir = os.path.join(root, "tools")
    offenders = []
    for path in walk(tools_dir):
        if not path.endswith(".py") or "__pycache__" in path:
            continue
        if rel(root, path) == PROJECT_HOME.replace(os.sep, "/"):
            continue
        if rel(root, path) == SELF.replace(os.sep, "/"):
            continue
        for number, line in enumerate(read(path).splitlines(), 1):
            if PROJECT_NAME in line:
                offenders.append("%s:%d" % (rel(root, path), number))
    results.append(("B4", "ERROR", not offenders,
                    "项目名只在 tools/common/project.py" if not offenders
                    else "项目名写死：%s" % ", ".join(offenders[:6])))


def skill_paths(root):
    """抽取 SKILL.md 里以仓库目录开头的反引号路径。"""
    base = os.path.join(root, SKILL_ROOT)
    for current, dirs, files in os.walk(base):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        for name in files:
            if name != "SKILL.md":
                continue
            for token in BACKTICK_RE.findall(read(os.path.join(current, name))):
                token = token.strip().rstrip(".,;:()")
                if not token.startswith(PATH_PREFIXES):
                    continue
                if SKIP_PATH_CHARS & set(token):
                    continue              # 通配、占位、带空格的一律跳过
                if "/build/" in token:
                    continue              # 构建产物目录，克隆后本来就不存在
                yield rel(root, os.path.join(current, name)), token


def check_b5(root):
    """SKILL.md 里引用的源码路径必须存在。"""
    missing = []
    for skill, token in skill_paths(root):
        if not os.path.exists(os.path.join(root, token)):
            missing.append("%s → %s" % (skill, token))
    results.append(("B5", "ERROR", not missing,
                    "skill 文档路径均存在" if not missing
                    else "指向不存在的路径：%s" % "；".join(missing[:6])))


# ── B6：活文档的本地链接 ────────────────────────────────────────────────
# 只查随代码走的文档；历史快照（设计评审、历史验收记录等）允许指向当时的文件。
LIVING_DOCS = (
    "README.md",
    "doc/README.md",
    "project/cvm0146_evb/README.md",
)


def living_docs(root):
    """返回需要跟随进度的 markdown：根 README、doc/README、各层与项目 README。"""
    found = []
    for name in LIVING_DOCS:
        path = os.path.join(root, *name.split("/"))
        if os.path.isfile(path):
            found.append(path)
    for base in ("tools", "project"):
        for current, dirs, files in os.walk(os.path.join(root, base)):
            dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
            if "README.md" in files:
                found.append(os.path.join(current, "README.md"))
    return sorted(set(found))


def check_b6(root):
    """活文档里的本地相对链接必须真实存在。"""
    missing = []
    for path in living_docs(root):
        for target in MD_LINK_RE.findall(read(path)):
            if target.startswith(("http://", "https://", "mailto:", "#")):
                continue
            clean = urllib.parse.unquote(target.strip("<>").split("#")[0])
            if not clean or "/build/" in clean:
                continue
            if not os.path.exists(os.path.normpath(os.path.join(os.path.dirname(path), clean))):
                missing.append("%s → %s" % (rel(root, path), target))
    results.append(("B6", "ERROR", not missing,
                    "活文档本地链接均可解析" if not missing
                    else "断链：%s" % "；".join(missing[:6])))


def main():
    parser = argparse.ArgumentParser(description="工具边界检查")
    parser.add_argument("--root", default=ROOT, help="仓库根（默认本脚本所在仓库）")
    args = parser.parse_args()
    root = os.path.abspath(args.root)

    check_b1(root)
    check_b2(root)
    check_b3(root)
    check_b4(root)
    check_b5(root)
    check_b6(root)

    failed = 0
    warned = 0
    print("== 工具边界检查 ==")
    for code, level, ok, message in results:
        if ok:
            print("  [PASS] %-2s %s" % (code, message))
        elif level == "ERROR":
            failed += 1
            print("  [FAIL] %-2s %s" % (code, message))
        else:
            warned += 1
            print("  [WARN] %-2s %s" % (code, message))
    print("-- %d 项断言，%d 项失败，%d 项告警" % (len(results), failed, warned))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
