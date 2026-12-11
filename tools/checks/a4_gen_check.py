# -*- coding: utf-8 -*-
"""A4 生成一致性检查：重新生成不该改变任何一个字节。

## 这个脚本回答什么问题

"改完 YAML 跑一遍生成链，会不会吃掉手写的东西？"
"版本库里那几份 `*_Cfg.c` 到底是哪次生成的？"

判据来自《框架就绪度评估》A4（P4-3 起按新生成链调整）：

| 编号 | 判据 | 为什么必须 |
|------|------|------------|
| C0 | 七层产物清单齐全（14 份） | 少一份就是"构建用的还是旧配置" |
| C1 | 连跑两遍，两次产物逐字节相同（且与入库一致） | 带时间戳的产物永远对不上，没法复核 |
| C2 | 每个生成物都有 `* @generated` 标记 | 下一个人一眼能看出"别手改" |
| C3 | 生成物里不出现 `Generated at <星期> …` | 这是 C1 的直接死因 |
| C5 | 注入区块 `@generated BEGIN/END` 成对且非空 | 区块断裂会把整文件改坏 |
| C6 | 应用层文件里不出现 `@generated` | 反向断言：生成器碰不到业务代码 |

## 为什么在沙箱里生成（Codex F-08）

旧实现直接在工程里跑两遍生成，遇到"入库产物已漂移"时会**边报 FAIL 边改原树**：
审查现场被这一次运行改掉，后续复核拿到的已经不是原来的证据。

现在把 `tools/` 与 `project/<name>/`（去掉 `build/`）复制到临时目录，在副本里连跑两遍，
只读地比较副本产物与入库产物。原树在整个检查过程中不被写入。

## 产物形态（P4-3 之后只有两种）

1. **整文件生成**：Can / CanTrcv / CanTp / CanSM / PduR / Com 直接写
   入库路径（`config/`、`app/config/`、`boot/config/`），没有 `GEN/` 中间目录，
   也没有"拷入"这一步。
2. **注入区块**：`CanIf_Cfg.c` 的手写骨架里由新工具改写三个
   `@generated BEGIN/END` 区块。

生成全部通过 `tools/new_config_tool/tool.py` 的子进程完成——本脚本不 import
生成器内部实现，测的是"命令行这一层"真实写出的字节。

## 用法

    python tools/checks/a4_gen_check.py             # 沙箱跑两遍生成链 + 全部断言
    python tools/checks/a4_gen_check.py --static    # 不跑生成器，只做 C2/C3/C5/C6
    python tools/checks/a4_gen_check.py -v          # 打印每一步生成命令
    python tools/checks/a4_gen_check.py --self-test # 证伪：预置漂移必须判红且原树不变

@note `--static` 不依赖任何 `GEN/` 残留：旧实现曾用未跟踪的 `GEN/` 目录判断
      "生成物在哪"，仓库清干净后就会误报。现在产物清单是显式写死的。

@author binbina
"""

import os as _os, sys as _sys
_sys.dont_write_bytecode = True   # 最早设置：后续 import 也不往仓库写 __pycache__
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import PROJECT_REL
import hashlib
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = _ROOT
PROJ_REL_PARTS = PROJECT_REL.split("/")
TOOL_REL = os.path.join("tools", "new_config_tool", "tool.py")

sys.path.insert(0, os.path.join(ROOT, "tools", "checks"))

from tools.config import gen_gate  # noqa: E402  （产物清单只维护一份）

# ── 产物清单：七层生成链会重写的全部入库文件（相对项目目录）──────────
ARTIFACTS = gen_gate.ARTIFACTS

# 注入区块：手写文件里的 @generated BEGIN/END
INJECT_FILES_REL = ["config/CanIf_Cfg.c"]

# 反向断言对象：这几个文件永远不许被生成器覆盖
HANDWRITTEN_MUST_CLEAN_REL = [
	"app/src/runtime/main.c",
	"app/src/runtime/EcuM_Cfg.c",
	"app/src/services/signals/bcm_sig_cfg.c",
	"app/config/Dcm_Cfg.c",
]

TIMESTAMP_RE = re.compile(r"Generated at \w{3} ")
TAG_RE = re.compile(r"^\s*\*\s*@generated\s*$", re.M)
BEGIN_RE = re.compile(r"@generated BEGIN:[^\n]*")
END_RE = re.compile(r"@generated END:[^\n]*")


# ============================ [ 路径与快照 ] ============================

def project_root(root):
    return os.path.join(root, *PROJ_REL_PARTS)


def project_path(root, rel):
    return gen_gate.project_path(root, rel)


def rel(root, p):
    return os.path.relpath(p, root).replace("\\", "/")


def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def read(p):
    return io.open(p, encoding="utf-8", errors="replace").read()


def artifact_paths(root):
    """产物绝对路径（顺序与 gen_gate.ARTIFACTS 一致）。"""
    return [project_path(root, name) for name in ARTIFACTS]


def gen_files(root):
    return [p for p in artifact_paths(root) if os.path.isfile(p)]


def missing_artifacts(root):
    return [name for name in ARTIFACTS if not os.path.isfile(project_path(root, name))]


def snapshot(root):
    """对全部产物取哈希（缺失记 None，让 C1 能看出"丢了"）。"""
    return {name: (sha(project_path(root, name))
                    if os.path.isfile(project_path(root, name)) else None)
            for name in ARTIFACTS}


# ============================ [ 沙箱 ] ============================

def make_sandbox(source_root=ROOT):
    """复制 tools/ 与 project/<name>/（只去掉工程 build/）到临时目录。"""
    tmp = tempfile.mkdtemp(prefix="likeas_a4_")
    bytecode = shutil.ignore_patterns("__pycache__", "*.pyc")
    shutil.copytree(os.path.join(source_root, "tools"),
                    os.path.join(tmp, "tools"), ignore=bytecode)
    # 只排除工程构建树；不能用 ignore_patterns("build")——会连 tools/build/ 一起排掉
    shutil.copytree(project_root(source_root), project_root(tmp),
                    ignore=shutil.ignore_patterns("build", "__pycache__", "*.pyc"))
    return tmp


def gen_steps(root):
    """生成链：顺序 = 依赖顺序，与 config.py 的 generate 保持一致。"""
    cfg = os.path.join(project_root(root), "config")
    return [
        ("Can", ["generate", "--out", os.path.join(cfg, "Can_Cfg.c")]),
        ("CanTrcv", ["cantrcv-generate", "--write"]),
        ("CanIf", ["canif-generate", "--write"]),
        ("PduR", ["pdur-generate", "--write"]),
        ("CanTp", ["cantp-generate", "--write"]),
        ("CanSM", ["cansm-generate", "--write"]),
        ("Com", ["com-generate", "--write"]),
    ]


def run_generate(root, results, verbose=False):
    """在 root 下按依赖顺序子进程调用新工具的七层 generate。"""
    tool = os.path.join(root, TOOL_REL)
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1")
    for label, argv in gen_steps(root):
        cmd = [sys.executable, "-X", "utf8", tool] + argv
        if verbose:
            print("  $ %s" % " ".join(cmd))
        r = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        if r.returncode != 0:
            out = r.stdout.decode("utf-8", "replace").strip().splitlines()
            results.append(("C0", False, "%s 层生成失败：%s"
                            % (label, " | ".join(out[-3:]) if out else
                               "rc=%d" % r.returncode)))
            return False
    return True


# ============================ [ 断言 ] ============================

def check_c1(results, s_repo, s_run1, s_run2):
    changed_1 = sorted([k for k in set(s_run1) | set(s_repo)
                        if s_repo.get(k) != s_run1.get(k)])
    if changed_1:
        results.append(("C1a", False,
                        "重新生成会改动 %d 个入库文件（产物落后于真源，请提交）：%s"
                        % (len(changed_1), ", ".join(changed_1[:4]))))
    else:
        results.append(("C1a", True, "重新生成零改动（入库产物与真源已同步）"))

    changed_2 = sorted([k for k in set(s_run2) | set(s_run1)
                        if s_run1.get(k) != s_run2.get(k)])
    if changed_2:
        results.append(("C1b", False,
                        "第二遍又改了 %d 个文件，不幂等：%s"
                        % (len(changed_2), ", ".join(changed_2[:6]))))
    else:
        results.append(("C1b", True, "连跑两遍逐字节相同（%d 个文件）" % len(s_run2)))


def check_c2_c3(results, files, root):
    no_tag, has_ts = [], []
    for p in files:
        t = read(p)
        if not TAG_RE.search(t):
            no_tag.append(rel(root, p))
        if TIMESTAMP_RE.search(t):
            has_ts.append(rel(root, p))
    if no_tag:
        results.append(("C2", False, "缺 @generated 标记：%s" % ", ".join(no_tag)))
    else:
        results.append(("C2", True, "%d 个生成物均带 @generated" % len(files)))
    if has_ts:
        results.append(("C3", False, "仍带生成时间戳：%s" % ", ".join(has_ts)))
    else:
        results.append(("C3", True, "无 wall-clock 时间戳"))


def check_c5(results, root):
    bad = []
    for name in INJECT_FILES_REL:
        p = project_path(root, name)
        if not os.path.isfile(p):
            bad.append("%s 不存在" % rel(root, p))
            continue
        t = read(p)
        nb, ne = len(BEGIN_RE.findall(t)), len(END_RE.findall(t))
        if nb == 0 and ne == 0:
            continue          # 该文件本来就没有生成区块，合法
        if nb != ne:
            bad.append("%s BEGIN/END 不配对（%d/%d）" % (rel(root, p), nb, ne))
            continue
        for m in BEGIN_RE.finditer(t):
            tail = t[m.end():]
            nxt = END_RE.search(tail)
            if nxt is not None and tail[:nxt.start()].strip() == "":
                bad.append("%s 存在空生成区块" % rel(root, p))
    if bad:
        results.append(("C5", False, "；".join(bad)))
    else:
        results.append(("C5", True, "注入区块成对且非空"))


def check_c6(results, root):
    """反向断言：应用层文件里出现 @generated 说明生成器越界改业务代码。"""
    bad = []
    for name in HANDWRITTEN_MUST_CLEAN_REL:
        p = project_path(root, name)
        if os.path.isfile(p) and "@generated" in read(p):
            bad.append(rel(root, p))
    if bad:
        results.append(("C6", False, "手写文件被标成生成物：%s" % ", ".join(bad)))
    else:
        results.append(("C6", True, "应用层/手写控制文件均未被生成器触碰"))


# ============================ [ 主流程 ] ============================

def run_checks(root, static=False, verbose=False):
    """对 root 代表的仓库做全部断言；生成在一次性沙箱里完成，root 只读。"""
    results = []
    missing = missing_artifacts(root)
    if missing:
        results.append(("C0", False, "缺少产物：%s" % ", ".join(missing)))
    files = gen_files(root)
    if not files:
        results.append(("C0", False, "没有找到任何生成物（检查 %s）" % project_root(root)))
        return results

    if static:
        results.append(("C1", True, "跳过（--static）"))
        inject_paths = [project_path(root, n) for n in INJECT_FILES_REL]
        whole = [p for p in files if p not in inject_paths]
        check_c2_c3(results, whole, root)
    else:
        if missing:
            results.append(("C1", True, "跳过生成（产物清单不齐，先修 C0）"))
        else:
            s_repo = snapshot(root)
            tmp = make_sandbox(root)
            try:
                if run_generate(tmp, results, verbose):
                    s_run1 = snapshot(tmp)
                    if run_generate(tmp, results, verbose):
                        s_run2 = snapshot(tmp)
                        check_c1(results, s_repo, s_run1, s_run2)
                        # C2/C3 针对副本里刚生成的文件（原树只读）
                        tmp_files = [p for p in artifact_paths(tmp) if os.path.isfile(p)]
                        tmp_inject = [project_path(tmp, n) for n in INJECT_FILES_REL]
                        whole = [p for p in tmp_files if p not in tmp_inject]
                        check_c2_c3(results, whole, tmp)
            finally:
                shutil.rmtree(tmp, ignore_errors=True)
                if os.path.isdir(tmp):
                    print("  [WARN] 沙箱未清理：%s" % tmp, file=sys.stderr)

    # C5 判断原树注入区块（手写骨架的一部分），C6 读原树手写文件，两者都只读
    check_c5(results, root)
    check_c6(results, root)
    return results


def print_results(results):
    print("== A4 生成一致性 ==")
    fail = 0
    for code, ok, msg in results:
        if code == "C1a":
            code = "C1"
        print("  [%s] %-4s %s" % ("PASS" if ok else "FAIL", code, msg))
        if not ok:
            fail += 1
    print("-- %d 项断言，%d 项失败" % (len(results), fail))
    return fail


def self_test():
    """证伪：预置漂移必须判红，且原树文件哈希不变。"""
    sandbox = make_sandbox(ROOT)
    try:
        target = project_path(sandbox, ARTIFACTS[0])
        with open(target, "ab") as f:
            f.write(b"\n/* pre-placed drift */\n")
        before = sha(target)
        results = run_checks(sandbox)
        fail = print_results(results)
        after = sha(target)
        ok = (fail > 0) and (before == after)
        print("  [%s] 自检 预置漂移：判红=%s，原文件哈希不变=%s"
              % ("PASS" if ok else "FAIL", fail > 0, before == after))
        return 0 if ok else 1
    finally:
        shutil.rmtree(sandbox, ignore_errors=True)


def main():
    static = "--static" in sys.argv
    verbose = "-v" in sys.argv
    if "--self-test" in sys.argv:
        return self_test()
    results = run_checks(ROOT, static=static, verbose=verbose)
    return 0 if print_results(results) == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
