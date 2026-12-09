# -*- coding: utf-8 -*-
"""配置工具：一个窗口改完板级、通信与裁剪配置。

## 设计前提：文档即模型

把 JSON 读成 Python 对象，在树上改，保存时序列化同一个对象。不认识的字段从来
没被过滤，所以"丢字段"在构造上不可能发生——比"schema 白名单 + 保存前比对"
少一层维护，也少一类故障。

## 界面按使用顺序排，而不是按文件平铺

概览（我在哪、有哪些文件、哪些能生成）→ 选中一份（字段树）→ 选中一个字段
（详情表单按类型给控件）。搜索框直接过滤字段树，找 `LedRunMode` 这种名字比翻树快。

功能开关单独成页，**只读展示 + 打开 menuconfig**：Kconfig 与 JSON 是两个平面，
表格里再改一份就是第二个真源。

## 用法

	python tools/config/tool.py              # 打开窗口
	python tools/config/tool.py --self-test  # 无界面：六份文档加载/序列化自检
	python tools/config/tool.py --screenshot build/tool.png --page 1   # 离屏截图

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
from tools.config import kconfig_model  # noqa: E402

ROOT = _ROOT
PYTHON = sys.executable
CONFIG_PY = os.path.join(ROOT, "tools", "config", "config.py")
VIEW_PY = os.path.join(ROOT, "tools", "config", "config_view.py")
KCONFIG_PY = os.path.join(ROOT, "tools", "build", "kconfig_bridge.py")
DBC_DIR = os.path.join(config_dir(), "dbc")


# ============================ [ 文档 ] ============================

def documents():
	"""六个可编辑的配置文档，顺序即侧栏顺序。"""
	cfg = config_dir()
	return [
		("板级 Board", os.path.join(cfg, "board.yaml"),
		 "引脚、逻辑 IO、RTE 端口、runnable 顺序", False),
		("通信 Can", os.path.join(cfg, "Can", "Can.json"),
		 "邮箱表与 HTH 表", False),
		("通信 CanIf", os.path.join(cfg, "CanIf", "CanIf.json"),
		 "软件过滤与 TX 句柄", True),
		("通信 PduR", os.path.join(cfg, "PduR", "PduR.json"),
		 "PDU 路由", True),
		("通信 Com", os.path.join(cfg, "Com", "Com.json"),
		 "信号布局与周期", True),
		("裁剪 Shell", os.path.join(project_dir(), "app", "config", "Shell", "Shell.json"),
		 "禁用哪些 shell 命令", False),
	]


def has_dbc():
	"""生成是否具备外部输入（客户 DBC 不入库）。"""
	return any(os.path.isfile(os.path.join(DBC_DIR, name))
	           for name in ("can0.dbc", "can1.dbc"))


class Document(object):
	"""一份 JSON：对象、原缩进、脏标记。写回时序列化同一个对象。"""

	def __init__(self, path):
		self.path = path
		self.is_yaml = path.lower().endswith((".yaml", ".yml"))
		if self.is_yaml:
			from ruamel.yaml import YAML
			self._yaml = YAML(typ="rt")
			self._yaml.preserve_quotes = True
			with io.open(path, encoding="utf-8") as stream:
				self.data = self._yaml.load(stream)
		else:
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
		if self.is_yaml:
			import io as _io
			buffer = _io.StringIO()
			self._yaml.dump(self.data, buffer)
			return buffer.getvalue()
		return json.dumps(self.data, ensure_ascii=False, indent=self.indent) + "\n"

	def save(self):
		with io.open(self.path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(self.dump())
		self.dirty = False


def field_paths(obj, prefix=""):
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
		raise ValueError("布尔值请填 true / false")
	if kind == "null":
		return None
	return text


# ============================ [ 样式 ] ============================

QSS = """
* { font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif; font-size: 13px; }
QMainWindow, QWidget#page { background: #f6f7f9; }
QWidget#header { background: #ffffff; border-bottom: 1px solid #e2e5ea; }
QLabel#title { font-size: 16px; font-weight: 600; color: #1f2933; }
QLabel#subtitle { color: #6b7280; }
QLabel#badge { padding: 2px 8px; border-radius: 9px; background: #eef1f5; color: #4b5563; }
QLabel#badge-ok { padding: 2px 8px; border-radius: 9px; background: #e7f5ec; color: #1f7a44; }
QLabel#badge-warn { padding: 2px 8px; border-radius: 9px; background: #fdf1e0; color: #9a5b00; }
QLabel#badge-dirty { padding: 2px 8px; border-radius: 9px; background: #e8f0fe; color: #1f4fd0; }
QPushButton { padding: 6px 14px; border-radius: 6px; border: 1px solid #d3d8e0; background: #ffffff; }
QPushButton:hover { border-color: #b8c0cc; }
QPushButton#primary { background: #2f6fed; border-color: #2f6fed; color: #ffffff; font-weight: 600; }
QPushButton#primary:hover { background: #2563d6; }
QListWidget { background: #ffffff; border: 1px solid #e2e5ea; border-radius: 8px; padding: 6px; }
QListWidget::item { padding: 9px 10px; border-radius: 6px; }
QListWidget::item:selected { background: #e8f0fe; color: #1f4fd0; }
QTreeWidget { background: #ffffff; border: 1px solid #e2e5ea; border-radius: 8px; }
QTreeWidget::item { padding: 3px 0; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox { padding: 5px 8px; border: 1px solid #d3d8e0; border-radius: 6px; background: #ffffff; }
QPlainTextEdit { background: #0f1115; color: #d6dae0; border: 1px solid #1f232a; border-radius: 8px; }
QFrame#card { background: #ffffff; border: 1px solid #e2e5ea; border-radius: 10px; }
QFrame#panel { background: #ffffff; border: 1px solid #e2e5ea; border-radius: 10px; }
QStatusBar { background: #ffffff; border-top: 1px solid #e2e5ea; color: #4b5563; }
"""


# ============================ [ GUI ] ============================

def build_gui():
	from PySide6 import QtCore, QtGui, QtWidgets

	Qt = QtCore.Qt

	# ── 字段树 ──────────────────────────────────────────────────────
	class FieldTree(QtWidgets.QTreeWidget):
		def __init__(self, page):
			super().__init__()
			self.page = page
			self.setColumnCount(2)
			self.setHeaderLabels(["字段", "值"])
			self.header().setSectionResizeMode(0, QtWidgets.QHeaderView.ResizeToContents)
			self.header().setSectionResizeMode(1, QtWidgets.QHeaderView.Stretch)
			self.setAlternatingRowColors(True)
			self.setUniformRowHeights(True)
			self.setContextMenuPolicy(Qt.CustomContextMenu)
			self.customContextMenuRequested.connect(self._menu)
			self.currentItemChanged.connect(self._selected)

		def rebuild(self, keep=None):
			self.clear()
			self._add(self.invisibleRootItem(), self.page.doc.data, ())
			self.expandToDepth(1)
			if keep:
				found = self._find(keep)
				if found is not None:
					self.setCurrentItem(found)

		def _add(self, parent, node, path):
			if isinstance(node, dict):
				entries = [(k, v) for k, v in node.items()]
			elif isinstance(node, list):
				entries = [(str(i), v) for i, v in enumerate(node)]
			else:
				return
			for key, value in entries:
				child = path + (key,)
				item = QtWidgets.QTreeWidgetItem([key, self._show(value)])
				item.setData(0, Qt.UserRole, child)
				item.setForeground(1, QtGui.QBrush(QtGui.QColor("#6b7280")))
				parent.addChild(item)
				if isinstance(value, (dict, list)):
					self._add(item, value, child)
			return

		@staticmethod
		def _show(value):
			if isinstance(value, dict):
				return "{%d 项}" % len(value)
			if isinstance(value, list):
				return "[%d 项]" % len(value)
			if isinstance(value, bool):
				return "true" if value else "false"
			if value is None:
				return "null"
			return str(value)

		def _find(self, path):
			iterator = QtWidgets.QTreeWidgetItemIterator(self)
			while iterator.value():
				item = iterator.value()
				if item.data(0, Qt.UserRole) == path:
					return item
				iterator += 1
			return None

		def _selected(self, item, _previous):
			self.page.select(item.data(0, Qt.UserRole) if item else None)

		def _menu(self, pos):
			item = self.itemAt(pos)
			menu = QtWidgets.QMenu(self)
			add = menu.addAction("新增子项…")
			remove = menu.addAction("删除这一项")
			remove.setEnabled(item is not None)
			chosen = menu.exec(self.viewport().mapToGlobal(pos))
			if chosen is add:
				self.page.add_child(item.data(0, Qt.UserRole) if item else ())
			elif chosen is remove and item is not None:
				self.page.remove(item.data(0, Qt.UserRole))

		def filter(self, text):
			text = text.strip().lower()

			def walk(item):
				visible = text in item.text(0).lower() or text in item.text(1).lower()
				for i in range(item.childCount()):
					visible = walk(item.child(i)) or visible
				item.setHidden(bool(text) and not visible)
				return visible

			for i in range(self.topLevelItemCount()):
				walk(self.topLevelItem(i))

	# ── 详情面板 ───────────────────────────────────────────────────
	class Detail(QtWidgets.QFrame):
		def __init__(self, page):
			super().__init__()
			self.setObjectName("panel")
			self.page = page
			self.path_label = QtWidgets.QLabel("未选中字段")
			self.path_label.setObjectName("subtitle")
			self.path_label.setWordWrap(True)
			self.form = QtWidgets.QFormLayout()
			self.form.setLabelAlignment(Qt.AlignRight)
			self.hint = QtWidgets.QLabel("")
			self.hint.setWordWrap(True)
			self.hint.setObjectName("subtitle")
			self.editor = None

			layout = QtWidgets.QVBoxLayout(self)
			layout.addWidget(self.path_label)
			layout.addLayout(self.form)
			layout.addWidget(self.hint)
			layout.addStretch(1)

		def show_path(self, path):
			self._clear()
			if not path:
				self.path_label.setText("未选中字段")
				return
			value = self.page.get(path)
			self.path_label.setText("路径：%s" % "  ›  ".join(path))
			kind = kind_of(value)
			if kind in ("object", "array"):
				self.hint.setText({
					"object": "对象：%d 个子字段。新增/删除用左侧右键菜单。" % len(value),
					"array": "数组：%d 个元素。新增/删除用左侧右键菜单。" % len(value),
				}[kind])
				return
			if kind == "bool":
				widget = QtWidgets.QCheckBox("启用")
				widget.setChecked(bool(value))
				widget.toggled.connect(lambda checked: self.page.set_value(path, checked))
			else:
				widget = QtWidgets.QLineEdit(str(value))
				widget.editingFinished.connect(
					lambda: self._commit_text(widget, path, kind))
			self.form.addRow("值", widget)
			self.form.addRow("类型", QtWidgets.QLabel(kind))
			self.editor = widget

		def _commit_text(self, widget, path, kind):
			try:
				self.page.set_value(path, coerce(widget.text(), kind))
			except ValueError as error:
				QtWidgets.QMessageBox.warning(self, "类型不对", str(error))
				widget.setText(str(self.page.get(path)))

		def _clear(self):
			while self.form.rowCount():
				self.form.removeRow(0)
			self.hint.setText("")
			self.editor = None

	# ── 单个文档页 ─────────────────────────────────────────────────
	class JsonPage(QtWidgets.QWidget):
		def __init__(self, title, path, hint, needs_dbc, on_change):
			super().__init__()
			self.setObjectName("page")
			self.title = title
			self.path = path
			self.needs_dbc = needs_dbc
			self.on_change = on_change
			self.doc = Document(path)
			self.original_paths = field_paths(self.doc.data)

			self.badge = QtWidgets.QLabel("")
			self.badge.setObjectName("badge")
			head = QtWidgets.QHBoxLayout()
			name = QtWidgets.QLabel(title)
			name.setObjectName("title")
			sub = QtWidgets.QLabel(hint)
			sub.setObjectName("subtitle")
			head.addWidget(name)
			head.addWidget(sub, 1)
			head.addWidget(self.badge)

			self.search = QtWidgets.QLineEdit()
			self.search.setPlaceholderText("搜索字段名或值…")
			self.search.setClearButtonEnabled(True)

			self.tree = FieldTree(self)
			self.detail = Detail(self)

			split = QtWidgets.QSplitter(Qt.Horizontal)
			left = QtWidgets.QWidget()
			left_layout = QtWidgets.QVBoxLayout(left)
			left_layout.setContentsMargins(0, 0, 0, 0)
			left_layout.addWidget(self.search)
			left_layout.addWidget(self.tree, 1)
			split.addWidget(left)
			split.addWidget(self.detail)
			split.setStretchFactor(0, 3)
			split.setStretchFactor(1, 2)
			split.setSizes([700, 460])

			layout = QtWidgets.QVBoxLayout(self)
			layout.addLayout(head)
			layout.addWidget(split, 1)

			self.search.textChanged.connect(self.tree.filter)
			self.tree.rebuild()
			if self.tree.topLevelItemCount():
				self.tree.setCurrentItem(self.tree.topLevelItem(0))
			self._sync_badge()

		# 视图状态
		def _sync_badge(self):
			if self.doc.dirty:
				self.badge.setText("已修改")
				self.badge.setObjectName("badge-dirty")
			elif self.needs_dbc and not has_dbc():
				self.badge.setText("只能编辑（缺 DBC）")
				self.badge.setObjectName("badge-warn")
			else:
				self.badge.setText("干净")
				self.badge.setObjectName("badge-ok")
			self.badge.style().unpolish(self.badge)
			self.badge.style().polish(self.badge)
			self.on_change()

		# 模型操作
		def get(self, path):
			node = self.doc.data
			for key in path:
				node = node[int(key)] if isinstance(node, list) else node[key]
			return node

		def set_value(self, path, value):
			node = self.doc.data
			for key in path[:-1]:
				node = node[int(key)] if isinstance(node, list) else node[key]
			if isinstance(node, list):
				node[int(path[-1])] = value
			else:
				node[path[-1]] = value
			self.doc.dirty = True
			self.tree.rebuild(keep=path)
			self.detail.show_path(path)
			self._sync_badge()

		def select(self, path):
			self.detail.show_path(path)

		def add_child(self, parent_path):
			node = self.get(parent_path) if parent_path else self.doc.data
			blank = {"str": "", "int": 0, "float": 0.0, "bool": False,
			         "object": {}, "array": []}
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
				return
			if isinstance(node, list):
				node.append(blank[kind])
			else:
				node.setdefault(key, blank[kind])
			self.doc.dirty = True
			self.tree.rebuild(keep=parent_path)
			self._sync_badge()

		def remove(self, path):
			if QtWidgets.QMessageBox.question(
					self, "删除", "确定删除 %s ？" % ".".join(path)) != QtWidgets.QMessageBox.Yes:
				return
			node = self.doc.data
			for key in path[:-1]:
				node = node[int(key)] if isinstance(node, list) else node[key]
			if isinstance(node, list):
				del node[int(path[-1])]
			else:
				del node[path[-1]]
			self.doc.dirty = True
			self.tree.rebuild()
			self.detail.show_path(None)
			self._sync_badge()

		def save(self):
			removed = sorted(self.original_paths - field_paths(self.doc.data))
			if removed:
				answer = QtWidgets.QMessageBox.question(
					self, "确认删除字段",
					"这次会去掉 %d 个字段路径，例如：\n%s\n\n继续保存？" % (
						len(removed), "\n".join(removed[:6])))
				if answer != QtWidgets.QMessageBox.Yes:
					return False
			self.doc.save()
			self.original_paths = field_paths(self.doc.data)
			self._sync_badge()
			return True

		def reload(self):
			self.doc = Document(self.path)
			self.original_paths = field_paths(self.doc.data)
			self.tree.rebuild()
			self.detail.show_path(None)
			self._sync_badge()

	# ── 概览页 ─────────────────────────────────────────────────────
	class Overview(QtWidgets.QWidget):
		def __init__(self, window):
			super().__init__()
			self.setObjectName("page")
			self.window = window
			self.grid = QtWidgets.QGridLayout()
			self.grid.setSpacing(14)
			self.cards = []

			title = QtWidgets.QLabel("配置概览")
			title.setObjectName("title")
			layout = QtWidgets.QVBoxLayout(self)
			layout.addWidget(title)
			layout.addLayout(self.grid)
			layout.addStretch(1)

		def refresh(self, pages):
			for card, _ in self.cards:
				card.setParent(None)
			self.cards = []
			for index, (title, page) in enumerate(pages):
				card = QtWidgets.QFrame()
				card.setObjectName("card")
				card.setMinimumHeight(96)
				box = QtWidgets.QVBoxLayout(card)
				name = QtWidgets.QLabel(title)
				name.setObjectName("title")
				desc = QtWidgets.QLabel(page.path.replace(ROOT, ".").replace("\\", "/"))
				desc.setObjectName("subtitle")
				desc.setWordWrap(True)
				count = QtWidgets.QLabel("%d 个字段路径" % len(field_paths(page.doc.data)))
				count.setObjectName("subtitle")
				badge = QtWidgets.QLabel("已修改" if page.doc.dirty else "干净")
				badge.setObjectName("badge-dirty" if page.doc.dirty else "badge-ok")
				open_button = QtWidgets.QPushButton("打开")
				open_button.clicked.connect(lambda _=False, i=index: self.window.goto(i))
				row = QtWidgets.QHBoxLayout()
				row.addWidget(badge)
				row.addStretch(1)
				row.addWidget(open_button)
				box.addWidget(name)
				box.addWidget(desc)
				box.addWidget(count)
				box.addLayout(row)
				self.grid.addWidget(card, index // 3, index % 3)
				self.cards.append((card, page))

	# ── 功能开关页（Kconfig）────────────────────────────────────────
	class KconfigPage(QtWidgets.QWidget):
		"""把 Kconfig 树渲染成表单：勾选即改 `.conf`，再生成头文件。"""

		CONFS = [("App / AppB", "app/app.conf"), ("Boot", "boot/boot.conf")]

		def __init__(self, log):
			super().__init__()
			self.setObjectName("page")
			self.log = log
			self.session = None
			self.widgets = []

			title = QtWidgets.QLabel("功能开关")
			title.setObjectName("title")
			sub = QtWidgets.QLabel(
				"Kconfig 平面：选平台、功能与 BSW 模块。改动会写回工程的 .conf，"
				"再生成 autoconf.h 与 modules.env；构建时自动重新求值。")
			sub.setObjectName("subtitle")
			sub.setWordWrap(True)

			self.selector = QtWidgets.QComboBox()
			for label, rel in self.CONFS:
				self.selector.addItem(label, rel)
			self.selector.currentIndexChanged.connect(self.reload)

			self.badge = QtWidgets.QLabel("")
			self.badge.setObjectName("badge")
			self.apply_button = QtWidgets.QPushButton("应用并写入")
			self.apply_button.setObjectName("primary")
			self.apply_button.clicked.connect(self.apply)
			reload_button = QtWidgets.QPushButton("重新加载")
			reload_button.clicked.connect(self.reload)
			gen_button = QtWidgets.QPushButton("生成头文件")
			gen_button.clicked.connect(self.generate)

			bar = QtWidgets.QHBoxLayout()
			bar.addWidget(QtWidgets.QLabel("配置："))
			bar.addWidget(self.selector)
			bar.addWidget(self.badge)
			bar.addStretch(1)
			bar.addWidget(reload_button)
			bar.addWidget(gen_button)
			bar.addWidget(self.apply_button)

			self.body = QtWidgets.QWidget()
			self.body_layout = QtWidgets.QVBoxLayout(self.body)
			self.body_layout.setSpacing(12)
			scroll = QtWidgets.QScrollArea()
			scroll.setWidgetResizable(True)
			scroll.setWidget(self.body)
			scroll.setFrameShape(QtWidgets.QFrame.NoFrame)

			layout = QtWidgets.QVBoxLayout(self)
			layout.addWidget(title)
			layout.addWidget(sub)
			layout.addLayout(bar)
			layout.addWidget(scroll, 1)

			self.reload()

		# ── 数据 ──
		def conf_path(self):
			rel = self.selector.currentData()
			return os.path.join(project_dir(), *rel.split("/"))

		def reload(self):
			if self.session and self.dirty():
				answer = QtWidgets.QMessageBox.question(
					self, "放弃修改", "当前有未应用的改动，确定重新加载？")
				if answer != QtWidgets.QMessageBox.Yes:
					return
			self.session = kconfig_model.Session(self.conf_path())
			self._rebuild()

		def _rebuild(self):
			self.widgets = []
			while self.body_layout.count():
				item = self.body_layout.takeAt(0)
				widget = item.widget()
				if widget is not None:
					widget.deleteLater()

			for group in self.session.sections():
				box = QtWidgets.QFrame()
				box.setObjectName("card")
				box_layout = QtWidgets.QVBoxLayout(box)
				head = QtWidgets.QLabel(group["title"])
				head.setObjectName("title")
				box_layout.addWidget(head)
				for entry in group["items"]:
					box_layout.addWidget(self._row(entry))
				self.body_layout.addWidget(box)
			self.body_layout.addStretch(1)
			self._sync_badge()

		def _row(self, entry):
			if entry["kind"] == "choice":
				widget = QtWidgets.QComboBox()
				widget.addItems(entry["levels"])
				if entry["value"]:
					widget.setCurrentText(entry["value"])
				widget.setEnabled(False)     # 目前只有单一平台，先只读
				widget.setToolTip(entry["help"] or "")
				self.widgets.append(("choice", entry["name"], widget))
				row = QtWidgets.QWidget()
				line = QtWidgets.QHBoxLayout(row)
				line.setContentsMargins(4, 2, 4, 2)
				label = QtWidgets.QLabel(entry["prompt"])
				line.addWidget(label, 1)
				line.addWidget(widget)
				return row

			widget = QtWidgets.QCheckBox(entry["prompt"])
			widget.setChecked(entry["value"] == "y")
			widget.setToolTip(entry["help"] or "")
			widget.setEnabled(entry["enabled"])
			if not entry["enabled"]:
				widget.setText(entry["prompt"] + "（依赖未满足）")
			widget.stateChanged.connect(self._sync_badge)
			self.widgets.append(("bool", entry["name"], widget))
			return widget

		# ── 状态与动作 ──
		def dirty(self):
			if not self.session:
				return False
			for kind, name, widget in self.widgets:
				if kind != "bool":
					continue          # 选择项当前是只读的，不参与“未应用”判定
				expected = "y" if widget.isChecked() else "n"
				if self.session.kconf.syms[name].str_value != expected:
					return True
			return False

		def _sync_badge(self, *args):
			dirty = self.dirty()
			self.badge.setText("未应用" if dirty else "已同步")
			self.badge.setObjectName("badge-dirty" if dirty else "badge-ok")
			self.badge.style().unpolish(self.badge)
			self.badge.style().polish(self.badge)

		def apply(self):
			changed = []
			for kind, name, widget in self.widgets:
				if kind != "bool":
					continue
				want = "y" if widget.isChecked() else "n"
				have = self.session.kconf.syms[name].str_value
				if want != have:
					self.session.set(name, widget.isChecked())
					changed.append(name)
			if not changed:
				self.log("没有改动需要写入")
				self._sync_badge()
				return
			self.session.save()
			self.log("已写入 %s：%s" % (
				self.conf_path().replace(ROOT, "."), "、".join(changed)))
			self.generate()

		def refresh(self):
			"""外部（刷新状态时）重新读取当前 .conf。"""
			self.reload()

		def generate(self):
			out_dir = os.path.join(ROOT, "build", "kconfig_preview")
			rc, out = run([PYTHON, KCONFIG_PY, "generate",
			               "--config", self.conf_path(), "--output-dir", out_dir])
			self.log("== 生成头文件 ==\n" + (out or "rc=%d" % rc))
			if rc == 0:
				self.log("提示：构建时 CMake 会按各镜像重新求值，这里只做即时预览。")
			self._sync_badge()

	# ── 主窗口 ─────────────────────────────────────────────────────
	class MainWindow(QtWidgets.QMainWindow):
		def __init__(self):
			super().__init__()
			self.setWindowTitle("like_as 配置工具")
			self.resize(1240, 780)

			self._building = True
			self.pages = []
			self.nav = QtWidgets.QListWidget()
			self.stack = QtWidgets.QStackedWidget()

			self.overview = Overview(self)
			self.nav.addItem("概览")
			self.stack.addWidget(self.overview)

			for title, path, hint, needs_dbc in documents():
				if not os.path.isfile(path):
					continue
				page = JsonPage(title, path, hint, needs_dbc, self._refresh_dirty)
				self.pages.append((title, page))
				self.nav.addItem(title)
				self.stack.addWidget(page)

			self.features = KconfigPage(self.log)
			self.nav.addItem("功能开关")
			self.stack.addWidget(self.features)
			self.nav.setCurrentRow(0)
			self.nav.setFixedWidth(196)
			self.nav.currentRowChanged.connect(self.stack.setCurrentIndex)

			self.log_view = QtWidgets.QPlainTextEdit()
			self.log_view.setReadOnly(True)
			self.log_view.setMaximumBlockCount(400)
			self.log_view.setMinimumHeight(90)

			body = QtWidgets.QSplitter(Qt.Horizontal)
			body.addWidget(self.nav)
			body.addWidget(self.stack)
			body.setStretchFactor(1, 1)

			center = QtWidgets.QSplitter(Qt.Vertical)
			center.addWidget(body)
			center.addWidget(self.log_view)
			center.setStretchFactor(0, 4)
			center.setStretchFactor(1, 1)
			center.setSizes([600, 130])

			page = QtWidgets.QWidget()
			page.setObjectName("page")
			outer = QtWidgets.QVBoxLayout(page)
			outer.setContentsMargins(0, 0, 0, 0)
			outer.setSpacing(0)
			outer.addWidget(self._header())
			outer.addWidget(center, 1)
			self.setCentralWidget(page)

			self._building = False
			self.overview.refresh(self.pages)
			shortcut = QtGui.QShortcut(QtGui.QKeySequence("Ctrl+S"), self)
			shortcut.activated.connect(self.save_all)
			QtGui.QShortcut(QtGui.QKeySequence("F5"), self).activated.connect(self.refresh_status)
			self.refresh_status()

		def _header(self):
			header = QtWidgets.QWidget()
			header.setObjectName("header")
			row = QtWidgets.QHBoxLayout(header)
			row.setContentsMargins(18, 12, 18, 12)

			title = QtWidgets.QLabel("like_as 配置工具")
			title.setObjectName("title")
			self.subtitle = QtWidgets.QLabel("")
			self.subtitle.setObjectName("subtitle")
			left = QtWidgets.QVBoxLayout()
			left.addWidget(title)
			left.addWidget(self.subtitle)

			save = QtWidgets.QPushButton("保存全部")
			save.setObjectName("primary")
			save.clicked.connect(self.save_all)
			row.addLayout(left)
			row.addStretch(1)
			self.drift_badge = QtWidgets.QLabel("")
			self.drift_badge.setObjectName("badge")
			row.addWidget(self.drift_badge)
			row.addWidget(save)
			for text, slot in (("生成", self.generate), ("校验", self.validate),
			                   ("查看", self.view), ("刷新", self.refresh_status)):
				button = QtWidgets.QPushButton(text)
				button.clicked.connect(slot)
				row.addWidget(button)
			return header

		# 导航
		def goto(self, index):
			self.nav.setCurrentRow(index + 1)

		def current_page(self):
			widget = self.stack.currentWidget()
			return widget if isinstance(widget, JsonPage) else None

		# 动作
		def log(self, message):
			self.log_view.appendPlainText(message)
			self.statusBar().showMessage(message.splitlines()[0][:120], 8000)

		def _refresh_dirty(self):
			if getattr(self, "_building", False):
				return
			dirty = [title for title, page in self.pages if page.doc.dirty]
			self.setWindowTitle("like_as 配置工具" + ("　* %s" % "、".join(dirty) if dirty else ""))
			self.overview.refresh(self.pages)

		def save_all(self):
			saved = sum(1 for _, page in self.pages if page.doc.dirty and page.save())
			self.log("已保存 %d 份配置" % saved if saved else "没有需要保存的改动")

		def generate(self):
			self._run("生成", [PYTHON, CONFIG_PY, "sync"])

		def validate(self):
			rc1, out1 = run([PYTHON, CONFIG_PY, "check-pdu"])
			rc2, out2 = run([PYTHON, CONFIG_PY, "sync", "--check"])
			self.log("== check-pdu ==\n" + out1)
			self.log("== sync --check ==\n" + out2)
			self.log("校验结果：check-pdu rc=%d；漂移判定见上" % rc1 if rc2 == 0 else "校验结果：存在漂移")

		def view(self):
			rc, out = run([PYTHON, VIEW_PY])
			self.log(out or ("config_view 失败 rc=%d" % rc))
			html = os.path.join(ROOT, "build", "config_view.html")
			if os.path.isfile(html):
				import webbrowser
				webbrowser.open("file:///" + html.replace("\\", "/"))

		def _run(self, title, command):
			self.log("== %s ==\n+ %s" % (title, " ".join(command)))
			rc, out = run(command)
			self.log(out if out else "（无输出）rc=%d" % rc)

		def refresh_status(self):
			contract = load()
			rc, out = run([PYTHON, CONFIG_PY, "sync", "--check"])
			first = out.splitlines()[0] if out else "rc=%d" % rc
			if first.startswith("[OK]"):
				name, color = "漂移：一致", "badge-ok"
			elif first.startswith("[DRIFT]"):
				name, color = "漂移：DRIFT", "badge-warn"
			else:
				name, color = "漂移：无法判定", "badge"
			self.drift_badge.setText(name)
			self.drift_badge.setObjectName(color)
			self.drift_badge.style().unpolish(self.drift_badge)
			self.drift_badge.style().polish(self.drift_badge)
			images = "、".join(contract["images"])
			self.subtitle.setText("项目 %s · %s · 镜像 %s" % (
				contract["name"], contract["platform"], images))
			self.statusBar().showMessage("%s｜%s" % (first, "DBC " + ("在位" if has_dbc() else "缺失")))
			self.features.refresh()

	return MainWindow


def run(command):
	result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True,
	                        errors="replace")
	return result.returncode, ((result.stdout or "") + (result.stderr or "")).strip()


# ============================ [ 命令行 ] ============================

def self_test():
	failed = 0
	for title, path, _, _ in documents():
		if not os.path.isfile(path):
			print("SKIP %-12s 文件不存在" % title)
			continue
		doc = Document(path)
		before = field_paths(doc.data)
		text = doc.dump()
		if doc.is_yaml:
			import yaml
			again = yaml.safe_load(text)
		else:
			again = json.loads(text)
		same = before == field_paths(again) and again == doc.data and doc.dump() == doc.dump()
		print("%s %-12s %d 个字段路径" % ("PASS" if same else "FAIL", title, len(before)))
		failed += 0 if same else 1
	print("-- self-test: %s" % ("PASS" if failed == 0 else "%d 项失败" % failed))
	return 0 if failed == 0 else 1


def screenshot(path, page_index=0):
	from PySide6 import QtCore, QtWidgets
	app = QtWidgets.QApplication([])
	app.setStyleSheet(QSS)
	window = build_gui()()
	window.show()
	if page_index:
		window.nav.setCurrentRow(page_index)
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
	parser = argparse.ArgumentParser(description="like_as 配置工具")
	parser.add_argument("--self-test", action="store_true")
	parser.add_argument("--screenshot", metavar="PNG")
	parser.add_argument("--page", type=int, default=0, help="截图时切到的侧栏序号")
	args = parser.parse_args()

	if args.self_test:
		return self_test()
	if args.screenshot:
		return screenshot(args.screenshot, args.page)

	from PySide6 import QtWidgets
	app = QtWidgets.QApplication(sys.argv)
	app.setStyleSheet(QSS)
	window = build_gui()()
	window.show()
	return app.exec()


if __name__ == "__main__":
	sys.exit(main())
