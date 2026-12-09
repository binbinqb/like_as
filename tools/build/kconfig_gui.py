# -*- coding: utf-8 -*-
"""功能开关 GUI：Kconfig 的图形前端，独立于系统配置工具。

## 定位

Kconfig 决定"编哪些模块、开哪些特性"，产物是 `autoconf.h` 与 `modules.env`，
属于**构建层**。板级/通信那些 JSON/YAML 属于系统配置层（`tools/config/`）。
两者不混在一个工具里，本文件只做前者。

## 写回只改值

kconfiglib 的 `write_config()` 会重排符号、丢掉注释，而工程的 `.conf` 里有说明
性注释。所以自己写回：逐行命中 `CONFIG_X=y` / `# CONFIG_X is not set` 才替换，
其余原样保留；新符号追加到末尾。

## 用法

	python tools/build/kconfig_gui.py            # 打开窗口
	python tools/build/kconfig_gui.py --self-test  # 无界面：空转写回逐字节一致
	python tools/build/kconfig_gui.py --screenshot build/kconfig_gui.png

@author binbina
"""

import argparse
import io
import os
import re
import sys

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

import kconfiglib  # noqa: E402

ROOT = _ROOT
BRIDGE = os.path.join(ROOT, "tools", "build", "kconfig_bridge.py")
KCONFIG_ROOT = os.path.join(ROOT, "Kconfig")

LINE_SET = re.compile(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$")
LINE_UNSET = re.compile(r"^#\s*(CONFIG_[A-Za-z0-9_]+) is not set\s*$")


# ============================ [ 模型 ] ============================

class Session(object):
	"""一棵已加载 `.conf` 的 Kconfig 树。"""

	def __init__(self, conf_path):
		self.conf_path = conf_path
		# `source` 的相对路径以 srctree 为基准；不设它会退回当前目录，
		# 从 tools/build 里启动就找不到 src/infras/Kconfig。
		os.environ["srctree"] = ROOT
		self.kconf = kconfiglib.Kconfig(KCONFIG_ROOT, warn_to_stderr=False)
		self.kconf.load_config(conf_path)

	def groups(self):
		"""按菜单分组：{"title": 菜单名, "items": [...]}。"""
		out = []
		current = {"title": "通用", "items": []}
		out.append(current)
		for node in self.kconf.node_iter():
			if node.item == kconfiglib.MENU:
				if node.prompt:
					current = {"title": node.prompt[0], "items": []}
					out.append(current)
				continue
			if node.item == kconfiglib.COMMENT:
				continue
			item = node.item
			if isinstance(item, kconfiglib.Choice) and node.prompt:
				current["items"].append({
					"kind": "choice", "name": item.name or node.prompt[0],
					"prompt": node.prompt[0], "help": (node.help or "").strip(),
					"value": item.selection.name if item.selection else "",
					"enabled": _visible(node),
					"levels": [s.name for s in self.kconf.unique_defined_syms
					           if getattr(s, "choice", None) == item],
				})
				continue
			if not isinstance(item, kconfiglib.Symbol) or not node.prompt or item.choice:
				continue
			current["items"].append({
				"kind": "bool", "name": item.name, "prompt": node.prompt[0],
				"help": (node.help or "").strip(), "value": item.str_value,
				"enabled": _visible(node),
			})
		return [group for group in out if group["items"]]

	def set(self, name, value):
		symbol = self.kconf.syms[name]
		symbol.set_value(("y" if value else "n") if isinstance(value, bool) else str(value))

	def write_lines(self):
		current = {"CONFIG_" + sym.name: sym.str_value
		           for sym in self.kconf.unique_defined_syms}
		with io.open(self.conf_path, encoding="utf-8") as stream:
			lines = stream.read().splitlines()
		out, seen = [], set()
		for line in lines:
			matched = LINE_SET.match(line) or LINE_UNSET.match(line)
			if matched:
				name = matched.group(1)
				seen.add(name)
				out.append(_render(name, current))
			else:
				out.append(line)
		extra = [n for n in current if n.startswith("CONFIG_") and n not in seen
		         and current[n] not in ("", "n")]
		if extra:
			out.append("")
			out.append("# 以下由 kconfig_gui 追加")
			out.extend(_render(n, current) for n in extra)
		return "\n".join(out) + "\n"

	def save(self):
		with io.open(self.conf_path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(self.write_lines())


def _visible(node):
	if node.dep is None:
		return True
	try:
		return bool(kconfiglib.expr_value(node.dep))
	except Exception:  # noqa: BLE001
		return True


def _render(name, current):
	value = current.get(name, "")
	return "# %s is not set" % name if value in ("", "n") else "%s=%s" % (name, value)


# ============================ [ GUI ] ============================

QSS = """
* { font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif; font-size: 13px; }
QWidget { background: #f6f7f9; }
QLabel#title { font-size: 16px; font-weight: 600; color: #1f2933; }
QLabel#sub { color: #6b7280; }
QFrame#card { background: #ffffff; border: 1px solid #e2e5ea; border-radius: 10px; }
QCheckBox { padding: 3px 2px; }
QPushButton { padding: 6px 14px; border-radius: 6px; border: 1px solid #d3d8e0; background: #fff; }
QPushButton#primary { background: #2f6fed; border-color: #2f6fed; color: #fff; font-weight: 600; }
QComboBox { padding: 5px 8px; border: 1px solid #d3d8e0; border-radius: 6px; background: #fff; }
"""


def build_gui():
	from PySide6 import QtWidgets

	class Window(QtWidgets.QWidget):
		CONFS = [("App / AppB", "app/app.conf"), ("Boot", "boot/boot.conf")]

		def __init__(self):
			super().__init__()
			self.setWindowTitle("功能开关（Kconfig）")
			self.resize(760, 720)
			self.session = None
			self.rows = []

			title = QtWidgets.QLabel("功能开关")
			title.setObjectName("title")
			sub = QtWidgets.QLabel("决定编哪些模块、开哪些特性；写回工程 .conf，"
			                       "构建时生成 autoconf.h 与 modules.env。")
			sub.setObjectName("sub")

			self.selector = QtWidgets.QComboBox()
			for label, rel in self.CONFS:
				self.selector.addItem(label, rel)
			self.selector.currentIndexChanged.connect(self.reload)
			self.state = QtWidgets.QLabel("")
			self.state.setObjectName("sub")

			save = QtWidgets.QPushButton("保存")
			save.setObjectName("primary")
			save.clicked.connect(self.save)
			reload_button = QtWidgets.QPushButton("重载")
			reload_button.clicked.connect(self.reload)

			bar = QtWidgets.QHBoxLayout()
			bar.addWidget(QtWidgets.QLabel("配置："))
			bar.addWidget(self.selector)
			bar.addWidget(self.state, 1)
			bar.addWidget(reload_button)
			bar.addWidget(save)

			self.area = QtWidgets.QWidget()
			self.area_layout = QtWidgets.QVBoxLayout(self.area)
			scroll = QtWidgets.QScrollArea()
			scroll.setWidgetResizable(True)
			scroll.setWidget(self.area)
			scroll.setFrameShape(QtWidgets.QFrame.NoFrame)

			layout = QtWidgets.QVBoxLayout(self)
			layout.addWidget(title)
			layout.addWidget(sub)
			layout.addLayout(bar)
			layout.addWidget(scroll, 1)
			self.reload()

		def conf_path(self):
			from tools.common.project import project_dir
			return os.path.join(project_dir(), *self.selector.currentData().split("/"))

		def reload(self):
			self.session = Session(self.conf_path())
			self.rows = []
			while self.area_layout.count():
				item = self.area_layout.takeAt(0)
				if item.widget():
					item.widget().deleteLater()
			for group in self.session.groups():
				card = QtWidgets.QFrame()
				card.setObjectName("card")
				box = QtWidgets.QVBoxLayout(card)
				head = QtWidgets.QLabel(group["title"])
				head.setObjectName("title")
				box.addWidget(head)
				for entry in group["items"]:
					box.addWidget(self._row(entry))
				self.area_layout.addWidget(card)
			self.area_layout.addStretch(1)
			self._update_state()

		def _row(self, entry):
			if entry["kind"] == "choice":
				combo = QtWidgets.QComboBox()
				combo.addItems(entry["levels"])
				if entry["value"]:
					combo.setCurrentText(entry["value"])
				combo.setEnabled(False)
				self.rows.append(("choice", entry["name"], combo))
				row = QtWidgets.QWidget()
				line = QtWidgets.QHBoxLayout(row)
				line.addWidget(QtWidgets.QLabel(entry["prompt"]), 1)
				line.addWidget(combo)
				return row
			check = QtWidgets.QCheckBox(entry["prompt"])
			check.setChecked(entry["value"] == "y")
			check.setEnabled(entry["enabled"])
			check.setToolTip(entry["help"] or "")
			if not entry["enabled"]:
				check.setText(entry["prompt"] + "（依赖未满足）")
			check.stateChanged.connect(self._update_state)
			self.rows.append(("bool", entry["name"], check))
			return check

		def dirty(self):
			for kind, name, widget in self.rows:
				if kind != "bool":
					continue
				if self.session.kconf.syms[name].str_value != ("y" if widget.isChecked() else "n"):
					return True
			return False

		def _update_state(self, *args):
			self.state.setText("有未保存改动" if self.dirty() else "已同步")

		def save(self):
			changed = []
			for kind, name, widget in self.rows:
				if kind != "bool":
					continue
				want = "y" if widget.isChecked() else "n"
				if self.session.kconf.syms[name].str_value != want:
					self.session.set(name, widget.isChecked())
					changed.append(name)
			if not changed:
				self.state.setText("没有改动")
				return
			self.session.save()
			self.state.setText("已写入 %d 项：%s" % (len(changed), "、".join(changed[:4])))

	return Window


def self_test():
	"""空转写回必须与原文件逐字节一致。"""
	failed = 0
	for rel in ("project/cvm0146_evb/app/app.conf", "project/cvm0146_evb/boot/boot.conf"):
		path = os.path.join(ROOT, *rel.split("/"))
		if not os.path.isfile(path):
			print("SKIP", rel)
			continue
		with io.open(path, encoding="utf-8") as stream:
			before = stream.read()
		after = Session(path).write_lines()
		ok = before == after
		print("%s %-40s %d 行" % ("PASS" if ok else "FAIL", rel, len(before.splitlines())))
		failed += 0 if ok else 1
	print("-- self-test: %s" % ("PASS" if failed == 0 else "%d 项失败" % failed))
	return 0 if failed == 0 else 1


def screenshot(path):
	from PySide6 import QtCore, QtWidgets
	app = QtWidgets.QApplication([])
	app.setStyleSheet(QSS)
	window = build_gui()()
	window.show()
	holder = {}

	def capture():
		holder["pixmap"] = window.grab()
		app.quit()

	QtCore.QTimer.singleShot(700, capture)
	app.exec()
	os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
	(holder.get("pixmap") or window.grab()).save(path)
	print("截图：%s" % path)
	return 0


def main():
	parser = argparse.ArgumentParser(description="功能开关 GUI（Kconfig）")
	parser.add_argument("--self-test", action="store_true")
	parser.add_argument("--screenshot", metavar="PNG")
	args = parser.parse_args()
	if args.self_test:
		return self_test()
	if args.screenshot:
		return screenshot(args.screenshot)
	from PySide6 import QtWidgets
	app = QtWidgets.QApplication(sys.argv)
	app.setStyleSheet(QSS)
	window = build_gui()()
	window.show()
	return app.exec()


if __name__ == "__main__":
	sys.exit(main())
