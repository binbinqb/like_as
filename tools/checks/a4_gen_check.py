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

## 产物形态（P4-3 之后只有两种）

1. **整文件生成**：Can / CanTrcv / CanTp / CanSM / PduR / Com 直接写
   入库路径（`config/`、`app/config/`、`boot/config/`），没有 `GEN/` 中间目录，
   也没有"拷入"这一步。
2. **注入区块**：`CanIf_Cfg.c` 的手写骨架里由新工具改写三个
   `@generated BEGIN/END` 区块。

生成全部通过 `tools/new_config_tool/tool.py` 的子进程完成——本脚本不 import
生成器内部实现，测的是"命令行这一层"真实写出的字节。

## 用法

    python tools/checks/a4_gen_check.py             # 跑两遍生成链 + 全部断言
    python tools/checks/a4_gen_check.py --static    # 不跑生成器，只做 C2/C3/C5/C6
    python tools/checks/a4_gen_check.py -v          # 打印每一步生成命令

@note `--static` 不依赖任何 `GEN/` 残留：旧实现曾用未跟踪的 `GEN/` 目录判断
      "生成物在哪"，仓库清干净后就会误报。现在产物清单是显式写死的。

@author binbina
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import PROJECT_REL
import hashlib
import io
import os
import re
import subprocess
import sys

ROOT = _ROOT
PROJ = os.path.join(ROOT, *PROJECT_REL.split("/"))
CFG = os.path.join(PROJ, "config")
APP_SRC = os.path.join(PROJ, "app", "src")

sys.path.insert(0, os.path.join(ROOT, "tools", "checks"))

from tools.config import gen_gate  # noqa: E402  （产物清单只维护一份）

# ── 产物清单：七层生成链会重写的全部入库文件（相对项目目录）──────────
ARTIFACTS = gen_gate.ARTIFACTS

# ── 生成链：顺序 = 依赖顺序，与 config.py 的 generate 保持一致 ──────────
TOOL = os.path.join(ROOT, "tools", "new_config_tool", "tool.py")
GEN_STEPS = [
	("Can", ["generate", "--out", os.path.join(CFG, "Can_Cfg.c")]),
	("CanTrcv", ["cantrcv-generate", "--write"]),
	("CanIf", ["canif-generate", "--write"]),
	("PduR", ["pdur-generate", "--write"]),
	("CanTp", ["cantp-generate", "--write"]),
	("CanSM", ["cansm-generate", "--write"]),
	("Com", ["com-generate", "--write"]),
]

# 注入区块：手写文件里的 @generated BEGIN/END
INJECT_FILES = [
	os.path.join(CFG, "CanIf_Cfg.c"),
]

# 反向断言对象：这几个文件永远不许被生成器覆盖
HANDWRITTEN_MUST_CLEAN = [
	os.path.join(APP_SRC, "runtime", "main.c"),
	os.path.join(APP_SRC, "runtime", "EcuM_Cfg.c"),
	os.path.join(APP_SRC, "services", "signals", "bcm_sig_cfg.c"),
	os.path.join(PROJ, "app", "config", "Dcm_Cfg.c"),
]

TIMESTAMP_RE = re.compile(r"Generated at \w{3} ")
TAG_RE = re.compile(r"^\s*\*\s*@generated\s*$", re.M)
BEGIN_RE = re.compile(r"@generated BEGIN:[^\n]*")
END_RE = re.compile(r"@generated END:[^\n]*")

results = []   # (编号, 是否通过, 说明)


def rel(p):
	return os.path.relpath(p, ROOT).replace("\\", "/")


def sha(p):
	h = hashlib.sha256()
	with open(p, "rb") as f:
		h.update(f.read())
	return h.hexdigest()


def read(p):
	return io.open(p, encoding="utf-8", errors="replace").read()


def artifact_paths():
	"""产物绝对路径（顺序与 gen_gate.ARTIFACTS 一致）。"""
	return [gen_gate.project_path(ROOT, name) for name in ARTIFACTS]


def gen_files():
	"""返回全部**存在**的生成物。"""
	return [p for p in artifact_paths() if os.path.isfile(p)]


def missing_artifacts():
	return [name for name in ARTIFACTS
	        if not os.path.isfile(gen_gate.project_path(ROOT, name))]


def snapshot():
	"""对全部产物取哈希（缺失记 None，让 C1 能看出"丢了"）。"""
	s = {}
	for name in ARTIFACTS:
		p = gen_gate.project_path(ROOT, name)
		s[name] = sha(p) if os.path.isfile(p) else None
	return s


def run_generate(verbose=False):
	"""按依赖顺序子进程调用新工具的七层 generate。"""
	for label, argv in GEN_STEPS:
		cmd = [sys.executable, "-X", "utf8", TOOL] + argv
		if verbose:
			print("  $ %s" % " ".join(cmd))
		r = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE,
		                   stderr=subprocess.STDOUT)
		if r.returncode != 0:
			out = r.stdout.decode("utf-8", "replace").strip().splitlines()
			results.append(("C0", False, "%s 层生成失败：%s"
			                % (label, " | ".join(out[-3:]) if out else "rc=%d" % r.returncode)))
			return False
	return True


def check_c1(s0, s1, s2, verbose):
	"""连跑两遍：第一遍必须与入库一致，第二遍必须与第一遍一致。"""
	changed_1 = sorted([k for k in set(s1) | set(s0) if s0.get(k) != s1.get(k)])
	if changed_1:
		results.append(("C1a", False,
		                "首次重生成改动了 %d 个入库文件（产物落后于真源，请提交）：%s"
		                % (len(changed_1), ", ".join(changed_1[:4]))))
	else:
		results.append(("C1a", True, "首次重生成零改动（入库产物与真源已同步）"))

	changed_2 = sorted([k for k in set(s2) | set(s1) if s1.get(k) != s2.get(k)])
	if changed_2:
		results.append(("C1b", False,
		                "第二遍又改了 %d 个文件，不幂等：%s"
		                % (len(changed_2), ", ".join(changed_2[:6]))))
	else:
		results.append(("C1b", True, "连跑两遍逐字节相同（%d 个文件）" % len(s2)))


def check_c2_c3(files):
	no_tag, has_ts = [], []
	for p in files:
		t = read(p)
		if not TAG_RE.search(t):
			no_tag.append(rel(p))
		if TIMESTAMP_RE.search(t):
			has_ts.append(rel(p))
	if no_tag:
		results.append(("C2", False, "缺 @generated 标记：%s" % ", ".join(no_tag)))
	else:
		results.append(("C2", True, "%d 个生成物均带 @generated" % len(files)))
	if has_ts:
		results.append(("C3", False, "仍带生成时间戳：%s" % ", ".join(has_ts)))
	else:
		results.append(("C3", True, "无 wall-clock 时间戳"))


def check_c5():
	bad = []
	for p in INJECT_FILES:
		if not os.path.isfile(p):
			bad.append("%s 不存在" % rel(p))
			continue
		t = read(p)
		nb, ne = len(BEGIN_RE.findall(t)), len(END_RE.findall(t))
		if nb == 0 and ne == 0:
			continue          # 该文件本来就没有生成区块，合法
		if nb != ne:
			bad.append("%s BEGIN/END 不配对（%d/%d）" % (rel(p), nb, ne))
			continue
		# 区块体非空：BEGIN 行之后紧跟 END 视为空区块
		for m in BEGIN_RE.finditer(t):
			tail = t[m.end():]
			nxt = END_RE.search(tail)
			if nxt is not None and tail[:nxt.start()].strip() == "":
				bad.append("%s 存在空生成区块" % rel(p))
	if bad:
		results.append(("C5", False, "；".join(bad)))
	else:
		results.append(("C5", True, "注入区块成对且非空"))


def check_c6():
	"""反向断言：应用层文件里出现 @generated 说明生成器越界改业务代码。"""
	bad = []
	for p in HANDWRITTEN_MUST_CLEAN:
		if not os.path.isfile(p):
			continue
		t = read(p)
		if "@generated" in t:
			bad.append(rel(p))
	if bad:
		results.append(("C6", False, "手写文件被标成生成物：%s" % ", ".join(bad)))
	else:
		results.append(("C6", True, "应用层/手写控制文件均未被生成器触碰"))


def main():
	static = "--static" in sys.argv
	verbose = "-v" in sys.argv

	missing = missing_artifacts()
	if missing:
		results.append(("C0", False, "缺少产物：%s" % ", ".join(missing)))
	files = gen_files()
	if not files:
		print("没有找到任何生成物，检查路径：%s" % CFG)
		return 1

	if static:
		results.append(("C1", True, "跳过（--static）"))
	else:
		if missing:
			results.append(("C1", True, "跳过生成（产物清单不齐，先修 C0）"))
		else:
			s0 = snapshot()
			if run_generate(verbose):
				s1 = snapshot()
				if run_generate(verbose):
					s2 = snapshot()
					check_c1(s0, s1, s2, verbose)
	# C2/C3 只针对整文件生成物：CanIf_Cfg.c 是"手写骨架 + 注入区块"，
	# 它的生成区块由 C5 单独断言（要求它带 @generated 会把注入模型判死）。
	whole = [p for p in files if p not in INJECT_FILES]
	check_c2_c3(whole)
	check_c5()
	check_c6()

	print("== A4 生成一致性 ==")
	fail = 0
	for code, ok, msg in results:
		print("  [%s] %-4s %s" % ("PASS" if ok else "FAIL", code, msg))
		if not ok:
			fail += 1
	print("-- %d 项断言，%d 项失败" % (len(results), fail))
	return 0 if fail == 0 else 1


if __name__ == "__main__":
	sys.exit(main())
