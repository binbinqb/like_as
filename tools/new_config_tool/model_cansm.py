# -*- coding: utf-8 -*-
"""新配置工具：CanSM 层（bus-off 两级恢复参数 + 网络映射）。

时间字段写毫秒，渲染时换算成主函数拍数（CANSM_CONVERT_MS_TO_MAIN_CYCLES）。
"""

import re

import yaml

from tools.new_config_tool import model as can_model
from tools.new_config_tool import model_cantrcv

NETWORK_FIELDS = ("UserGetBusOffDelayFnc", "BorTimeL1", "BorTimeL2",
                  "BorTimeTxEnsured", "TxRecoveryTime", "BorCounterL1ToL2",
                  "ControllerId", "TransceiverId", "ComMHandle",
                  "BorTxConfirmationPolling", "CanTrcvPnEnabled")
TIME_FIELDS = {"BorTimeL1", "BorTimeL2", "BorTimeTxEnsured", "TxRecoveryTime"}


class CanSmError(Exception):
	pass


class Network(object):
	def __init__(self, raw, line):
		self.bor_time_l1_ms = _int(raw, "borTimeL1Ms", line)
		self.bor_time_l2_ms = _int(raw, "borTimeL2Ms", line)
		self.bor_time_tx_ensured_ms = _int(raw, "borTimeTxEnsuredMs", line)
		self.tx_recovery_time_ms = _int(raw, "txRecoveryTimeMs", line)
		self.bor_counter_l1_to_l2 = _int(raw, "borCounterL1ToL2", line)
		self.controller_id = _int(raw, "controllerId", line)
		self.transceiver_id = _int(raw, "transceiverId", line)
		self.comm_handle = _int(raw, "commHandle", line, 0)
		self.bor_tx_confirmation_polling = bool(raw.get("borTxConfirmationPolling", False))
		self.can_trcv_pn_enabled = bool(raw.get("canTrcvPnEnabled", False))
		self.use_com = bool(raw.get("useCom", True))


class Options(object):
	def __init__(self, raw):
		raw = raw or {}
		self.main_function_period = _int(raw, "mainFunctionPeriod", "options", 10)
		self.mode_request_repetition_max = _int(raw, "modeRequestRepetitionMax",
		                                        "options", 2)
		self.request_repetition_time_ms = _int(raw, "requestRepetitionTimeMs",
		                                       "options", 100)
		self.use_pb_config = bool(raw.get("usePbConfig", False))


class CanSmModel(object):
	def __init__(self, networks, options, source=""):
		self.networks = networks
		self.options = options
		self.source = source

	def validate(self):
		ids = [net.controller_id for net in self.networks]
		if len(ids) != len(set(ids)):
			raise CanSmError("ControllerId 重复：%s" % ids)
		for net in self.networks:
			for name, value in (("borTimeL1Ms", net.bor_time_l1_ms),
			                    ("borTimeL2Ms", net.bor_time_l2_ms),
			                    ("borTimeTxEnsuredMs", net.bor_time_tx_ensured_ms),
			                    ("txRecoveryTimeMs", net.tx_recovery_time_ms)):
				if value <= 0:
					raise CanSmError("%s 必须 > 0" % name)
			if net.bor_time_l2_ms < net.bor_time_l1_ms:
				raise CanSmError("borTimeL2Ms 不应小于 borTimeL1Ms")
			if net.bor_counter_l1_to_l2 <= 0:
				raise CanSmError("borCounterL1ToL2 必须 > 0")
		if self.options.mode_request_repetition_max <= 0:
			raise CanSmError("modeRequestRepetitionMax 必须 > 0")

	def validate_against_project(self, can_yaml_path, cantrcv_yaml_path):
		can = can_model.load(can_yaml_path)
		trcv = model_cantrcv.load(cantrcv_yaml_path)
		for net in self.networks:
			if net.controller_id >= len(can.channels):
				raise CanSmError("ControllerId=%d 超出 Can 通道数 %d"
				                 % (net.controller_id, len(can.channels)))
			if net.transceiver_id >= len(trcv.channels):
				raise CanSmError("TransceiverId=%d 超出 CanTrcv 通道数 %d"
				                 % (net.transceiver_id, len(trcv.channels)))


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict):
		raise CanSmError("%s: 顶层应为映射" % path)
	networks = [Network(item, i) for i, item in enumerate(raw.get("networks") or [])]
	return CanSmModel(networks, Options(raw.get("options")), source=path)


def to_yaml(model):
	lines = [
		"# CanSM 层配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 app/config/CanSM_Cfg.c/h。",
		"# 时间字段写毫秒，渲染时换算成主函数拍数。",
		"options:",
		"  mainFunctionPeriod: %d" % model.options.main_function_period,
		"  modeRequestRepetitionMax: %d" % model.options.mode_request_repetition_max,
		"  requestRepetitionTimeMs: %d" % model.options.request_repetition_time_ms,
		"  usePbConfig: %s" % ("true" if model.options.use_pb_config else "false"),
		"",
		"networks:",
	]
	for net in model.networks:
		lines.append("  - controllerId: %d" % net.controller_id)
		lines.append("    transceiverId: %d" % net.transceiver_id)
		lines.append("    commHandle: %d" % net.comm_handle)
		lines.append("    useCom: %s" % ("true" if net.use_com else "false"))
		lines.append("    borTimeL1Ms: %d" % net.bor_time_l1_ms)
		lines.append("    borTimeL2Ms: %d" % net.bor_time_l2_ms)
		lines.append("    borTimeTxEnsuredMs: %d" % net.bor_time_tx_ensured_ms)
		lines.append("    txRecoveryTimeMs: %d" % net.tx_recovery_time_ms)
		lines.append("    borCounterL1ToL2: %d" % net.bor_counter_l1_to_l2)
		lines.append("    borTxConfirmationPolling: %s"
		             % ("true" if net.bor_tx_confirmation_polling else "false"))
		lines.append("    canTrcvPnEnabled: %s"
		             % ("true" if net.can_trcv_pn_enabled else "false"))
	return "\n".join(lines) + "\n"


# ============================ [ 从入库配置反向提取 ] ============================

TIME_RE = re.compile(r"CANSM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\)")


def extract(header_text, cfg_c_text):
	period = re.search(r"#define\s+CANSM_MAIN_FUNCTION_PERIOD\s+\((\d+)u\)",
	                   header_text).group(1)
	body = re.search(r"CanSM_NetworkConfigs\[\]\s*=\s*\{(.*?)\n\};",
	                 cfg_c_text, re.S).group(1)
	body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
	fields = dict(re.findall(r"\.(\w+)\s*=\s*([^,\n]+),", body))

	def time_ms(name):
		value = fields[name]
		matched = TIME_RE.search(value)
		return int(matched.group(1)) if matched else int(re.sub(r"\D", "", value) or 0)

	def boolean(name):
		return fields[name].strip() == "TRUE"

	network = {
		"controllerId": int(re.sub(r"\D", "", fields["ControllerId"]) or 0),
		"transceiverId": int(re.sub(r"\D", "", fields["TransceiverId"]) or 0),
		"commHandle": int(re.sub(r"\D", "", fields.get("ComMHandle", "0u")) or 0),
		"useCom": "ComMHandle" in fields,
		"borTimeL1Ms": time_ms("BorTimeL1"),
		"borTimeL2Ms": time_ms("BorTimeL2"),
		"borTimeTxEnsuredMs": time_ms("BorTimeTxEnsured"),
		"txRecoveryTimeMs": time_ms("TxRecoveryTime"),
		"borCounterL1ToL2": int(re.sub(r"\D", "", fields["BorCounterL1ToL2"]) or 0),
		"borTxConfirmationPolling": boolean("BorTxConfirmationPolling"),
		"canTrcvPnEnabled": boolean("CanTrcvPnEnabled"),
	}
	top = re.search(r"\.ModeRequestRepetitionMax\s*=\s*(\d+)u", cfg_c_text).group(1)
	top_time = TIME_RE.search(cfg_c_text.split(".ModeRequestRepetitionMax")[1]).group(1)
	options = {
		"mainFunctionPeriod": int(period),
		"modeRequestRepetitionMax": int(top),
		"requestRepetitionTimeMs": int(top_time),
		"usePbConfig": bool(re.search(r"^\s*#define\s+CANSM_USE_PB_CONFIG\b",
		                              header_text, re.M)),
	}
	return {"networks": [network], "options": options}


def from_extracted(data):
	return CanSmModel([Network(item, i) for i, item in enumerate(data["networks"])],
	                  Options(data["options"]))


def _int(raw, key, line, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise CanSmError("%s: 缺少整数 %s" % (line, key))
		return default
	return int(raw[key])


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise CanSmError("%s: 缺少字符串 %s" % (line, key))
	return raw[key]
