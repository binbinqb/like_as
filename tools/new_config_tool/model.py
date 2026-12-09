# -*- coding: utf-8 -*-
"""新配置工具：配置数据模型（CAN 层）。

原则：
- 只描述数据与约束，不描述 C 代码形态；渲染在 render_*.py。
- 输入是 YAML（人写、可注释）；旧 JSON 只用于一次性迁移。
- 所有跨字段约束在这里校验，生成器不做"猜"。
"""

import re

import yaml

# 标准帧掩码在硬件 ID 字里的起始位（FlexCAN 把 11 位 ID 存到 bit28..18，
# SDK 只对 ID 移位，掩码必须自己移；少这一步会让邮箱变成全收）
STD_ID_SHIFT = 18
MB_MAX_INDEX = 63

# 必填哨兵：与"缺省值为 None"区分开，避免可选字段被当成必填
_REQUIRED = object()


class ModelError(Exception):
	"""配置数据不合法。"""


class Mailbox(object):
	def __init__(self, raw, channel, line):
		self.channel = channel
		self.line = line
		self.mb = _int(raw, "mb", line)
		self.name = _str(raw, "name", line)
		self.can_id = _int(raw, "id", line)
		self.ext = _bool(raw, "ext", line, default=False)
		self.dir = _str(raw, "dir", line).upper()
		self.mask = _int(raw, "mask", line, default=0xFFFFFFFF)
		self.len = _int(raw, "len", line, default=1)
		self.dlc = _int(raw, "dlc", line, default=8)
		self.int_enable = _bool(raw, "int", line, default=True)
		self.hth = _int(raw, "hth", line, default=None)
		self.note = raw.get("note")
		self.can_if_macro = raw.get("canIfMacro")
		self.tx_confirm = raw.get("txConfirm")
		self.pf = _int(raw, "pf", line, default=None)

	@property
	def is_tx(self):
		return self.dir == "TX"

	def hw_mask(self):
		"""YAML 里写 DBC 语义掩码；这里转成硬件布局。

		TX 邮箱不参与接收过滤，硬件掩码恒为 0；RX 标准帧要左移 18 位对齐 ID 域。
		"""
		if self.is_tx or 0 == self.mask:
			return 0
		if self.ext:
			return self.mask
		return (self.mask & 0x7FF) << STD_ID_SHIFT


class Channel(object):
	def __init__(self, raw, line):
		self.line = line
		self.index = _int(raw, "index", line)
		self.mailboxes = []
		for position, entry in enumerate(raw.get("mailboxes") or []):
			self.mailboxes.append(Mailbox(entry, self.index, "%d/%d" % (line, position)))


class CanModel(object):
	def __init__(self, channels, source=""):
		self.channels = channels
		self.source = source

	# ── 校验 ──
	def validate(self, hoh_num):
		seen = set()
		hth_owner = {}
		for channel in self.channels:
			mailboxes = set()
			for box in channel.mailboxes:
				where = "%s.channels[%d].mailboxes[%s]" % (self.source, channel.index, box.line)
				if box.mb < 0 or box.mb > MB_MAX_INDEX:
					raise ModelError("%s: mb=%d 超出 0..%d" % (where, box.mb, MB_MAX_INDEX))
				if box.mb in mailboxes:
					raise ModelError("%s: mb=%d 重复" % (where, box.mb))
				mailboxes.add(box.mb)

				if box.ext:
					if box.can_id < 0 or box.can_id > 0x1FFFFFFF:
						raise ModelError("%s: 扩展帧 ID 0x%X 越界" % (where, box.can_id))
				elif box.can_id < 0 or box.can_id > 0x7FF:
					raise ModelError("%s: 标准帧 ID 0x%X > 0x7FF" % (where, box.can_id))

				if box.dir not in ("TX", "RX"):
					raise ModelError("%s: dir 只能是 TX/RX，实际 %r" % (where, box.dir))
				if box.is_tx:
					if box.hth is None:
						raise ModelError("%s: TX 邮箱缺少 hth" % where)
					if box.mask != 0xFFFFFFFF and box.mask != 0:
						raise ModelError("%s: TX 掩码必须为 0" % where)
					if box.hth in hth_owner:
						raise ModelError("%s: hth=%d 重复" % (where, box.hth))
					if box.hth < 0 or box.hth >= hoh_num:
						raise ModelError("%s: hth=%d 超出 0..%d" % (where, box.hth, hoh_num - 1))
					hth_owner[box.hth] = box
					if not box.can_if_macro:
						raise ModelError("%s: TX 缺少 canIfMacro（txPduId 的唯一来源）" % where)
				else:
					if box.hth is not None:
						raise ModelError("%s: RX 邮箱不该有 hth" % where)

		missing = sorted(set(range(hoh_num)) - set(hth_owner))
		if missing:
			raise ModelError("%s: HTH 编号不连续，缺少 %s" % (self.source, missing))

	# ── 派生 ──
	def hth_table(self):
		"""按 hth 编号展开成硬件发送对象表（下标即 Hth）。"""
		rows = [None] * len([1 for ch in self.channels for b in ch.mailboxes if b.is_tx])
		for channel in self.channels:
			for box in channel.mailboxes:
				if box.is_tx:
					rows[box.hth] = (channel.index, box.mb, box.can_id, box.dlc)
		return rows


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict) or "channels" not in raw:
		raise ModelError("%s: 缺少 channels" % path)
	channels = [Channel(item, i) for i, item in enumerate(raw["channels"] or [])]
	return CanModel(channels, source=path)


def load_legacy_json(path):
	"""一次性迁移：从旧的 Can.json 读成模型。"""
	import json

	with open(path, encoding="utf-8") as stream:
		raw = json.load(stream)
	return CanModel([Channel(item, i) for i, item in enumerate(raw["channels"])],
	                source=path)


def to_yaml(model):
	"""模型 → YAML 文本（保留注释与字段顺序）。"""
	lines = [
		"# CAN 控制器与邮箱配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 Can_Cfg.c；不要手改生成物。",
		"# 字段说明：",
		"#   mb          邮箱号（0..63，允许空洞）",
		"#   name        语义名，只用于生成注释与交叉校验",
		"#   id          归一化报文 ID（扩展帧直接写 29 位，不带 0x80000000）",
		"#   ext         true=29 位扩展帧；不能用 id>0x7FF 推断",
		"#   dir         TX / RX",
		"#   mask        RX 的独立掩码（DBC 语义值，11/29 位）；TX 不写",
		"#   hth         TX 的硬件发送对象编号（CanIf_Cfg.c 的 hoh 引用它，不能重排）",
		"#   len/dlc     邮箱深度 / 数据长度，默认 1 / 8",
		"#   int         邮箱中断；TX 必须为 true（发送完成是 CAN_BUSY 的唯一释放点）",
		"#   canIfMacro  TX 的 CanIf PDU 宏名（txPduId 的唯一来源）",
		"#   txConfirm   TX 的发送完成回调（项目决策）",
		"#   pf          仅 CAN1 RX 段邮箱：段对应的 PF",
		"#   note        可选，生成到 C 条目上方",
		"channels:",
	]
	for channel in model.channels:
		lines.append("  - index: %d" % channel.index)
		lines.append("    mailboxes:")
		for box in channel.mailboxes:
			lines.append("      - mb: %d" % box.mb)
			lines.append("        name: %s" % box.name)
			lines.append("        id: 0x%X" % box.can_id)
			lines.append("        ext: %s" % ("true" if box.ext else "false"))
			lines.append("        dir: %s" % box.dir)
			if not box.is_tx:
				lines.append("        mask: 0x%X" % box.mask)
			if box.is_tx:
				lines.append("        hth: %d" % box.hth)
			if box.len != 1:
				lines.append("        len: %d" % box.len)
			if box.dlc != 8:
				lines.append("        dlc: %d" % box.dlc)
			if not box.int_enable:
				lines.append("        int: false")
			if box.pf is not None:
				lines.append("        pf: 0x%X" % box.pf)
			if box.can_if_macro:
				lines.append("        canIfMacro: %s" % box.can_if_macro)
			if box.tx_confirm:
				lines.append("        txConfirm: %s" % box.tx_confirm)
			if box.note:
				lines.append("        note: %s" % _yaml_scalar(box.note))
	return "\n".join(lines) + "\n"


def _yaml_scalar(text):
	# 注释里有中文与标点，统一用双引号转义，避免 YAML 解析歧义
	escaped = text.replace("\\", "\\\\").replace('"', '\\"')
	return '"%s"' % escaped


# ── 基础类型检查 ──

def _int(raw, key, line, default=0):
	if key not in raw or raw[key] is None:
		if default is _REQUIRED:
			raise ModelError("%s: 缺少字段 %s" % (line, key))
		return default
	value = raw[key]
	if isinstance(value, bool):
		raise ModelError("%s: 字段 %s 应为整数，实际是布尔" % (line, key))
	if isinstance(value, int):
		return value
	if isinstance(value, str):
		try:
			return int(value, 0)
		except ValueError:
			raise ModelError("%s: 字段 %s 无法解析为整数：%r" % (line, key, value))
	raise ModelError("%s: 字段 %s 类型不支持：%r" % (line, key, value))


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise ModelError("%s: 缺少字符串字段 %s" % (line, key))
	return raw[key]


def _bool(raw, key, line, default=False):
	if key not in raw:
		return default
	value = raw[key]
	if not isinstance(value, bool):
		raise ModelError("%s: 字段 %s 应为布尔" % (line, key))
	return value
