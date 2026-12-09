# -*- coding: utf-8 -*-
"""Kconfig 会话：把一棵 Kconfig 树读成界面能用的结构，并安全写回 `.conf`。

## 为什么不直接用 kconfiglib 的 write_config

`Kconfig.write_config()` 会重排符号、丢掉注释。工程里的 `app.conf` 带说明性注释
（例如 DET 那条），重排一次就没了。本模块的做法是**只改值，不动顺序和注释**：

- 逐行扫描原文件，命中 `CONFIG_X=y` / `# CONFIG_X is not set` 就替换这一行；
- 其余行（注释、空行、片段引入说明）原样保留；
- 新出现的符号追加到末尾。

## 用法

	session = Session(conf_path)
	for section in session.sections():
	    ...
	session.set("MODULE_SHELL", False)
	session.save()

@author binbina
"""

import io
import os
import re
import sys

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import kconfiglib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT_KCONFIG = os.path.join(ROOT, "Kconfig")

LINE_SET = re.compile(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$")
LINE_UNSET = re.compile(r"^#\s*(CONFIG_[A-Za-z0-9_]+) is not set\s*$")


def _is_menu(node):
	return node.item == kconfiglib.MENU


def _visible(node):
	"""菜单节点当前是否可见（依赖是否满足）。"""
	if node.dep is None:
		return True
	try:
		return bool(kconfiglib.expr_value(node.dep))
	except Exception:  # noqa: BLE001 —— 表达式无法求值时按可见处理，不误伤编辑
		return True


def _is_comment(node):
	return node.item == kconfiglib.COMMENT


class Session(object):
	"""一棵已加载 `.conf` 的 Kconfig 树。"""

	def __init__(self, conf_path, root_kconfig=ROOT_KCONFIG):
		self.conf_path = conf_path
		self.kconf = kconfiglib.Kconfig(root_kconfig, warn_to_stderr=False)
		self.kconf.load_config(conf_path)

	def sections(self):
		"""按菜单分组返回可编辑项。

		@return [{"title": str, "items": [item, ...]}, ...]
		        item: {"kind": "bool"|"choice", "name", "prompt", "help",
		               "value", "enabled", "levels": [...]}
		"""
		out = []
		current = {"title": "通用", "items": []}
		out.append(current)
		for node in self.kconf.node_iter():
			if _is_menu(node):
				if node.prompt:
					current = {"title": node.prompt[0], "items": []}
					out.append(current)
				continue
			if _is_comment(node):
				continue
			item = node.item
			if isinstance(item, kconfiglib.Choice):
				if not node.prompt:
					continue
				current["items"].append({
					"kind": "choice",
					"name": item.name or node.prompt[0],
					"prompt": node.prompt[0],
					"help": (node.help or item.help or "").strip(),
					"value": (item.selection.name if item.selection else ""),
					"enabled": _visible(node),
					"levels": [s.name for s in self.kconf.unique_defined_syms
			                   if getattr(s, "choice", None) == item],
				})
				continue
			if not isinstance(item, kconfiglib.Symbol) or not node.prompt:
				continue
			if item.choice is not None:
				continue      # 选择项由 choice 控件统一渲染
			current["items"].append({
				"kind": kconfiglib.TYPE_TO_STR.get(item.type, "?"),
				"name": item.name,
				"prompt": node.prompt[0],
				"help": (node.help or "").strip(),
				"value": item.str_value,
				"enabled": _visible(node),
				"symbol": item,
			})
		return [group for group in out if group["items"]]

	def set(self, name, value):
		"""按名字设置一个符号；bool 接受 True/False，其余按字符串写。"""
		symbol = self.kconf.syms.get(name)
		if symbol is None:
			raise KeyError(name)
		if isinstance(value, bool):
			symbol.set_value("y" if value else "n")
		else:
			symbol.set_value(str(value))
		# kconfiglib 14 在 set_value 内完成传播，没有单独的 evaluate()

	def values(self):
		"""当前全部可见符号的取值，用于生成前后对比。"""
		return {sym.name: sym.str_value for sym in self.kconf.unique_defined_syms
		        if sym.nodes and sym.nodes[0].prompt}

	def write_lines(self):
		"""按原文件顺序生成新的 `.conf` 文本（保留注释与空行）。"""
		current = {"CONFIG_" + sym.name: sym.str_value for sym in self.kconf.unique_defined_syms}
		with io.open(self.conf_path, encoding="utf-8") as stream:
			lines = stream.read().splitlines()

		out = []
		seen = set()
		for line in lines:
			matched = LINE_SET.match(line)
			if matched:
				name = matched.group(1)
				seen.add(name)
				out.append(_render(name, current))
				continue
			matched = LINE_UNSET.match(line)
			if matched:
				name = matched.group(1)
				seen.add(name)
				out.append(_render(name, current))
				continue
			out.append(line)

		extra = [name for name in current if name.startswith("CONFIG_")
		         and name not in seen and current[name] not in ("", "n")]
		if extra:
			out.append("")
			out.append("# 以下由配置工具追加")
			for name in extra:
				out.append(_render(name, current))
		return "\n".join(out) + "\n"

	def save(self):
		text = self.write_lines()
		with io.open(self.conf_path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
		return text


def _render(name, current):
	value = current.get(name, "")
	if value in ("", "n"):
		return "# %s is not set" % name
	return "%s=%s" % (name, value)


def summary(conf_path):
	"""无界面摘要：类型分布与取值统计，供 CLI 与自检使用。"""
	session = Session(conf_path)
	kinds = {}
	for group in session.sections():
		for item in group["items"]:
			kinds[item["kind"]] = kinds.get(item["kind"], 0) + 1
	return {
		"conf": conf_path,
		"symbols": len(session.kconf.unique_defined_syms),
		"kinds": kinds,
		"groups": [group["title"] for group in session.sections()],
	}


def _main(argv):
	import argparse
	parser = argparse.ArgumentParser(description="Kconfig 会话自检")
	from tools.common.project import project_dir
	parser.add_argument("--conf", default=os.path.join(project_dir(), "app", "app.conf"))
	parser.add_argument("--roundtrip", action="store_true",
	                    help="原样写回并与原文件逐字节比较")
	args = parser.parse_args(argv)

	info = summary(args.conf)
	print("conf: %s" % info["conf"])
	print("符号: %d  类型: %s" % (info["symbols"], info["kinds"]))
	print("分组: %s" % " / ".join(info["groups"]))
	if args.roundtrip:
		with io.open(args.conf, encoding="utf-8") as stream:
			before = stream.read()
		text = Session(args.conf).write_lines()
		print("round-trip: %s" % ("PASS" if text == before else "FAIL"))
		return 0 if text == before else 1
	return 0


if __name__ == "__main__":
	sys.exit(_main(sys.argv[1:]))
