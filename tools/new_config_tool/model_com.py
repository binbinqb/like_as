# -*- coding: utf-8 -*-
"""新配置工具：Com 层数据模型（YAML 真源）。

一层数据只描述"有哪些网络、报文、信号，以及它们的时间参数"：

- 编号不落盘：PDU 编号、信号编号、组号都按 YAML 里的顺序派生，避免
  "编号和数组下标对不上"这种只能靠人工检查的错误；
- 名称不落盘：宏名由网络名 + 报文名按旧生成器的规则派生，C 对象名用原始
  报文名/信号名，保留与已有源码的兼容性；
- 类型不落盘：8/16/32 位无符号/有符号由 `size` 与 `sign` 决定。

YAML 顶层字段：

    mainFunctionPeriod: 10
    usePbConfig: false
    networks:
      - name: CAN1
        type: CAN
        index: 0          # Can_Write 的网络下标
        groupId: 0        # Com I-PDU 组号
        messages:
          - name: BCM_LCSF_TX
            id: 0x98FE4021
            dlc: 8
            direction: TX
            cycleTime: 50
            firstTime: 0
            signals:
              - {name: BCM_LowBeamSts, start: 4, size: 2, endian: little}

信号的 `initial` 默认 0；`timeout`/`firstTimeout` 默认 0；`sign` 默认 `+`；
`timeoutAction` 默认 `NONE`；`dataInvalidAction` 默认 `NOTIFY`。
"""

import re

import yaml

# Com 主函数周期（毫秒）。与旧产物一致，也作为旧生成器的默认值保留。
DEFAULT_MAIN_PERIOD = 10

SIGNAL_ACTIONS = ("NOTIFY", "REPLACE", "SUBSTITUTE", "NONE")
TIMEOUT_ACTIONS = ("NONE", "REPLACE", "SUBSTITUTE")
ENDIANS = ("little", "big")
SIGNS = ("+", "-")


class ComError(Exception):
	pass


# ============================ [ 命名规则 ] ============================

def to_macro(text):
	"""复刻旧生成器的 `toMacro()`。

	旧产物里的宏名（`COM_CAN1_BCM_LCSF_TX`、`COM_CANTEST_TX_TEST`）是这条
	规则生成的；这里单独实现一份，避免依赖 `tools.generator`。

	规则：按大小写/数字边界拆词，再用 `_` 连接并转大写；随后做几处固定
	缩写替换（CAN_TP→CANTP 等）。
	"""
	words = []
	word = None
	for char in text:
		if char.isupper() or char.isdigit():
			if word is not None:
				last = word[-1]
				if ((last.isupper() and char.islower())
						or (last.isupper() and char.isupper())
						or (last.islower() and char.islower())
						or (last.isdigit() and char.isdigit())
						or (last.isupper() and char.isdigit())
						or (last.isdigit() and char.isupper())):
					word += char
					continue
				words.append(word)
			word = char
		else:
			if word is None:
				word = char
			else:
				word += char
	words.append(word)
	result = "_".join(item.upper() for item in words)
	for old, new in (("CAN_TP", "CANTP"), ("LIN_TP", "LINTP"),
	                 ("PDU_R", "PDUR"), ("CAN_IF", "CANIF"), ("__", "_")):
		result = result.replace(old, new)
	return result


def to_pdu_symbol(names):
	return "_".join(to_macro(item) for item in names)


def message_macro(network_name, message_name):
	"""报文宏（不含 `COM_` 前缀）。"""
	if message_name.startswith(network_name):
		return to_macro(message_name)
	return to_pdu_symbol((network_name, message_name))


def pdur_macro(network_name, message_name):
	return "PDUR_" + message_macro(network_name, message_name)


def com_macro(network_name, message_name):
	return "COM_" + message_macro(network_name, message_name)


def group_macro(network_name):
	return "COM_GROUP_ID_" + network_name


def signal_macro(signal_name):
	return "COM_SID_" + signal_name


def group_ref_mask_macro(message_name):
	return "Com_IPdu%s_GroupRefMask" % message_name


# ============================ [ 类型规则 ] ============================

def base_type(size):
	if size <= 8:
		return "8"
	if size <= 16:
		return "16"
	if size <= 32:
		return "32"
	raise ComError("信号位宽 %d 超出当前模型支持范围（<= 32）" % size)


def type_macro(signal):
	prefix = "UINT" if signal.sign == "+" else "SINT"
	return "%s%s" % (prefix, base_type(signal.size))


def ctype(signal):
	prefix = "uint" if signal.sign == "+" else "int"
	return "%s%s_t" % (prefix, base_type(signal.size))


def _check_identifier(name, where):
	if not isinstance(name, str) or not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", name):
		raise ComError("%s: 非法 C 标识符 %r" % (where, name))


def _int(raw, key, where, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise ComError("%s: 缺少整数 %s" % (where, key))
		return int(default)
	try:
		return int(raw[key])
	except (TypeError, ValueError):
		raise ComError("%s: %s 不是整数：%r" % (where, key, raw[key]))


def _str(raw, key, where, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise ComError("%s: 缺少字符串 %s" % (where, key))
		return default
	value = raw[key]
	if not isinstance(value, str):
		raise ComError("%s: %s 不是字符串：%r" % (where, key, value))
	return value


def _checked_action(raw, key, where, allowed, default):
	value = raw.get(key, default)
	if value not in allowed:
		raise ComError("%s: %s=%r 不合法，可选 %s"
		               % (where, key, value, "/".join(allowed)))
	return value


# ============================ [ 模型 ] ============================

class Signal(object):
	"""一个 Com 信号。"""

	def __init__(self, raw, where):
		self.name = _str(raw, "name", where)
		_check_identifier(self.name, where + ".name")
		self.start = _int(raw, "start", where)
		self.size = _int(raw, "size", where)
		self.endian = _str(raw, "endian", where, "little").lower()
		self.sign = _str(raw, "sign", where, "+")
		self.initial = _int(raw, "initial", where, 0)
		self.timeout = _int(raw, "timeout", where, 0)
		self.first_timeout = _int(raw, "firstTimeout", where, 0)
		self.timeout_action = _checked_action(
			raw, "timeoutAction", where, TIMEOUT_ACTIONS, "NONE")
		self.data_invalid_action = _checked_action(
			raw, "dataInvalidAction", where, SIGNAL_ACTIONS, "NOTIFY")
		self.substitution = raw.get("substitution")
		if self.substitution is not None:
			try:
				self.substitution = int(self.substitution)
			except (TypeError, ValueError):
				raise ComError("%s: substitution 不是整数" % where)

	def validate(self, message):
		where = "%s.%s" % (message.name, self.name)
		if self.start < 0:
			raise ComError("%s: start 不能为负" % where)
		if self.size <= 0 or self.size > 32:
			raise ComError("%s: size=%d 不在 1..32" % (where, self.size))
		if self.endian not in ENDIANS:
			raise ComError("%s: endian=%r 不合法" % (where, self.endian))
		if self.sign not in SIGNS:
			raise ComError("%s: sign=%r 不合法" % (where, self.sign))
		if self.start + self.size > message.dlc * 8:
			raise ComError("%s: 位区间 %d..%d 超出 DLC=%d（%d 位）"
			               % (where, self.start, self.start + self.size,
			                  message.dlc, message.dlc * 8))
		low, high = _value_range(self)
		for key, value in (("initial", self.initial), ("substitution", self.substitution)):
			if value is None:
				continue
			if value < low or value > high:
				raise ComError("%s: %s=%d 超出 %d 位%s范围 [%d, %d]"
				               % (where, key, value, self.size,
				                  "无符号" if self.sign == "+" else "有符号",
				                  low, high))
		if self.timeout < 0 or self.first_timeout < 0:
			raise ComError("%s: timeout/firstTimeout 不能为负" % where)
		if self.timeout_action == "SUBSTITUTE" and self.substitution is None:
			raise ComError("%s: timeoutAction=SUBSTITUTE 必须给 substitution" % where)
		if self.timeout_action != "SUBSTITUTE" and self.substitution is not None:
			raise ComError("%s: 只有 SUBSTITUTE 才允许 substitution" % where)


def _value_range(signal):
	if signal.sign == "+":
		return 0, (1 << signal.size) - 1
	return -(1 << (signal.size - 1)), (1 << (signal.size - 1)) - 1


class Message(object):
	"""一条 Com I-PDU（报文）。"""

	def __init__(self, raw, where):
		self.name = _str(raw, "name", where)
		_check_identifier(self.name, where + ".name")
		self.id = _int(raw, "id", where)
		self.dlc = _int(raw, "dlc", where)
		self.direction = _str(raw, "direction", where).upper()
		self.cycle_time = _int(raw, "cycleTime", where, 0)
		self.first_time = _int(raw, "firstTime", where, 0)
		self.timeout = _int(raw, "timeout", where, 0)
		self.first_timeout = _int(raw, "firstTimeout", where, 0)
		self.signals = [Signal(item, "%s.signals" % where)
		                for item in (raw.get("signals") or [])]

	def validate(self, network_name):
		where = "%s/%s" % (network_name, self.name)
		if self.direction not in ("TX", "RX"):
			raise ComError("%s: direction 只能是 TX/RX" % where)
		if self.id < 0 or self.id > 0xFFFFFFFF:
			raise ComError("%s: CAN id=0x%X 超出 32 位范围" % (where, self.id))
		if self.dlc <= 0 or self.dlc > 64:
			raise ComError("%s: dlc=%d 不在 1..64" % (where, self.dlc))
		if self.cycle_time < 0 or self.first_time < 0:
			raise ComError("%s: cycleTime/firstTime 不能为负" % where)
		if self.timeout < 0 or self.first_timeout < 0:
			raise ComError("%s: timeout/firstTimeout 不能为负" % where)
		if not self.signals:
			raise ComError("%s: 至少需要一个信号" % where)
		seen = set()
		for signal in self.signals:
			if signal.name in seen:
				raise ComError("%s: 信号名重复 %s" % (where, signal.name))
			seen.add(signal.name)
			signal.validate(self)
		if self.direction == "TX":
			for signal in self.signals:
				if signal.timeout != 0 or signal.first_timeout != 0:
					raise ComError("%s: TX 信号不允许配置超时（%s）"
					               % (where, signal.name))
				if signal.timeout_action != "NONE":
					raise ComError("%s: TX 信号不允许配置 timeoutAction（%s）"
					               % (where, signal.name))


class Network(object):
	"""一个 Com 网络；一个网络对应一个 I-PDU 组。"""

	def __init__(self, raw, where, position):
		self.name = _str(raw, "name", where)
		_check_identifier(self.name, where + ".name")
		self.type = _str(raw, "type", where, "CAN")
		self.index = _int(raw, "index", where, position)
		self.group_id = _int(raw, "groupId", where, position)
		self.messages = [Message(item, "%s.messages[%d]" % (where, index))
		                 for index, item in enumerate(raw.get("messages") or [])]

	def validate(self):
		where = "network %s" % self.name
		if self.type not in ("CAN",):
			raise ComError("%s: 当前只支持 type=CAN，实际 %r" % (where, self.type))
		if self.index < 0:
			raise ComError("%s: index 不能为负" % where)
		if self.group_id < 0:
			raise ComError("%s: groupId 不能为负" % where)
		ids = set()
		for message in self.messages:
			if message.id in ids:
				raise ComError("%s: CAN id 0x%X 重复" % (where, message.id))
			ids.add(message.id)
			message.validate(self.name)


class Options(object):
	def __init__(self, raw):
		raw = raw or {}
		self.main_function_period = int(raw.get("mainFunctionPeriod", DEFAULT_MAIN_PERIOD))
		self.use_pb_config = bool(raw.get("usePbConfig", False))

	def validate(self):
		if self.main_function_period <= 0:
			raise ComError("mainFunctionPeriod 必须为正")


class ComModel(object):
	def __init__(self, networks, options=None, source=""):
		self.networks = networks
		self.options = options or Options({})
		self.source = source

	def validate(self):
		self.options.validate()
		if not self.networks:
			raise ComError("至少需要一个网络")
		names = [network.name for network in self.networks]
		if len(names) != len(set(names)):
			raise ComError("网络名重复：%r" % names)
		indices = [network.index for network in self.networks]
		if sorted(indices) != list(range(len(indices))):
			raise ComError("网络 index 必须连续 0..N-1，实际 %r" % indices)
		group_ids = [network.group_id for network in self.networks]
		if sorted(group_ids) != list(range(len(group_ids))):
			raise ComError("groupId 必须连续 0..N-1，实际 %r" % group_ids)
		message_names = []
		signal_names = []
		message_macros = []
		signal_macros = []
		for network in self.networks:
			network.validate()
			for message in network.messages:
				message_names.append(message.name)
				message_macros.append(com_macro(network.name, message.name))
				for signal in message.signals:
					signal_names.append(signal.name)
					signal_macros.append(signal_macro(signal.name))
		if len(message_names) != len(set(message_names)):
			raise ComError("报文名重复（C 对象名必须全局唯一）")
		if len(signal_names) != len(set(signal_names)):
			raise ComError("信号名重复（COM_SID_/C 对象名必须全局唯一）")
		if len(message_macros) != len(set(message_macros)):
			raise ComError("报文宏名重复（网络名 + 报文名派生后冲突）")
		if len(signal_macros) != len(set(signal_macros)):
			raise ComError("信号宏名重复（COM_SID_ 派生后冲突）")
		# 报文/信号编号按网络、报文、信号顺序派生；这里只检查上限，连续性
		# 由渲染顺序保证，不可能出现跳号。
		if len(message_names) > 0xFFFF:
			raise ComError("报文数量超出 PduIdType 范围")
		if len(signal_names) > 0xFFFF:
			raise ComError("信号数量超出 Com_SignalIdType 范围")

	def message_count(self):
		return sum(len(network.messages) for network in self.networks)

	def signal_count(self):
		return sum(len(message.signals)
		           for network in self.networks for message in network.messages)

	def rx_signal_count(self):
		return sum(1 for network, message, _signal in self.signals()
		           if message.direction == "RX")

	def tx_signal_count(self):
		return sum(1 for network, message, _signal in self.signals()
		           if message.direction == "TX")

	def signal_count_for(self, direction):
		return sum(1 for _n, message, _s in self.signals()
		           if message.direction == direction)

	def signals(self):
		for network in self.networks:
			for message in network.messages:
				for signal in message.signals:
					yield network, message, signal

	def messages(self):
		for network in self.networks:
			for message in network.messages:
				yield network, message

	def validate_against_project(self, pdur_h_path, pdur_c_path, comm_c_path):
		"""跨层断言：PduR 宏/路由、ComM 组号必须与 com.yaml 对得上。"""
		with open(pdur_h_path, encoding="utf-8") as stream:
			pdur_h = stream.read()
		with open(pdur_c_path, encoding="utf-8") as stream:
			pdur_c = stream.read()
		with open(comm_c_path, encoding="utf-8") as stream:
			comm_c = stream.read()

		pdur_defines = set(re.findall(r"#define\s+(PDUR_[A-Z0-9_]+)\b", pdur_h))
		for network, message in self.messages():
			if message.direction != "TX":
				continue
			macro = pdur_macro(network.name, message.name)
			if macro not in pdur_defines:
				raise ComError("PduR_Cfg.h 缺少 %s（%s/%s）"
				               % (macro, network.name, message.name))

		com_refs = set(re.findall(r"\bCOM_[A-Z0-9_]+\b", pdur_c))
		com_refs = {item for item in com_refs
		            if not item.startswith(("COM_GROUP_", "COM_USE_", "COM_ECUC_"))}
		for network, message in self.messages():
			macro = com_macro(network.name, message.name)
			if macro not in com_refs:
				raise ComError("PduR_Cfg.c 没有引用 %s（%s/%s）"
				               % (macro, network.name, message.name))

		comm_groups = set(re.findall(r"\bCOM_GROUP_ID_([A-Z0-9_]+)\b", comm_c))
		expected_groups = {network.name for network in self.networks}
		if comm_groups != expected_groups:
			raise ComError("ComM_Cfg.c 引用的 Com 组与 com.yaml 不一致："
			               "ComM=%r / yaml=%r"
			               % (sorted(comm_groups), sorted(expected_groups)))

	def semantic(self):
		"""规范化后的纯数据；渲染回读与 YAML 的逐字段比较基准。"""
		return {
			"mainFunctionPeriod": self.options.main_function_period,
			"usePbConfig": self.options.use_pb_config,
			"networks": [
				{
					"name": network.name,
					"type": network.type,
					"index": network.index,
					"groupId": network.group_id,
					"messages": [
						_message_semantic(message)
						for message in network.messages
					],
				}
				for network in self.networks
			],
		}

	def stats(self):
		return (
			len(self.networks),
			self.message_count(),
			self.signal_count(),
			len(self.networks),
			self.signal_count_for("RX"),
			self.signal_count_for("TX"),
		)


def _message_semantic(message):
	return {
		"name": message.name,
		"id": message.id,
		"dlc": message.dlc,
		"direction": message.direction,
		"cycleTime": message.cycle_time,
		"firstTime": message.first_time,
		"timeout": message.timeout,
		"firstTimeout": message.first_timeout,
		"signals": [
			{
				"name": signal.name,
				"start": signal.start,
				"size": signal.size,
				"endian": signal.endian,
				"sign": signal.sign,
				"initial": signal.initial,
				"timeout": signal.timeout,
				"firstTimeout": signal.first_timeout,
				"timeoutAction": signal.timeout_action,
				"dataInvalidAction": signal.data_invalid_action,
				"substitution": signal.substitution,
			}
			for signal in message.signals
		],
	}


# ============================ [ YAML ] ============================

_YAML_HEADER = [
	"# Com 层配置（真源）。",
	"#",
	"# 由 tools/new_config_tool 生成 Com_Cfg.c/h；不要手改生成物。",
	"#",
	"# 编号规则：报文/信号编号、COM_SID_、PDU 编号、组号都由本文件的顺序",
	"# 派生（网络 -> 报文 -> 信号），不单独落盘，避免编号与数组下标不一致。",
	"# 宏名规则：报文宏 = COM_<网络>_<报文>（报文名已带网络前缀时不重复加）；",
	"# C 侧对象名保留原始报文名/信号名。",
	"#",
	"# 字段默认值：initial=0、timeout=0、firstTimeout=0、sign=\"+\"、",
	"# timeoutAction=NONE、dataInvalidAction=NOTIFY；非默认值才写出来。",
	"#   网络：type=CAN、index=Can_Write 网络下标、groupId=Com I-PDU 组号",
	"#   报文：TX 用 cycleTime/firstTime；RX 用 timeout/firstTimeout（毫秒）",
	"#   信号：start=起始位、size=位宽、endian=little/big",
]


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict):
		raise ComError("%s: 顶层应为映射" % path)
	options = Options(raw)
	networks = [Network(item, "networks[%d]" % index, index)
	            for index, item in enumerate(raw.get("networks") or [])]
	model = ComModel(networks, options, source=path)
	return model


def from_extracted(data):
	"""把 com_legacy 提取出的普通 dict 转成模型。"""
	return ComModel(
		[Network(item, "networks[%d]" % index, index)
		 for index, item in enumerate(data.get("networks") or [])],
		Options(data),
		source=data.get("source", ""))


def to_yaml(model):
	lines = list(_YAML_HEADER)
	lines.append("mainFunctionPeriod: %d" % model.options.main_function_period)
	lines.append("usePbConfig: %s" % ("true" if model.options.use_pb_config else "false"))
	lines.append("networks:")
	for network in model.networks:
		lines.append("  - name: %s" % network.name)
		lines.append("    type: %s" % network.type)
		lines.append("    index: %d" % network.index)
		lines.append("    groupId: %d" % network.group_id)
		lines.append("    messages:")
		for message in network.messages:
			lines.append("      - name: %s" % message.name)
			lines.append("        id: 0x%X" % message.id)
			lines.append("        dlc: %d" % message.dlc)
			lines.append("        direction: %s" % message.direction)
			if message.direction == "TX":
				lines.append("        cycleTime: %d" % message.cycle_time)
				if message.first_time:
					lines.append("        firstTime: %d" % message.first_time)
			else:
				if message.timeout:
					lines.append("        timeout: %d" % message.timeout)
				if message.first_timeout:
					lines.append("        firstTimeout: %d" % message.first_timeout)
			lines.append("        signals:")
			for signal in message.signals:
				lines.append("          - %s" % _signal_yaml(signal))
	return "\n".join(lines) + "\n"


def _signal_yaml(signal):
	parts = [
		"name: %s" % signal.name,
		"start: %d" % signal.start,
		"size: %d" % signal.size,
		"endian: %s" % signal.endian,
	]
	if signal.sign != "+":
		parts.append("sign: %s" % signal.sign)
	if signal.initial:
		parts.append("initial: %d" % signal.initial)
	if signal.timeout:
		parts.append("timeout: %d" % signal.timeout)
	if signal.first_timeout:
		parts.append("firstTimeout: %d" % signal.first_timeout)
	if signal.timeout_action != "NONE":
		parts.append("timeoutAction: %s" % signal.timeout_action)
	if signal.data_invalid_action != "NOTIFY":
		parts.append("dataInvalidAction: %s" % signal.data_invalid_action)
	if signal.substitution is not None:
		parts.append("substitution: %d" % signal.substitution)
	return "{%s}" % ", ".join(parts)
