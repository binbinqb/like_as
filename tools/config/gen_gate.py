#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    gen_gate.py
@brief   配置生成门禁：判断这一轮构建要不要重新生成配置

@details @section GATE_WHY 为什么需要门禁

         完整生成链要跑七个渲染器（Can / CanTrcv / CanIf / PduR / CanTp /
         CanSM / Com），每次构建都跑一遍是给构建加固定税；完全不跑则是
         "改了 YAML 不生效"——后者更糟，而且没有任何提示。

         门禁把"要不要跑"压成一次哈希（`compute()` 只读文件、算 md5；
         整条 `config.py sync --check` 端到端约 0.2 s，大头是解释器启动与
         `config.py` 的模块导入）：输入没变、产物也没被手改，就跳过；
         否则照旧跑完整条生成链。

         @section GATE_INPUTS 指纹覆盖哪些输入

         | 类别 | 文件 | 算进去的理由 |
         |------|------|--------------|
         | 配置真源 | `config/*.yaml`（board/can/cantrcv/canif/cantp/cansm/pduR/com） | 直接决定产物 |
         | Shell 真源 | `app/config/Shell/Shell.json` | Board/Shell 生成物随它变 |
         | 生成器 | `tools/new_config_tool/**/*.py` | 改生成器等于改产物 |
         | 入口 | `tools/config/config.py` | 它决定生成顺序与收尾复核，变了也得重跑 |

         @note 客户 DBC **不再进构建门禁**：DBC 是客户资料、不入库，且旧生成器
         （含 DBC 解析器）已随 P4-3 删除。配置真源全部入库，所以"新克隆首跑"
         就是正常 `run`，不再有"缺 DBC → 降级"这条路径。

         @section GATE_ARTIFACT 为什么还要比对产物

         手工改生成物**之外**的文件是允许的（那些是人工设计说明），
         所以判据不能是"产物变了就重生成"——那会把人工内容冲掉。
         这里只检测一件事：产物是否仍是上一次生成的那一份。
         不是 → 有人改过生成物、或者产物丢了 → 必须重新生成，否则
         "仓库里的配置"与"YAML 说的配置"从此不是一回事。

         @warning 比对前一律做 **LF 归一**：生成器以文本模式写文件，
         Windows 下 `\\n` 可能被翻成 CRLF。`.gitattributes` 的 `text eol=lf`
         会让 git 看不见这个差异，所以"重新生成无 diff"只在 git 层成立。
         若按原始字节比对，CRLF 的产物会永远被判成漂移。

@author  binbina
@version V2.0.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：输入/产物指纹、四种判定、并发锁 |
| V2.0.0 | 2026-12-10 | binbina | P4-3：输入切 YAML 真源 + 新工具源码；去掉 DBC 降级分支；产物清单补全七层 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import hashlib
import io
import json
import os
import time

from tools.common.project import PROJECT_REL

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = _ROOT

# 构建目录与产物路径统一由 tools/common/project.py 从 project.json 推导；
# 本模块只保留门禁自身的状态文件位置。
STATE_REL = PROJECT_REL + "/build/.genstate.json"
LOCK_REL = PROJECT_REL + "/build/.genlock"

# 状态文件格式版本：改了 compute() 的算法/字段就 +1，旧状态自动作废。
STATE_VERSION = 2

# 拿不到锁时最多等多久（秒）；也是判定"锁是残留"的阈值。
LOCK_STALE_SEC = 600

# 输入：配置真源（相对项目目录；任何一份变了都要重生成）
INPUT_SRC = [
	"config/board.yaml",
	"config/can.yaml",
	"config/cantrcv.yaml",
	"config/canif.yaml",
	"config/cantp.yaml",
	"config/cansm.yaml",
	"config/pduR.yaml",
	"config/com.yaml",
	"app/config/Shell/Shell.json",
]

# 输入：生成器源码目录（整个目录的 .py 都算，含 boardgen 子目录）
INPUT_GEN_DIR = "tools/new_config_tool"

# 输入：生成链入口本身
#
# 为什么**不**把自己（gen_gate.py）算进去：它只决定"跑不跑"，不产出产物。
# 算进去的后果是"改一次门禁 → 下次构建白跑一遍生成"，而产物一个字节都不会变。
# 门禁算法本身变了、需要作废旧指纹时，改 STATE_VERSION 更直接。
INPUT_TOOLS = [
	"tools/config/config.py",
]

# 产物：七层生成链会重写的入库文件（相对项目目录）。
# 这份清单是**实测**出来的：逐一跑各层 generate 前后比对 mtime，
# 不是从脚本里读出来的 —— 读代码容易漏掉"boot 也有自己的一份 CanTp_Cfg.c"。
ARTIFACTS = [
	"config/Can_Cfg.c",
	"config/CanIf_Cfg.c",
	"config/CanIf_Cfg.h",
	"config/CanTrcv_Cfg.c",
	"config/CanTrcv_Cfg.h",
	"config/CanTp_Cfg.h",
	"config/CanTp_Cfg.c",
	"boot/config/CanTp_Cfg.c",
	"app/config/CanSM_Cfg.c",
	"app/config/CanSM_Cfg.h",
	"config/PduR_Cfg.c",
	"config/PduR_Cfg.h",
	"config/Com_Cfg.c",
	"config/Com_Cfg.h",
]


def project_path(root, rel):
	"""项目内相对路径 → 绝对路径。"""
	return os.path.join(root, *PROJECT_REL.split("/"), *rel.split("/"))


def _digest(path):
	"""文件的 LF 归一 md5；读不到返回 None（= 缺失）。"""
	try:
		with io.open(path, "rb") as f:
			data = f.read()
	except OSError:
		return None
	return hashlib.md5(data.replace(b"\r\n", b"\n")).hexdigest()


def _gen_py(root):
	"""列出生成器源码目录下的全部 .py（跳过 __pycache__）。"""
	d = os.path.join(root, *INPUT_GEN_DIR.split("/"))
	out = []
	for cur, dirs, files in os.walk(d):
		dirs[:] = sorted(x for x in dirs if x != "__pycache__")
		for fn in sorted(files):
			if fn.endswith(".py"):
				out.append(os.path.join(cur, fn))
	return out


def compute(root=None):
	"""算输入指纹 + 产物指纹。

	@param[in] root 仓库根，默认本文件所在目录的上一级

	@return dict
	        - `inputs`      {相对标签: md5}，缺失的输入不出现在表里
	        - `missing`     [缺失的输入标签]
	        - `artifacts`   {相对标签: md5 或 None}
	        - `fingerprint` 输入整体指纹（缺失项也参与，这样补回输入就会变）
	"""
	root = root or ROOT
	inputs = {}
	missing = []

	def add(label, path):
		h = _digest(path)
		if h is None:
			missing.append(label)
		else:
			inputs[label] = h

	for rel in INPUT_SRC:
		add(rel, project_path(root, rel))
	for rel in INPUT_TOOLS:
		add(rel, os.path.join(root, *rel.split("/")))
	gen_py = _gen_py(root)
	if not gen_py:
		# 生成器源码目录缺失/为空 = 无法生成，必须明确 blocked，不能当成"没变化"。
		missing.append(INPUT_GEN_DIR + "/**/*.py")
	for p in gen_py:
		add(os.path.relpath(p, root).replace(os.sep, "/"), p)

	h = hashlib.md5()
	for k in sorted(inputs):
		h.update(("%s=%s\n" % (k, inputs[k])).encode("utf-8"))
	for k in sorted(missing):
		h.update(("MISSING:%s\n" % k).encode("utf-8"))

	artifacts = {}
	for rel in ARTIFACTS:
		artifacts[rel] = _digest(project_path(root, rel))

	return {
		"inputs": inputs,
		"missing": missing,
		"artifacts": artifacts,
		"fingerprint": h.hexdigest(),
	}


def state_path(root=None):
	"""状态文件路径（仓库根，已 gitignore）。"""
	return os.path.join(root or ROOT, STATE_REL)


def load_state(root=None):
	"""读状态；不存在 / 损坏 / 版本不符一律返回 None（当作首次）。"""
	try:
		with io.open(state_path(root), encoding="utf-8") as f:
			st = json.load(f)
	except (OSError, ValueError):
		return None
	if not isinstance(st, dict) or st.get("version") != STATE_VERSION:
		return None
	return st


def save_state(root=None):
	"""把当前输入/产物指纹落盘。

	@note 用 `tmp + os.replace` 原子替换：App / AppB 两个构建并发时，
	      读到半个 JSON 会直接抛异常，比慢一点更糟。
	"""
	root = root or ROOT
	st = compute(root)
	st["version"] = STATE_VERSION
	st["generated_at"] = time.strftime("%Y-%m-%dT%H:%M:%S")
	p = state_path(root)
	os.makedirs(os.path.dirname(p), exist_ok=True)
	tmp = p + ".tmp"
	with io.open(tmp, "w", encoding="utf-8", newline="\n") as f:
		json.dump(st, f, ensure_ascii=False, indent=2, sort_keys=True)
		f.write("\n")
	os.replace(tmp, p)
	return st


def _changed_inputs(now, prev):
	"""列出"变了"的输入，用于把人指到具体文件。

	@note 只比**现在存在**的输入：输入被删掉不算"配置改了"，由 `blocked`
	      分支单独兜住（缺失的真源无法生成，也不该被当成"跳过=通过"）。
	"""
	old = prev.get("inputs", {})
	out = []
	for k, v in now["inputs"].items():
		if old.get(k) != v:
			out.append(k)
	return sorted(out)


def check(root=None, force=False):
	"""判定这一轮要不要重新生成。

	@param[in] root  仓库根
	@param[in] force 忽略指纹强制生成（`--force` / `--gen`）

	@return (action, reason, detail)
	        - `action` ∈ `{"run", "skip", "blocked"}`
	        - `reason` 一行中文说明
	        - `detail` 涉及的文件标签列表（可为空）
	"""
	root = root or ROOT
	now = compute(root)
	prev = load_state(root)

	if force:
		return "run", "显式要求重新生成（--force / --gen）", []
	if now["missing"]:
		return "blocked", "配置真源或工具源码缺失：%s" % "、".join(now["missing"]), now["missing"]

	if prev is None:
		return "run", "首次生成（无 %s）" % STATE_REL, []

	changed = _changed_inputs(now, prev)
	drift = [n for n in ARTIFACTS if prev.get("artifacts", {}).get(n) != now["artifacts"].get(n)]
	# 判据以**整体指纹**为准，逐文件差异只用来解释"到底哪个文件变了"。
	# 反过来（只比逐文件差异）会漏掉一类真实情况：被跟踪的输入**增减**
	# （比如往 INPUT_TOOLS 里加一个脚本），此时 now 里没有那个 key，
	# 逐文件比对看不到任何差异，指纹却已经变了。
	fp_same = prev.get("fingerprint") == now["fingerprint"]

	if fp_same and not drift:
		return "skip", "配置与产物均未变化", []

	if not fp_same:
		if changed:
			reason = "输入变化：%s" % "、".join(changed[:3])
			detail = changed
		else:
			reason = "指纹变化（输入集或指纹算法变更，旧记录作废）"
			detail = []
		return "run", reason, detail

	# 走到这里 = 输入没变，只有产物漂移
	return "run", "产物被改动或丢失：%s" % "、".join(drift[:3]), drift


def drift(root=None):
	"""只读判定：入库产物是否与配置真源、与上次同步记录一致。

	@details 这是 `sync` 移出构建图之后唯一的漂移守门。它**不生成、不写文件**，
	           所以可以放进 checks / pre-commit，也可以被任何人在任何时候跑。

	           三种结论：
	           - `ok`      输入指纹与产物哈希都与上次同步记录相同
	           - `unknown` 没有同步记录（新克隆），无法判定 —— 不假绿，也不拦人
	           - `drift`   配置真源/生成器变了（忘跑 sync），或入库产物被手改/未重新生成

	@return (status, reason, detail)
	"""
	root = root or ROOT
	now = compute(root)
	prev = load_state(root)
	if prev is None:
		return "unknown", "无同步记录（新克隆或从未运行过 sync），无法判定", []

	changed = _changed_inputs(now, prev)
	if prev.get("fingerprint") != now["fingerprint"]:
		detail = changed or ["（输入集变化）"]
		return "drift", "配置真源/生成器自上次同步后已变化：%s" % "、".join(detail[:4]), detail

	artifacts = [n for n in ARTIFACTS
	             if prev.get("artifacts", {}).get(n) != now["artifacts"].get(n)]
	if artifacts:
		return "drift", "入库产物被改动或与生成结果不符：%s" % "、".join(artifacts[:4]), artifacts

	return "ok", "配置真源与入库产物均与上次同步一致", []


def acquire_lock(root=None, timeout=LOCK_STALE_SEC):
	"""拿生成锁：App / AppB 两个构建并发时只允许一个进程真正生成。

	@param[in] timeout 最长等待秒数（同时是"残留锁"的判定阈值）

	@return True 拿到 / False 超时
	"""
	p = os.path.join(root or ROOT, LOCK_REL)
	os.makedirs(os.path.dirname(p), exist_ok=True)
	deadline = time.time() + timeout
	while True:
		try:
			fd = os.open(p, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
		except FileExistsError:
			# 上一个进程崩了会留下锁：超过阈值没被删就当残留清掉。
			try:
				if time.time() - os.path.getmtime(p) > LOCK_STALE_SEC:
					os.remove(p)
					continue
			except OSError:
				pass
			if time.time() >= deadline:
				return False
			time.sleep(0.2)
			continue
		os.write(fd, str(os.getpid()).encode("ascii"))
		os.close(fd)
		return True


def release_lock(root=None):
	"""释放生成锁（不存在也算成功）。"""
	try:
		os.remove(os.path.join(root or ROOT, LOCK_REL))
	except OSError:
		pass
