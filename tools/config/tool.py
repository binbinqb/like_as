# -*- coding: utf-8 -*-
"""配置工具：一个窗口改完板级、通信与裁剪配置。

## 为什么重写

上游 `json.editor` 的思路是"schema 白名单 + 保存前比对字段树"，因为编辑器只认
schema 里的字段，schema 外的键会在保存时被静默丢掉。本工具换一个前提：

> **文档即模型。** 直接把 JSON 读成 Python 对象，在树上改，保存时序列化同一个
> 对象。不认识的字段从来没被过滤，所以"丢字段"在构造上不可能发生——守卫从
> "事后比对补救"变成"结构上不存在"。

## 界面的四个动作

| 动作 | 做什么 | 走哪个入口 |
|---|---|---|
| 保存 | 写回 JSON（LF、2 空格、末尾换行） | 本工具 |
| 生成 | JSON → C 入库产物 | `tools/config/config.py sync`（唯一入口） |
| 校验 | PDU 注册一致性 + 漂移判定 | `check-pdu`、`sync --check` |
| 查看 | 渲染只读面板 | `config_view.py` |

GUI 不复制任何生成或校验逻辑：它和命令行调的是同一批脚本，失败信息原样展示。

## 功能开关为什么是只读

"选哪些模块/特性"属于 **Kconfig** 平面（`autoconf.h`、`modules.env`），与这里的
板级/通信 JSON 是两回事。本页只展示当前选择，并给一个按钮打开 `menuconfig`，
不假装能在表格里改——那会造出第二个真源。

## 用法

	python tools/config/tool.py              # 打开窗口
	python tools/config/tool.py --self-test  # 无界面：六个 JSON 加载/序列化自检
	python tools/config/tool.py --screenshot build/tool.png   # 离屏截图（验证用）

@author binbina
"""

import argparse
import io
import json
import os
import subprocess
import sys

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.common.project import build_dir, config_dir, load, project_dir  # noqa: E402

ROOT = _ROOT
PYTHON = sys.executable
CONFIG_PY = os.path.join(ROOT, "tools", "config", "config.py")
VIEW_PY = os.path.join(ROOT, "tools", "config", "config_view.py")
KCONFIG_PY = os.path.join(ROOT, "tools", "build", "kconfig_bridge.py")


def documents():
	"""六个可编辑的配置文档（顺序即侧栏顺序）。"""
	cfg = config_dir()
	return [
		("板级 Board", os.path.join(cfg, "Board", "Board.json"),
		 "引脚、逻辑 IO、RTE 端口、runnable 顺序"),
		("通信 Can", os.path.join(cfg, "Can", "Can.json"),
		 "邮箱表与 HTH 表；只影响 sync_can"),
		("通信 CanIf", os.path.join(cfg, "CanIf", "CanIf.json"),
		 "软件过滤与 TX 句柄；生成需要 OEM DBC"),
		("通信 PduR", os.path.join(cfg, "PduR", "PduR.json"),
		 "PDU 路由；生成需要 OEM DBC"),
		("通信 Com", os.path.join(cfg, "Com", "Com.json"),
		 "信号布局与周期；生成需要 OEM DBC"),
		("裁剪 Shell", os.path.join(project_dir(), "app", "config", "Shell", "Shell.json"),
		 "禁用哪些 shell 命令"),
	]


# ============================ [ 文档模型 ] ============================

class Document(object):
	"""一份 JSON：原文、对象、缩进。保存时写回同一个对象。"""

	def __init__(self, path):
		self.path = path
		with io.open(path, encoding="utf-8") as stream:
			self.data = json.load(stream)
		self.indent = self._detect_indent()
		self.dirty = False

	def _detect_indent(self):
		with io.open(self.path, encoding="utf-8") as stream:
			for line in stream.read().splitlines()[1:]:
				if line.strip():
					return max(1, len(line) - len(line.lstrip()))
		return 2

	def dump(self):
		return json.dumps(self.data, ensure_ascii=False, indent=self.indent) + "\n"

	def save(self):
		text = self.dump()
		with io.open(self.path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
		self.dirty = False
		return text


def field_paths(obj, prefix=""):
	"""字段路径集合，用于保存前提示"这次删掉了哪些字段"。"""
	out = set()
	if isinstance(obj, dict):
		for key, value in obj.items():
			path = "%s.%s" % (prefix, key)
			out.add(path)
			out |= field_paths(value, path)
	elif isinstance(obj, list):
		for value in obj:
			out |= field_paths(value, prefix + "[]")
	return out


def kind_of(value):
	if isinstance(value, bool):
		return "bool"
	if isinstance(value, dict):
		return "object"
	if isinstance(value, list):
		return "array"
	if isinstance(value, int):
		return "int"
	if isinstance(value, float):
		return "float"
	if value is None:
		return "null"
	return "str"


def coerce(text, kind):
	"""把界面输入转成目标类型；失败抛 ValueError。"""
	text = text.strip()
	if kind == "int":
		return int(text, 0)
	if kind == "float":
		return float(text)
	if kind == "bool":
		lower = text.lower()
		if lower in ("1", "true", "yes", "on"):
			return True
		if lower in ("0", "false", "no", "off"):
			return False
		raise ValueError("布尔值请填 true/false")
	if kind == "null":
		return None
	return text


# ============================ [ GUI ] ============================

def _qt():
	"""延迟导入：--self-test 不需要 Qt。"""
	from PySide6 import QtCore, QtGui, QtWidgets
	return QtCore, QtGui, QtWidgets


def build_gui():
	QtCore, QtGui, QtWidgets = _qt()
	Qt = QtCore.Qt

	class JsonTree(QtWidgets.QTreeWidget):
		"""按对象树直接编辑；每个节点记住自己的路径，改动写回同一个对象。"""

		COL_KEY, COL_VALUE, COL_KIND = range(3)

		def __init__(self, page):
			super().__init__()
			self.page = page
			self.setColumnCount(3)
			self.setHeaderLabels(["字段", "值", "类型"])
			self.setAlternatingRowColors(True)
			self.header().setSectionResizeMode(0, QtWidgets.QHeaderView.ResizeToContents)
			self.header().setSectionResizeMode(1, QtWidgets.QHeaderView.Stretch)
			self.header().setSectionResizeMode(2, QtWidgets.QHeaderView.ResizeToContents)
			self.itemChanged.connect(self._on_item_changed)
			self.setContextMenuPolicy(Qt.CustomContextMenu)
			self.customContextMenuRequested.connect(self._on_menu)
			self._building = False

		def rebuild(self):
			self._building = True
			self.clear()
			self._add(self.invisibleRootItem(), self.page.doc.data, ())
			self.expandToDepth(1)
			self._building = False

		def _add(self, parent, node, path):
			if isinstance(node, dict):
				entries = node.items()
			elif isinstance(node, list):
				entries = ((str(i), v) for i, v in enumerate(node))
			else:
				return
			for key, value in entries:
				child_path = path + (key,)
				item = QtWidgets.QTreeWidgetItem([key, "", kind_of(value)])
				item.setData(0, Qt.UserRole, child_path)
				parent.addChild(item)
				if isinstance(value, (dict, list)):
					item.setFlags(item.flags() & ~Qt.ItemIsEditable)
					self._add(item, value, child_path)
				else:
					item.setFlags(item.flags() | Qt.ItemIsEditable)
					item.setText(self.COL_VALUE, self._show(value))
			return

		@staticmethod
		def _show(value):
			if isinstance(value, bool):
				return "true" if value else "false"
			if value is None:
				return "null"
			return str(value)

		def _on_item_changed(self, item, column):
			if self._building or column != self.COL_VALUE:
				return
			path = item.data(0, Qt.UserRole)
			try:
				value = coerce(item.text(self.COL_VALUE), item.text(self.COL_KIND))
			except ValueError as error:
				QtWidgets.QMessageBox.warning(self, "类型不对", str(error))
				item.setText(self.COL_VALUE, self._show(self._lookup(path)))
				return
			self.page.set_value(path, value)

		def _lookup(self, path):
			node = self.page.doc.data
			for key in path:
				node = node[int(key)] if isinstance(node, list) else node[key]
			return node

		def _on_menu(self, pos):
			item = self.itemAt(pos)
			menu = QtWidgets.QMenu(self)
			add_child = menu.addAction("新增子项…")
			remove = menu.addAction("删除这一项")
			remove.setEnabled(item is not None)
			chosen = menu.exec(self.viewport().mapToGlobal(pos))
			if chosen is add_child:
				self._add_child(item)
			elif chosen is remove and item is not None:
				self._remove(item)

		def _add_child(self, item):
			path = item.data(0, Qt.UserRole) if item is not None else ()
			node = self._lookup(path) if path else self.page.doc.data
			if isinstance(node, list):
				key, kind = str(len(node)), "str"
			elif isinstance(node, dict):
				key, ok = QtWidgets.QInputDialog.getText(self, "新增字段", "字段名：")
				if not ok or not key:
					return
				kind, ok = QtWidgets.QInputDialog.getItem(
					self, "新增字段", "类型：",
					["str", "int", "float", "bool", "object", "array"], 0, False)
				if not ok:
					return
			else:
				QtWidgets.QMessageBox.information(self, "无法新增", "标量值上不能再加子项")
				return
			self.page.add_value(path, key, kind)

		def _remove(self, item):
			path = item.data(0, Qt.UserRole)
			if QtWidgets.QMessageBox.question(
					self, "删除", "确定删除 %s ？" % ".".join(path)) != QtWidgets.QMessageBox.Yes:
				return
			self.page.remove_value(path)

	class JsonPage(QtWidgets.QWidget):
		"""一个文件一页：树 + 保存/还原。"""

		def __init__(self, title, path, hint, on_change):
			super().__init__()
			self.path = path
			self.on_change = on_change
			self.doc = Document(path)
			# 原始字段路径快照：保存前用它提示"这次删掉了哪些字段"。
			self.doc_paths_cache = field_paths(self.doc.data)

			bar = QtWidgets.QHBoxLayout()
			label = QtWidgets.QLabel("<b>%s</b>　<span style='color:#888'>%s</span>" % (title, hint))
			label.setTextFormat(Qt.RichText)
			self.save_button = QtWidgets.QPushButton("保存这一份")
			self.reload_button = QtWidgets.QPushButton("放弃修改")
			self.save_button.clicked.connect(self.save)
			self.reload_button.clicked.connect(self.reload)
			bar.addWidget(label, 1)
			bar.addWidget(self.save_button)
			bar.addWidget(self.reload_button)

			self.tree = JsonTree(self)
			self.tree.rebuild()

			layout = QtWidgets.QVBoxLayout(self)
			layout.addLayout(bar)
			layout.addWidget(self.tree, 1)

		def _mark(self):
			self.save_button.setText("保存这一份 *" if self.doc.dirty else "保存这一份")
			self.on_change()

		def set_value(self, path, value):
			node = self.doc.data
			for key in path[:-1]:
				node = node[int(key)] if isinstance(node, list) else node[key]
			last = path[-1]
			if isinstance(node, list):
				node[int(last)] = value
			else:
				node[last] = value
			self.doc.dirty = True
			self._mark()

		def add_value(self, parent_path, key, kind):
			node = self.doc.data
			for part in parent_path:
				node = node[int(part)] if isinstance(node, list) else node[part]
			value = {"str": "", "int": 0, "float": 0.0, "bool": False,
			         "object": {}, "array": []}[kind]
			if isinstance(node, list):
				node.append(value)
			else:
				node[key] = value
			self.doc.dirty = True
			self.tree.rebuild()
			self._mark()

		def remove_value(self, path):
			node = self.doc.data
			for part in path[:-1]:
				node = node[int(part)] if isinstance(node, list) else node[part]
			if isinstance(node, list):
				del node[int(path[-1])]
			else:
				del node[path[-1]]
			self.doc.dirty = True
			self.tree.rebuild()
			self._mark()

		def save(self):
			removed = sorted(self.doc_paths() - field_paths(self.doc.data))
			if removed:
				answer = QtWidgets.QMessageBox.question(
					self, "确认删除字段",
					"这次会去掉 %d 个字段路径，例如：\n%s\n\n继续保存？" % (
						len(removed), "\n".join(removed[:6])))
				if answer != QtWidgets.QMessageBox.Yes:
					return False
			self.doc.save()
			self.doc_paths_cache = field_paths(self.doc.data)
			self._mark()
			return True

		def doc_paths(self):
			if not hasattr(self, "doc_paths_cache"):
				self.doc_paths_cache = field_paths(self.doc.data)
			return self.doc_paths_cache

		def reload(self):
			self.doc = Document(self.path)
			self.doc_paths_cache = field_paths(self.doc.data)
			self.tree.rebuild()
			self._mark()

	class FeaturesPage(QtWidgets.QWidget):
		"""Kconfig 平面：只读展示 + 打开 menuconfig。"""

		def __init__(self, log):
			super().__init__()
			self.log = log
			layout = QtWidgets.QVBoxLayout(self)
			layout.addWidget(QtWidgets.QLabel(
				"<b>功能开关</b>　<span style='color:#888'>Kconfig 平面：选哪些模块与特性；"
				"改这一层请用 menuconfig</span>"))
			self.text = QtWidgets.QPlainTextEdit()
			self.text.setReadOnly(True)
			self.text.setFont(QtGui.QFontDatabase.systemFont(QtGui.QFontDatabase.FixedFont))
			button = QtWidgets.QPushButton("打开 menuconfig（终端）")
			button.clicked.connect(self.open_menuconfig)
			layout.addWidget(self.text, 1)
			layout.addWidget(button)
			self.refresh()

		def refresh(self):
			rc, out = run([PYTHON, KCONFIG_PY, "list"])
			self.text.setPlainText(out if out else "（读不到当前配置：%d）" % rc)

		def open_menuconfig(self):
			subprocess.Popen([PYTHON, KCONFIG_PY, "menuconfig"], cwd=ROOT,
			                 creationflags=getattr(subprocess, "CREATE_NEW_CONSOLE", 0))
			self.log("已在新终端打开 menuconfig；退出后点“刷新状态”重新读取。")

	class MainWindow(QtWidgets.QMainWindow):
		def __init__(self):
			super().__init__()
			self.setWindowTitle("like_as 配置工具")
			self.resize(1180, 740)

			self.pages = []
			self.nav = QtWidgets.QListWidget()
			self.stack = QtWidgets.QStackedWidget()
			for title, path, hint in documents():
				if not os.path.isfile(path):
					continue
				page = JsonPage(title, path, hint, self._refresh_dirty)
				self.pages.append((title, page))
				self.nav.addItem(title)
				self.stack.addWidget(page)
			features = FeaturesPage(self.log)
			self.nav.addItem("功能开关")
			self.stack.addWidget(features)
			self.features = features
			self.nav.currentRowChanged.connect(self.stack.setCurrentIndex)
			self.nav.setCurrentRow(0)
			self.nav.setFixedWidth(190)

			self.log_view = QtWidgets.QPlainTextEdit()
			self.log_view.setReadOnly(True)
			self.log_view.setMaximumBlockCount(400)
			self.log_view.setFont(QtGui.QFontDatabase.systemFont(QtGui.QFontDatabase.FixedFont))

			splitter = QtWidgets.QSplitter(Qt.Vertical)
			body = QtWidgets.QSplitter(Qt.Horizontal)
			body.addWidget(self.nav)
			body.addWidget(self.stack)
			body.setStretchFactor(1, 1)
			splitter.addWidget(body)
			splitter.addWidget(self.log_view)
			splitter.setStretchFactor(0, 3)
			splitter.setStretchFactor(1, 1)
			self.setCentralWidget(splitter)

			toolbar = self.addToolBar("动作")
			toolbar.setToolButtonStyle(Qt.ToolButtonTextOnly)
			for text, slot in (("保存全部", self.save_all), ("生成", self.generate),
			                   ("校验", self.validate), ("查看", self.view),
			                   ("刷新状态", self.refresh_status)):
				action = QtGui.QAction(text, self)
				action.triggered.connect(slot)
				toolbar.addAction(action)

			self.status = self.statusBar()
			self.refresh_status()

		# ── 动作 ──
		def log(self, message):
			self.log_view.appendPlainText(message)
			self.status.showMessage(message.splitlines()[0][:120], 8000)

		def _refresh_dirty(self):
			dirty = [title for title, page in self.pages if page.doc.dirty]
			self.setWindowTitle("like_as 配置工具" + ("　* %s" % "、".join(dirty) if dirty else ""))

		def current_page(self):
			widget = self.stack.currentWidget()
			return widget if isinstance(widget, JsonPage) else None

		def save_all(self):
			saved = 0
			for title, page in self.pages:
				if page.doc.dirty and page.save():
					saved += 1
			self.log("已保存 %d 份配置" % saved if saved else "没有需要保存的改动")

		def generate(self):
			self._run_and_report("生成", [PYTHON, CONFIG_PY, "sync"])

		def validate(self):
			rc1, out1 = run([PYTHON, CONFIG_PY, "check-pdu"])
			rc2, out2 = run([PYTHON, CONFIG_PY, "sync", "--check"])
			self.log("== check-pdu ==\n" + out1)
			self.log("== sync --check ==\n" + out2)
			self.log("校验结果：check-pdu rc=%d，漂移 %s" % (rc1, "DRIFT" if rc2 else "无告警"))

		def view(self):
			rc, out = run([PYTHON, VIEW_PY])
			self.log(out or ("config_view 失败 rc=%d" % rc))
			html = os.path.join(ROOT, "build", "config_view.html")
			if os.path.isfile(html):
				import webbrowser
				webbrowser.open("file:///" + html.replace("\\", "/"))

		def _run_and_report(self, title, command):
			self.log("== %s ==\n+ %s" % (title, " ".join(command)))
			rc, out = run(command)
			self.log(out if out else "（无输出）rc=%d" % rc)

		def refresh_status(self):
			contract = load()
			images = "、".join(contract["images"])
			rc, out = run([PYTHON, CONFIG_PY, "sync", "--check"])
			drift = out.splitlines()[0] if out else "rc=%d" % rc
			self.status.showMessage("项目 %s（%s）｜镜像 %s｜漂移：%s" % (
				contract["name"], contract["platform"], images, drift))
			self.features.refresh()

	return MainWindow


def run(command):
	"""跑一条子进程命令，返回 (rc, 合并输出)。"""
	result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
	                        errors="replace")
	return result.returncode, ((result.stdout or "") + (result.stderr or "")).strip()


# ============================ [ 无界面自检 ] ============================

def self_test():
	"""六个文档：加载 → 序列化 → 再加载，字段与取值必须一致。"""
	failed = 0
	for title, path, _ in documents():
		if not os.path.isfile(path):
			print("SKIP %-12s 文件不存在：%s" % (title, path))
			continue
		doc = Document(path)
		before = field_paths(doc.data)
		again = json.loads(doc.dump())
		after = field_paths(again)
		same = before == after and again == doc.data
		print("%s %-12s %d 个字段路径" % ("PASS" if same else "FAIL", title, len(before)))
		failed += 0 if same else 1
	print("-- self-test: %s" % ("PASS" if failed == 0 else "%d 项失败" % failed))
	return 0 if failed == 0 else 1


def screenshot(path):
	"""离屏渲染一张截图，用于验证界面确实能起来。"""
	QtCore, QtGui, QtWidgets = _qt()
	app = QtWidgets.QApplication([])
	window = build_gui()()
	window.show()

	holder = {}

	def capture_and_quit():
		holder["pixmap"] = window.grab()
		app.quit()

	QtCore.QTimer.singleShot(600, capture_and_quit)
	app.exec()
	pixmap = holder.get("pixmap") or window.grab()
	os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
	pixmap.save(path)
	print("截图：%s（%d x %d）" % (path, pixmap.width(), pixmap.height()))
	return 0


def main():
	parser = argparse.ArgumentParser(description="like_as 配置工具")
	parser.add_argument("--self-test", action="store_true", help="无界面加载/序列化自检")
	parser.add_argument("--screenshot", metavar="PNG", help="离屏截图后退出")
	args = parser.parse_args()

	if args.self_test:
		return self_test()
	if args.screenshot:
		return screenshot(args.screenshot)

	QtCore, QtGui, QtWidgets = _qt()
	app = QtWidgets.QApplication(sys.argv)
	app.setApplicationName("like_as config")
	window = build_gui()()
	window.show()
	return app.exec()


if __name__ == "__main__":
	sys.exit(main())
