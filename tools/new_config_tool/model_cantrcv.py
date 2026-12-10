# -*- coding: utf-8 -*-
"""新配置工具：CanTrcv 层数据模型（收发器 STB 引脚与电平）。

数据量很小，但独立成层：
- CanTrcv 只认"哪个 Dio 通道是 STB、正常态是什么电平"，不认波特率/邮箱；
- 与 Can 层的交叉断言：收发器通道数必须等于 Can 通道数；
- 与 Dio 层的交叉断言：STB 宏必须真的定义在 `Dio_Cfg.h` 里（防拼写错误）。
"""

import re

import yaml

from tools.new_config_tool import model as can_model

NUM_MACRO = "CANTRCV_CFG_NUM_CHANNELS"


class TrcvError(Exception):
	pass


class TrcvChannel(object):
	def __init__(self, raw, line):
		self.controller = _int(raw, "controller", line)
		self.stb_pin = _str(raw, "stbPin", line)
		self.normal_level = _str(raw, "normalLevel", line)


class TrcvModel(object):
	def __init__(self, channels, source=""):
		self.channels = channels
		self.source = source

	def validate(self, can_yaml_path, dio_cfg_path):
		expected = list(range(len(self.channels)))
		actual = sorted(channel.controller for channel in self.channels)
		if actual != expected:
			raise TrcvError("收发器通道号必须连续 0..N-1，实际 %s" % actual)

		for channel in self.channels:
			if channel.normal_level not in ("STD_LOW", "STD_HIGH"):
				raise TrcvError("通道 %d：normalLevel 只能是 STD_LOW/STD_HIGH，实际 %r"
				                % (channel.controller, channel.normal_level))
			if not re.match(r"^DIO_CHANNEL_\w+$", channel.stb_pin):
				raise TrcvError("通道 %d：stbPin 必须写 Dio 宏，实际 %r"
				                % (channel.controller, channel.stb_pin))

		with open(dio_cfg_path, encoding="utf-8") as stream:
			dio_cfg = stream.read()
		for channel in self.channels:
			if not re.search(r"#define\s+%s\b" % channel.stb_pin, dio_cfg):
				raise TrcvError("通道 %d：%s 在 Dio_Cfg.h 里没有定义"
				                % (channel.controller, channel.stb_pin))

		can = can_model.load(can_yaml_path)
		if len(can.channels) != len(self.channels):
			raise TrcvError("收发器通道数 %d 与 Can 通道数 %d 不一致"
			                % (len(self.channels), len(can.channels)))


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict) or "channels" not in raw:
		raise TrcvError("%s: 缺少 channels" % path)
	channels = [TrcvChannel(item, i) for i, item in enumerate(raw["channels"] or [])]
	return TrcvModel(channels, source=path)


def to_yaml(model):
	lines = [
		"# CanTrcv 层配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 CanTrcv_Cfg.c/h；不要手改生成物。",
		"# 字段：",
		"#   controller   与 Can 通道一一对应（0..N-1）",
		"#   stbPin       Dio 通道宏（必须在 Dio_Cfg.h 有定义）",
		"#   normalLevel  NORMAL 态电平；TJA1044 低 = NORMAL",
		"channels:",
	]
	for channel in model.channels:
		lines.append("  - controller: %d" % channel.controller)
		lines.append("    stbPin: %s" % channel.stb_pin)
		lines.append("    normalLevel: %s" % channel.normal_level)
	return "\n".join(lines) + "\n"


# ============================ [ 从入库配置反向提取 ] ============================

CHANNEL_RE = re.compile(
	r"\{\s*\.stbPin\s*=\s*(DIO_CHANNEL_\w+),\s*(?:/\*.*?\*/\s*)?"
	r"\.normalLevel\s*=\s*(STD_\w+),", re.S)


def extract(cfg_c_text, cfg_h_text):
	channels = []
	for index, (stb_pin, level) in enumerate(CHANNEL_RE.findall(cfg_c_text)):
		channels.append({"controller": index, "stbPin": stb_pin,
		                 "normalLevel": level})
	if not channels:
		raise TrcvError("CanTrcv_Cfg.c 里没提取到任何通道配置")

	matched = re.search(r"#define\s+%s\s+\((\d+)u\)" % NUM_MACRO, cfg_h_text)
	if not matched:
		raise TrcvError("CanTrcv_Cfg.h 里找不到 %s" % NUM_MACRO)
	num = int(matched.group(1))
	if num != len(channels):
		raise TrcvError("%s=%d 与实际通道数 %d 不一致" % (NUM_MACRO, num, len(channels)))
	return {"channels": channels, "numChannels": num}


def from_extracted(data):
	return TrcvModel([TrcvChannel(item, i) for i, item in enumerate(data["channels"])])


def _int(raw, key, line):
	if key not in raw or raw[key] is None:
		raise TrcvError("%s: 缺少整数 %s" % (line, key))
	return int(raw[key])


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise TrcvError("%s: 缺少字符串 %s" % (line, key))
	return raw[key]
