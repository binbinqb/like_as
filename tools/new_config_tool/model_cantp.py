# -*- coding: utf-8 -*-
"""新配置工具：CanTp 层数据模型（通道 + ISO 15765-2 时序 + 行为开关）。

本层只有一个物理寻址诊断通道，但 App 与 Boot **各有一份 C 文件**（PDU 编号
属于各自镜像的 CanIf/PduR），时序头文件共享。模型因此把"参数"与"变体"分开：
参数只写一份，渲染时按变体生成两份 C。

字段说明（时间类一律写毫秒，渲染时换算成主函数周期数）：
- nAsMs/nBsMs/nCrMs   ISO 15765-2 的 N_As / N_Bs / N_Cr
- stMinMs             连续帧最小间隔
- blockSize           流控帧块大小（0 = 不再发流控）
- rxWftMax            最多发几个 wait 流控（不能是 0xFF）
- llDl                链路层数据长度（经典 CAN = 8）
- padding             帧内填充字节
"""

import re

import yaml

from tools.new_config_tool import model_canif

PDUR_MACRO_RE = re.compile(r"#define\s+(PDUR_\w+)\s+\((\d+)u\)")
HEADER_GUARD = "CANTP_CFG_H"


class CanTpError(Exception):
	pass


class Channel(object):
	def __init__(self, raw, line):
		self.name = _str(raw, "name", line)
		self.can_if_tx_pdu = _str(raw, "canIfTxPdu", line)
		self.pdur_rx_pdu = _str(raw, "pdurRxPdu", line)
		self.pdur_tx_pdu = _str(raw, "pdurTxPdu", line)
		self.addressing = _str(raw, "addressing", line)
		self.n_as_ms = _int(raw, "nAsMs", line)
		self.n_bs_ms = _int(raw, "nBsMs", line)
		self.n_cr_ms = _int(raw, "nCrMs", line)
		self.st_min_ms = _int(raw, "stMinMs", line, 0)
		self.block_size = _int(raw, "blockSize", line, 8)
		self.n_ta = _int(raw, "nTa", line, 0)
		self.rx_wft_max = _int(raw, "rxWftMax", line, 8)
		self.ll_dl = _int(raw, "llDl", line, 8)
		self.padding = _int(raw, "padding", line, 0xCC)
		self.com_type = _str(raw, "comType", line)


class Options(object):
	def __init__(self, raw):
		raw = raw or {}
		self.main_function_period = _int(raw, "mainFunctionPeriod", "options", 10)
		self.fast_function_period = _int(raw, "fastFunctionPeriod", "options", 10)
		self.data_size = _int(raw, "dataSize", "options", 64)
		self.use_tx_confirmation = bool(raw.get("useTxConfirmation", True))
		self.use_critical = bool(raw.get("useCritical", True))


class CanTpModel(object):
	def __init__(self, channels, options, variants, source=""):
		self.channels = channels
		self.options = options
		self.variants = variants
		self.source = source

	def validate(self):
		if len(self.channels) != 1:
			raise CanTpError("当前只支持单通道（多通道等有第二个调用方再做）")
		channel = self.channels[0]
		for name, value in (("nAsMs", channel.n_as_ms), ("nBsMs", channel.n_bs_ms),
		                    ("nCrMs", channel.n_cr_ms)):
			if value <= 0:
				raise CanTpError("%s 必须 > 0" % name)
		if channel.addressing not in ("CANTP_STANDARD", "CANTP_EXTENDED"):
			raise CanTpError("addressing 只能是 CANTP_STANDARD/CANTP_EXTENDED")
		if channel.com_type not in ("CANTP_PHYSICAL", "CANTP_FUNCTIONAL"):
			raise CanTpError("comType 只能是 CANTP_PHYSICAL/CANTP_FUNCTIONAL")
		if channel.ll_dl != 8:
			raise CanTpError("经典 CAN 的 llDl 必须是 8")
		if channel.rx_wft_max == 0xFF:
			raise CanTpError("rxWftMax 不能是 0xFF")
		if channel.st_min_ms < 0 or channel.st_min_ms > 127:
			raise CanTpError("stMinMs 必须在 0..127")
		if self.options.main_function_period <= 0:
			raise CanTpError("mainFunctionPeriod 必须 > 0")
		if self.options.fast_function_period <= 0:
			raise CanTpError("fastFunctionPeriod 必须 > 0")
		if self.options.fast_function_period > self.options.main_function_period:
			# Fast 只是主函数表里的一项；周期大于主函数周期说明配置写错了。
			raise CanTpError("fastFunctionPeriod 不能大于 mainFunctionPeriod")
		if not self.variants:
			raise CanTpError("variants 不能为空（app/boot 至少一个）")

	def validate_against_project(self, canif_yaml_path, pdur_cfg_h):
		"""跨层断言：CanIf TX PDU 必须存在；PduR 路径宏必须在头文件里定义。"""
		canif = model_canif.load(canif_yaml_path)
		tx_macros = dict((pdu.macro, pdu) for pdu in canif.tx_pdus)
		channel = self.channels[0]
		if channel.can_if_tx_pdu not in tx_macros:
			raise CanTpError("CanTp 的 CanIfTxPdu=%s 不在 canif.yaml 的 TX 表里"
			                 % channel.can_if_tx_pdu)

		with open(pdur_cfg_h, encoding="utf-8") as stream:
			pdur = dict((name, int(value))
			            for name, value in PDUR_MACRO_RE.findall(stream.read()))
		for macro in (channel.pdur_rx_pdu, channel.pdur_tx_pdu):
			if macro not in pdur:
				raise CanTpError("PduR 路径宏 %s 不在 PduR_Cfg.h 里" % macro)


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict):
		raise CanTpError("%s: 顶层应为映射" % path)
	channels = [Channel(item, i) for i, item in enumerate(raw.get("channels") or [])]
	return CanTpModel(channels, Options(raw.get("options")),
	                  list(raw.get("variants") or []), source=path)


def to_yaml(model):
	lines = [
		"# CanTp 层配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 CanTp_Cfg.h（共享）与 CanTp_Cfg.c（app/boot 各一份）。",
		"# 时间字段一律写毫秒，渲染时换算成主函数周期数。",
		"variants:",
	]
	for variant in model.variants:
		lines.append("  - %s" % variant)
	lines.extend([
		"",
		"options:",
		"  mainFunctionPeriod: %d" % model.options.main_function_period,
		"  fastFunctionPeriod: %d" % model.options.fast_function_period,
		"  dataSize: %d" % model.options.data_size,
		"  useTxConfirmation: %s" % ("true" if model.options.use_tx_confirmation else "false"),
		"  useCritical: %s" % ("true" if model.options.use_critical else "false"),
		"",
		"channels:",
	])
	for channel in model.channels:
		lines.append("  - name: %s" % channel.name)
		lines.append("    addressing: %s" % channel.addressing)
		lines.append("    comType: %s" % channel.com_type)
		lines.append("    canIfTxPdu: %s" % channel.can_if_tx_pdu)
		lines.append("    pdurRxPdu: %s" % channel.pdur_rx_pdu)
		lines.append("    pdurTxPdu: %s" % channel.pdur_tx_pdu)
		lines.append("    nAsMs: %d" % channel.n_as_ms)
		lines.append("    nBsMs: %d" % channel.n_bs_ms)
		lines.append("    nCrMs: %d" % channel.n_cr_ms)
		lines.append("    stMinMs: %d" % channel.st_min_ms)
		lines.append("    blockSize: %d" % channel.block_size)
		lines.append("    nTa: %d" % channel.n_ta)
		lines.append("    rxWftMax: %d" % channel.rx_wft_max)
		lines.append("    llDl: %d" % channel.ll_dl)
		lines.append("    padding: 0x%02X" % channel.padding)
	return "\n".join(lines) + "\n"


# ============================ [ 从入库配置反向提取 ] ============================

HEADER_MACRO_RE = re.compile(
	r"#define\s+CANTP_CFG_(\w+)\s+(?:CANTP_CONVERT_MS_TO_MAIN_CYCLES\()?\(?(\d+)u\)?\)?")


def extract(header_text, cfg_c_text):
	macros = {}
	for name, value in HEADER_MACRO_RE.findall(header_text):
		macros[name] = int(value)
	for name in ("N_AS", "N_BS", "N_CR", "STMIN", "BS", "RX_WFT_MAX", "LL_DL",
	             "DATA_SIZE"):
		if name not in macros:
			raise CanTpError("CanTp_Cfg.h 里找不到 CANTP_CFG_%s" % name)

	channel_name = re.search(r"#define\s+CANTP_CHL_(\w+)\s+\(0u\)", header_text)
	if not channel_name:
		raise CanTpError("CanTp_Cfg.h 里找不到 CANTP_CHL_* 通道宏")

	entry = re.search(
		r"CanTp_ChannelConfigType\s+CanTp_ChannelConfigs\[[^\]]*\]\s*=\s*\{(.*?)\n\};",
		cfg_c_text, re.S)
	if not entry:
		raise CanTpError("CanTp_Cfg.c 里找不到 CanTp_ChannelConfigs[]")
	designated = {}
	for field, value in re.findall(r"\.(\w+)\s*=\s*([^,\n]+),", entry.group(1)):
		designated[field] = value.strip()
	if not designated:
		# 兼容位置初始化：按结构体字段顺序读出（当前入库文件是位置初始化）
		body = re.sub(r"/\*.*?\*/", "", entry.group(1), flags=re.S)
		values = [line.strip().rstrip(",{") for line in body.splitlines() if line.strip()]
		values = [value for value in values if value not in ("", "}" )]
		fields = ["data", "AddressingFormat", "CanIfTxPduId", "PduR_RxPduId",
		          "PduR_TxPduId", "N_As", "N_Bs", "N_Cr", "STmin", "BS", "N_TA",
		          "CanTpRxWftMax", "LL_DL", "padding", "comType"]
		designated = dict(zip(fields, values))

	def macro_of(field):
		value = designated.get(field, "")
		matched = re.search(r"(?:CANIF_TX|PDUR)_\w+", value)
		if not matched:
			raise CanTpError("无法解析字段 %s 的值：%r" % (field, value))
		return matched.group(0)

	padding = int(re.search(r"CANTP_CFG_PADDING\s+\((0x[0-9A-Fa-f]+)u\)",
	                        header_text).group(1), 16)
	addressing = designated.get("AddressingFormat", "CANTP_STANDARD")
	com_type = designated.get("comType", "CANTP_PHYSICAL")
	period = int(re.search(r"#define\s+CANTP_MAIN_FUNCTION_PERIOD\s+\((\d+)u\)",
	                       header_text).group(1))

	channel = {
		"name": channel_name.group(1),
		"addressing": addressing,
		"comType": com_type,
		"canIfTxPdu": macro_of("CanIfTxPduId"),
		"pdurRxPdu": macro_of("PduR_RxPduId"),
		"pdurTxPdu": macro_of("PduR_TxPduId"),
		"nAsMs": macros["N_AS"],
		"nBsMs": macros["N_BS"],
		"nCrMs": macros["N_CR"],
		"stMinMs": macros["STMIN"],
		"blockSize": macros["BS"],
		"nTa": macros.get("N_TA", 0),
		"rxWftMax": macros["RX_WFT_MAX"],
		"llDl": macros["LL_DL"],
		"padding": padding,
	}
	options = {
		"mainFunctionPeriod": period,
		"fastFunctionPeriod": macros.get("FAST_FUNCTION_PERIOD", period),
		"dataSize": macros["DATA_SIZE"],
		"useTxConfirmation": bool(re.search(r"^\s*#define\s+CANTP_USE_TX_CONFIRMATION\b",
		                                    header_text, re.M)),
		"useCritical": bool(re.search(r"^\s*#define\s+USE_CANTP_CRITICAL\b",
		                              header_text, re.M)),
	}
	return {"channels": [channel], "options": options, "variants": ["app", "boot"]}


def from_extracted(data):
	return CanTpModel([Channel(item, i) for i, item in enumerate(data["channels"])],
	                  Options(data["options"]), data["variants"])


def _int(raw, key, line, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise CanTpError("%s: 缺少整数 %s" % (line, key))
		return default
	value = raw[key]
	if isinstance(value, int):
		return value
	return int(str(value), 0)


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise CanTpError("%s: 缺少字符串 %s" % (line, key))
	return raw[key]
