# -*- coding: utf-8 -*-
"""从已入库的 Com_Cfg.c/h 反向提取 Com 模型。

旧生成器依赖客户 DBC（不在库），所以 CAN1 的报文/信号只能从**入库产物**
反推。提取覆盖：

- `Com_Cfg.h`：网络/报文/信号编号、组号、主函数周期、PB 开关、TX 宏里的
  `Can_Write` 网络下标；
- `Com_Cfg.c`：信号初值与替换值、RX 信号超时参数、TX/RX 报文级时间参数、
  信号位布局/类型/大小端、I-PDU 顺序与组掩码。

CANTEST 的内联数据（旧 `Com.json`，已随 P6a-2 删除）只作迁移期参考：
C 里能看到的信息已经足够，内联数据若与 C 冲突应当报错，而不是成为第二真源。
"""

import re

import model_com


MSG_SECTION_RE = re.compile(r"/\* messages for network (\w+) \*/")
SIG_NET_SECTION_RE = re.compile(r"/\* signals for network (\w+) \*/")
SIG_MSG_SECTION_RE = re.compile(
	r"/\* signals for network (\w+) message (\w+):"
	r" id=0x([0-9A-Fa-f]+) dlc=(\d+), dir=(TX|RX) \*/")
MSG_DEF_RE = re.compile(r"^#define\s+COM_([A-Za-z0-9_]+)\s+(\d+)\s*$")
SID_DEF_RE = re.compile(
	r"^#define\s+COM_SID_([A-Za-z0-9_]+)\s+(\d+)\s*"
	r"/\* (\w+) (\d+)@(\d+) \*/$")
GROUP_ID_RE = re.compile(r"^#define\s+COM_GROUP_ID_(\w+)\s+(\d+)\s*$")
GROUP_MASK_RE = re.compile(
	r"^#define\s+(Com_IPdu\w+)_GroupRefMask\s+\(1<<COM_GROUP_ID_(\w+)\)\s*$")
PERIOD_RE = re.compile(r"#define\s+COM_MAIN_FUNCTION_PERIOD\s+(\d+)u")
TX_FOR_RE = re.compile(
	r"#define\s+COM_TX_FOR_(\w+)\([^\n]*\n(.*?)(?=\n\n)", re.S)

TIMING_RE = re.compile(r"^COM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\)$")


def _parse_int(text, where):
	text = text.strip()
	if text.endswith("u") or text.endswith("U"):
		text = text[:-1]
	try:
		return int(text, 0)
	except ValueError:
		raise model_com.ComError("%s: 无法解析整数表达式 %r" % (where, text))


def _brace_body(text, marker):
	"""返回 marker 所指数组/结构体 `{}` 内部内容（不含最外层花括号）。"""
	start = text.index(marker)
	open_index = text.index("{", start)
	depth = 0
	for index in range(open_index, len(text)):
		char = text[index]
		if char == "{":
			depth += 1
		elif char == "}":
			depth -= 1
			if depth == 0:
				return text[open_index + 1:index]
	raise model_com.ComError("%s: 找不到配对的 `}`" % marker)


def _entries(body):
	"""把 `{...}, {...},` 拆成每个顶层 `{}` 的内部文本。"""
	entries = []
	depth = 0
	start = None
	for index, char in enumerate(body):
		if char == "{":
			if depth == 0:
				start = index + 1
			depth += 1
		elif char == "}":
			depth -= 1
			if depth == 0 and start is not None:
				entries.append(body[start:index])
				start = None
	if depth != 0:
		raise model_com.ComError("数组花括号不平衡")
	return entries


def _timing(expr, where):
	expr = expr.strip()
	if expr == "0":
		return 0
	matched = TIMING_RE.match(expr)
	if not matched:
		raise model_com.ComError("%s: 无法解析时间表达式 %r" % (where, expr))
	return int(matched.group(1))


def _field(pattern, text, where, name):
	matched = re.search(pattern, text, re.S)
	if not matched:
		raise model_com.ComError("%s: 找不到字段 %s" % (where, name))
	return matched


def _parse_header(header):
	lines = header.splitlines()
	msg_sections = []
	msg_section_of = {}
	sig_records = []

	mode = None
	current_net = None
	current_section = None
	current_sig_record = None
	period = None
	use_pb_config = False
	use_flags = []
	group_ids = {}
	group_masks = {}
	tx_for = {}

	for line in lines:
		stripped = line.strip()
		matched = MSG_SECTION_RE.match(stripped)
		if matched:
			current_net = matched.group(1)
			current_section = {"name": current_net, "messages": []}
			msg_sections.append(current_section)
			msg_section_of[current_net] = current_section
			mode = "msg"
			continue
		matched = SIG_MSG_SECTION_RE.match(stripped)
		if matched:
			current_net, name, can_id, dlc, direction = matched.groups()
			current_sig_record = {
				"network": current_net,
				"name": name,
				"id": int(can_id, 16),
				"dlc": int(dlc),
				"direction": direction,
				"signals": [],
			}
			sig_records.append(current_sig_record)
			mode = "sigmsg"
			continue
		matched = SIG_NET_SECTION_RE.match(stripped)
		if matched:
			current_net = matched.group(1)
			mode = "signet"
			continue

		matched = SID_DEF_RE.match(stripped)
		if matched and mode == "sigmsg" and current_sig_record is not None:
			name, sid, endian, size, start = matched.groups()
			if endian not in model_com.ENDIANS:
				raise model_com.ComError(
					"头文件信号 %s 的 endian=%r 不合法" % (name, endian))
			current_sig_record["signals"].append({
				"name": name,
				"sid": int(sid),
				"endian": endian,
				"size": int(size),
				"start": int(start),
			})
			continue

		if mode == "msg":
			matched = MSG_DEF_RE.match(stripped)
			if matched:
				current_section["messages"].append({
					"macro": matched.group(1),
					"pdu_id": int(matched.group(2)),
				})
				continue

		matched = GROUP_ID_RE.match(stripped)
		if matched:
			group_ids[matched.group(1)] = int(matched.group(2))
			mode = None
			continue
		matched = GROUP_MASK_RE.match(stripped)
		if matched:
			group_masks[matched.group(1)] = matched.group(2)
			continue
		matched = PERIOD_RE.search(stripped)
		if matched:
			period = int(matched.group(1))
			continue
		if re.match(r"^#define\s+COM_USE_PB_CONFIG\b", stripped):
			use_pb_config = True
			continue
		matched = re.match(r"^#define\s+COM_USE_(\w+)\s*$", stripped)
		if matched:
			flag = matched.group(1)
			if flag not in ("SIGNAL_CONFIG", "SIGNAL_UPDATE_BIT",
			                "MAIN_FAST", "PB_CONFIG"):
				use_flags.append(flag)

	for matched in TX_FOR_RE.finditer(header):
		network, body = matched.group(1), matched.group(2)
		if "Can_Write(" in body:
			index = int(re.search(r"Can_Write\((\d+)", body).group(1))
			tx_for[network] = ("CAN", index)
		else:
			raise model_com.ComError(
				"COM_TX_FOR_%s 不是 Can_Write，当前模型只支持 CAN" % network)

	if period is None:
		raise model_com.ComError("头文件里找不到 COM_MAIN_FUNCTION_PERIOD")
	if not msg_sections:
		raise model_com.ComError("头文件里找不到报文编号段")

	# 报文编号全局连续
	expected_pdu = 0
	for section in msg_sections:
		for item in section["messages"]:
			if item["pdu_id"] != expected_pdu:
				raise model_com.ComError(
					"报文编号不连续：%s 期望 %d，实际 %d"
					% (item["macro"], expected_pdu, item["pdu_id"]))
			expected_pdu += 1

	# 信号编号全局连续，并把信号记录挂到报文
	expected_sid = 0
	message_meta = {}
	for section in msg_sections:
		for item in section["messages"]:
			message_meta[item["macro"]] = {
				"network": section["name"],
				"macro": item["macro"],
				"pdu_id": item["pdu_id"],
				"name": None,
				"id": None,
				"dlc": None,
				"direction": None,
				"signals": [],
			}
	for record in sig_records:
		macro = model_com.message_macro(record["network"], record["name"])
		if macro not in message_meta:
			raise model_com.ComError(
				"头文件报文 %s/%s 找不到 COM_%s 编号宏"
				% (record["network"], record["name"], macro))
		info = message_meta[macro]
		if info["network"] != record["network"]:
			raise model_com.ComError("报文 %s 的网络归属不一致" % macro)
		if info["name"] is not None:
			raise model_com.ComError("头文件报文段重复：%s" % macro)
		info["name"] = record["name"]
		info["id"] = record["id"]
		info["dlc"] = record["dlc"]
		info["direction"] = record["direction"]
		for signal in record["signals"]:
			if signal["sid"] != expected_sid:
				raise model_com.ComError(
					"信号编号不连续：%s 期望 %d，实际 %d"
					% (signal["name"], expected_sid, signal["sid"]))
			expected_sid += 1
			info["signals"].append(signal)
	for info in message_meta.values():
		if info["name"] is None:
			raise model_com.ComError("头文件报文 %s 没有信号段" % info["macro"])

	types = []
	for flag in use_flags:
		if flag == "CAN":
			types.append("CAN")
	if not types:
		raise model_com.ComError("头文件里找不到 COM_USE_CAN")

	networks = []
	for position, section in enumerate(msg_sections):
		name = section["name"]
		if name not in group_ids:
			raise model_com.ComError("网络 %s 没有 COM_GROUP_ID_%s" % (name, name))
		if name in tx_for:
			network_type, index = tx_for[name]
		else:
			if len(types) != 1:
				raise model_com.ComError("网络 %s 无 TX 报文，无法推断类型" % name)
			network_type, index = types[0], position
		messages = []
		for item in section["messages"]:
			info = message_meta[item["macro"]]
			messages.append({
				"name": info["name"],
				"id": info["id"],
				"dlc": info["dlc"],
				"direction": info["direction"],
				"signals": info["signals"],
			})
		networks.append({
			"name": name,
			"type": network_type,
			"index": index,
			"groupId": group_ids[name],
			"messages": messages,
		})

	return {
		"mainFunctionPeriod": period,
		"usePbConfig": use_pb_config,
		"networks": networks,
		"message_meta": message_meta,
		"group_masks": group_masks,
	}


def _parse_initial_values(cfg_c):
	initial = {}
	substitution = {}
	for matched in re.finditer(
			r"static const (u?int\d+_t) (\w+)_InitialValue = ([^;]+);", cfg_c):
		ctype, name, expr = matched.groups()
		initial[name] = (ctype, _parse_int(expr, "初值 %s" % name))
	for matched in re.finditer(
			r"static const (u?int\d+_t) (\w+)_TimeoutSubstitutionValue = ([^;]+);",
			cfg_c):
		ctype, name, expr = matched.groups()
		substitution[name] = (ctype, _parse_int(expr, "替换值 %s" % name))
	return initial, substitution


def _parse_signal_configs(cfg_c):
	body = _brace_body(cfg_c, "static const Com_SignalConfigType Com_SignalConfigs[] = {")
	configs = []
	for entry in _entries(body):
		where = "Com_SignalConfigs"
		matched = _field(r'"([^"]+)"', entry, where, "name")
		name = matched.group(1)
		where = "signal %s" % name
		ptr = _field(r"&Com_PduData_(\w+)\[(\d+)\],\s*/\* ptr \*/",
		             entry, where, "ptr")
		init = _field(r"&(\w+)_InitialValue,\s*/\* initPtr \*/",
		              entry, where, "initPtr")
		rx_matched = _field(r"(&Com_SignalRxConfig_\w+|NULL),\s*/\* rxConfig \*/",
		                    entry, where, "rxConfig")
		tx_matched = _field(r"(&Com_SignalTxConfig_\w+|NULL),\s*/\* txConfig \*/",
		                    entry, where, "txConfig")
		handle = _field(r"(COM_SID_\w+),\s*/\* HandleId \*/",
		                entry, where, "HandleId")
		pdu = _field(r"(COM_\w+),\s*/\* PduId \*/", entry, where, "PduId")
		bit_position = _field(r"(\d+),\s*/\* BitPosition \*/",
		                      entry, where, "BitPosition")
		bit_size = _field(r"(\d+),\s*/\* BitSize \*/", entry, where, "BitSize")
		update = _field(r"([A-Za-z0-9_]+),\s*/\* UpdateBit \*/",
		                entry, where, "UpdateBit")
		if update.group(1) != "COM_UPDATE_BIT_NOT_USED":
			raise model_com.ComError(
				"%s: 当前模型只支持 COM_UPDATE_BIT_NOT_USED" % where)
		type_matched = _field(r"(COM_[A-Z0-9_]+),\s*/\* type \*/",
		                      entry, where, "type")
		endian_matched = _field(r"COM_(\w+)_ENDIAN,\s*/\* Endianness \*/",
		                        entry, where, "Endianness")
		group_matched = _field(r"(TRUE|FALSE),\s*$", entry, where, "isGroupSignal")
		if group_matched.group(1) != "FALSE":
			raise model_com.ComError("%s: 当前模型不支持组信号" % where)
		type_text = type_matched.group(1)
		type_matched2 = re.match(r"COM_(UINT|SINT)(8|16|32)$", type_text)
		if not type_matched2:
			raise model_com.ComError("%s: 不支持的类型 %s" % (where, type_text))
		sign = "+" if type_matched2.group(1) == "UINT" else "-"
		if endian_matched.group(1).lower() not in model_com.ENDIANS:
			raise model_com.ComError(
				"%s: endian=%r 不合法" % (where, endian_matched.group(1)))
		configs.append({
			"name": name,
			"message": ptr.group(1),
			"byte": int(ptr.group(2)),
			"init_name": init.group(1),
			"rx_config": None if rx_matched.group(1) == "NULL" else
				rx_matched.group(1)[len("&Com_SignalRxConfig_"):],
			"tx_config": None if tx_matched.group(1) == "NULL" else
				tx_matched.group(1)[len("&Com_SignalTxConfig_"):],
			"sid_macro": handle.group(1),
			"pdu_macro": pdu.group(1),
			"bit_position": int(bit_position.group(1)),
			"bit_size": int(bit_size.group(1)),
			"sign": sign,
			"type": type_text,
			"endian": endian_matched.group(1).lower(),
		})
	return configs


def _parse_signal_rx_configs(cfg_c):
	configs = {}
	for matched in re.finditer(
			r"static const Com_SignalRxConfigType Com_SignalRxConfig_(\w+) = "
			r"\{(.*?)\n\};", cfg_c, re.S):
		name, body = matched.group(1), matched.group(2)
		where = "Com_SignalRxConfig_%s" % name
		context = _field(r"&Com_SignalRxContext_(\w+)", body, where, "context")
		# 旧模板在 SUBSTITUTE 时只写 `&X_TimeoutSubstitutionValue,`，没有字段
		# 注释；NULL 分支才带 `/* TimeoutSubstitutionValue */`。
		substitution = _field(
			r"(?:(NULL),\s*/\* TimeoutSubstitutionValue \*/"
			r"|&(\w+)_TimeoutSubstitutionValue,)", body, where, "substitution")
		first = _field(r"([^,\n]+),\s*/\* FirstTimeout \*/",
		               body, where, "FirstTimeout")
		timeout = _field(r"([^,\n]+),\s*/\* Timeout \*/", body, where, "Timeout")
		invalid = _field(r"COM_ACTION_(\w+),\s*/\* DataInvalidAction \*/",
		                 body, where, "DataInvalidAction")
		action = _field(r"COM_ACTION_(\w+),\s*/\* RxDataTimeoutAction \*/",
		                body, where, "RxDataTimeoutAction")
		if context.group(1) != name:
			raise model_com.ComError("%s: context 名字不匹配" % where)
		subst_name = substitution.group(2)
		configs[name] = {
			"first_timeout": _timing(first.group(1), where),
			"timeout": _timing(timeout.group(1), where),
			"data_invalid_action": invalid.group(1),
			"timeout_action": action.group(1),
			"substitution_name": subst_name if subst_name else None,
		}
	return configs


def _parse_ipdu_configs(cfg_c, kind):
	configs = {}
	pattern = (r"static const Com_IPdu%sConfigType Com_IPdu%sConfig_(\w+) = "
	           r"\{(.*?)\n\};" % (kind, kind))
	for matched in re.finditer(pattern, cfg_c, re.S):
		name, body = matched.group(1), matched.group(2)
		where = "Com_IPdu%sConfig_%s" % (kind, name)
		context = _field(r"&Com_IPdu%sContext_(\w+)" % kind, body, where, "context")
		if context.group(1) != name:
			raise model_com.ComError("%s: context 名字不匹配" % where)
		if kind == "Tx":
			first = _field(r"COM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\),\s*"
			               r"/\* FirstTime \*/", body, where, "FirstTime")
			cycle = _field(r"COM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\),\s*"
			               r"/\* CycleTime \*/", body, where, "CycleTime")
			configs[name] = {
				"first_time": int(first.group(1)),
				"cycle_time": int(cycle.group(1)),
			}
		else:
			first = _field(r"COM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\),\s*"
			               r"/\* FirstTimeout \*/", body, where, "FirstTimeout")
			timeout = _field(r"COM_CONVERT_MS_TO_MAIN_CYCLES\((\d+)u\),\s*"
			                 r"/\* Timeout \*/", body, where, "Timeout")
			configs[name] = {
				"first_timeout": int(first.group(1)),
				"timeout": int(timeout.group(1)),
			}
	return configs


def _parse_ipdu_list(cfg_c):
	body = _brace_body(cfg_c, "static const Com_IPduConfigType Com_IPduConfigs[] = {")
	entries = []
	for entry in _entries(body):
		name = _field(r'"([^"]+)"', entry, "Com_IPduConfigs", "name").group(1)
		where = "Com_IPduConfigs/%s" % name
		ptr = _field(r"Com_PduData_(\w+),\s*/\* ptr \*/", entry, where, "ptr")
		dyn = _field(r"(&(\w+)_dynLen|NULL),\s*/\* dynLen \*/",
		             entry, where, "dynLen")
		if dyn.group(1) != "NULL":
			raise model_com.ComError("%s: 当前模型不支持动态长度" % where)
		signals = _field(r"Com_IPduSignals_(\w+),\s*/\* signals \*/",
		                 entry, where, "signals")
		rx = _field(r"(&Com_IPduRxConfig_\w+|NULL),\s*/\* rxConfig \*/",
		            entry, where, "rxConfig")
		tx = _field(r"(&Com_IPduTxConfig_\w+|NULL),\s*/\* txConfig \*/",
		            entry, where, "txConfig")
		group = _field(r"(Com_IPdu\w+_GroupRefMask),", entry, where, "GroupRefMask")
		length = _field(r"sizeof\(Com_PduData_(\w+)\),\s*/\* length \*/",
		                entry, where, "length")
		num = _field(r"ARRAY_SIZE\(Com_IPduSignals_(\w+)\),\s*"
		             r"/\* numOfSignals \*/", entry, where, "numOfSignals")
		if not (ptr.group(1) == signals.group(1) == length.group(1) == num.group(1)):
			raise model_com.ComError("%s: ptr/signals/length/num 名字不一致" % where)
		entries.append({
			"name": name,
			"rx_config": None if rx.group(1) == "NULL" else
				rx.group(1)[len("&Com_IPduRxConfig_"):],
			"tx_config": None if tx.group(1) == "NULL" else
				tx.group(1)[len("&Com_IPduTxConfig_"):],
			"group_macro": group.group(1),
		})
	return entries


def _parse_signal_arrays(cfg_c):
	arrays = {}
	for matched in re.finditer(
			r"static const Com_SignalConfigType\* Com_IPduSignals_(\w+)\[\] = "
			r"\{(.*?)\n\};", cfg_c, re.S):
		arrays[matched.group(1)] = re.findall(r"COM_SID_(\w+)", matched.group(2))
	return arrays


def _parse_c(cfg_c):
	initial, substitution = _parse_initial_values(cfg_c)
	signal_configs = _parse_signal_configs(cfg_c)
	rx_signal_configs = _parse_signal_rx_configs(cfg_c)
	tx_ipdu_configs = _parse_ipdu_configs(cfg_c, "Tx")
	rx_ipdu_configs = _parse_ipdu_configs(cfg_c, "Rx")
	ipdus = _parse_ipdu_list(cfg_c)
	signal_arrays = _parse_signal_arrays(cfg_c)
	return {
		"initial": initial,
		"substitution": substitution,
		"signals": signal_configs,
		"rx_signal_configs": rx_signal_configs,
		"tx_ipdu_configs": tx_ipdu_configs,
		"rx_ipdu_configs": rx_ipdu_configs,
		"ipdus": ipdus,
		"signal_arrays": signal_arrays,
	}


def _find_signal_config(configs, name):
	for config in configs:
		if config["name"] == name:
			return config
	raise model_com.ComError("找不到信号配置 %s" % name)


def _build_networks(header_data, c_data):
	header_networks = header_data["networks"]
	header_by_name = {network["name"]: network for network in header_networks}
	c_ipdus = c_data["ipdus"]
	c_signal_arrays = c_data["signal_arrays"]
	c_signal_configs = c_data["signals"]
	c_rx_signal_configs = c_data["rx_signal_configs"]
	c_tx_ipdu_configs = c_data["tx_ipdu_configs"]
	c_rx_ipdu_configs = c_data["rx_ipdu_configs"]
	initial = c_data["initial"]
	substitution = c_data["substitution"]

	header_flat = []
	for network in header_networks:
		for message in network["messages"]:
			header_flat.append((network, message))
	if len(header_flat) != len(c_ipdus):
		raise model_com.ComError(
			"报文数量不一致：头文件 %d / C 数组 %d"
			% (len(header_flat), len(c_ipdus)))

	built = {}
	for index, (network, header_message) in enumerate(header_flat):
		ipdu = c_ipdus[index]
		where = "%s/%s" % (network["name"], ipdu["name"])
		if ipdu["name"] != header_message["name"]:
			raise model_com.ComError(
				"%s: 头文件报文 %s 与 Com_IPduConfigs[%d]=%s 不一致"
				% (where, header_message["name"], index, ipdu["name"]))
		expected_group = model_com.group_ref_mask_macro(header_message["name"])
		if ipdu["group_macro"] != expected_group:
			raise model_com.ComError("%s: 组掩码 %s 期望 %s"
			                         % (where, ipdu["group_macro"], expected_group))
		mapped_group = header_data["group_masks"].get(
			"Com_IPdu%s" % header_message["name"])
		if mapped_group != network["name"]:
			raise model_com.ComError(
				"%s: 头文件 %s 映射到组 %r，期望网络 %s"
				% (where, expected_group, mapped_group, network["name"]))
		expected_pdu_macro = model_com.com_macro(
			network["name"], header_message["name"])
		signal_names = c_signal_arrays.get(header_message["name"])
		if signal_names is None:
			raise model_com.ComError("%s: 没有 Com_IPduSignals_%s"
			                         % (where, header_message["name"]))
		header_signals = {signal["name"]: signal
		                  for signal in header_message["signals"]}
		if len(signal_names) != len(header_message["signals"]):
			raise model_com.ComError(
				"%s: 信号数量不一致：头文件 %d / C 数组 %d"
				% (where, len(header_message["signals"]), len(signal_names)))

		signals = []
		for signal_name in signal_names:
			config = _find_signal_config(c_signal_configs, signal_name)
			if config["message"] != header_message["name"]:
				raise model_com.ComError(
					"%s: 信号 %s 属于报文 %s，不在当前报文中"
					% (where, signal_name, config["message"]))
			if config["pdu_macro"] != expected_pdu_macro:
				raise model_com.ComError(
					"%s: 信号 %s 的 PduId=%s，期望 %s"
					% (where, signal_name, config["pdu_macro"], expected_pdu_macro))
			header_signal = header_signals.get(signal_name)
			if header_signal is None:
				raise model_com.ComError("%s: 头文件没有信号 %s" % (where, signal_name))
			start = config["byte"] * 8 + config["bit_position"]
			if (start, config["bit_size"], config["endian"]) != (
					header_signal["start"], header_signal["size"],
					header_signal["endian"]):
				raise model_com.ComError(
					"%s/%s: 位布局 C(%d,%d,%s) 与头文件(%d,%d,%s) 不一致"
					% (where, signal_name, start, config["bit_size"],
					   config["endian"], header_signal["start"],
					   header_signal["size"], header_signal["endian"]))
			if config["init_name"] != signal_name:
				raise model_com.ComError("%s/%s: initPtr 名字不匹配"
				                         % (where, signal_name))
			found_initial = initial.get(signal_name)
			if found_initial is None:
				raise model_com.ComError("%s/%s: 缺少 InitialValue"
				                         % (where, signal_name))
			initial_type, initial_value = found_initial
			expected_type = "uint%s_t" % model_com.base_type(config["bit_size"])
			if config["sign"] == "-":
				expected_type = "int%s_t" % model_com.base_type(config["bit_size"])
			if initial_type != expected_type:
				raise model_com.ComError(
					"%s/%s: InitialValue 类型 %s，期望 %s"
					% (where, signal_name, initial_type, expected_type))
			signal = {
				"name": signal_name,
				"start": start,
				"size": config["bit_size"],
				"endian": config["endian"],
				"sign": config["sign"],
				"initial": initial_value,
			}
			if header_message["direction"] == "RX":
				rx_config = c_rx_signal_configs.get(signal_name)
				if rx_config is None:
					raise model_com.ComError("%s/%s: 缺少 RX 信号配置"
					                         % (where, signal_name))
				if rx_config["substitution_name"] is not None:
					found_subst = substitution.get(rx_config["substitution_name"])
					if found_subst is None:
						raise model_com.ComError(
							"%s/%s: 缺少 TimeoutSubstitutionValue"
							% (where, signal_name))
					if found_subst[0] != expected_type:
						raise model_com.ComError(
							"%s/%s: 替换值类型 %s，期望 %s"
							% (where, signal_name, found_subst[0], expected_type))
					signal["substitution"] = found_subst[1]
				signal["timeout"] = rx_config["timeout"]
				signal["firstTimeout"] = rx_config["first_timeout"]
				signal["dataInvalidAction"] = rx_config["data_invalid_action"]
				signal["timeoutAction"] = rx_config["timeout_action"]
			signals.append(signal)

		if header_message["direction"] == "TX":
			timing = c_tx_ipdu_configs.get(header_message["name"])
			if timing is None:
				raise model_com.ComError("%s: 缺少 TX 报文时间配置" % where)
			message = {
				"name": header_message["name"],
				"id": header_message["id"],
				"dlc": header_message["dlc"],
				"direction": "TX",
				"cycleTime": timing["cycle_time"],
				"firstTime": timing["first_time"],
				"signals": signals,
			}
			if ipdu["rx_config"] is not None or ipdu["tx_config"] != header_message["name"]:
				raise model_com.ComError("%s: TX 报文的 IPdu config 指针不匹配" % where)
		else:
			timing = c_rx_ipdu_configs.get(header_message["name"])
			if timing is None:
				raise model_com.ComError("%s: 缺少 RX 报文时间配置" % where)
			message = {
				"name": header_message["name"],
				"id": header_message["id"],
				"dlc": header_message["dlc"],
				"direction": "RX",
				"timeout": timing["timeout"],
				"firstTimeout": timing["first_timeout"],
				"signals": signals,
			}
			if ipdu["tx_config"] is not None or ipdu["rx_config"] != header_message["name"]:
				raise model_com.ComError("%s: RX 报文的 IPdu config 指针不匹配" % where)
		if header_message["name"] in built:
			raise model_com.ComError("%s: C 侧报文名重复" % where)
		built[header_message["name"]] = message

	networks = []
	for network in header_networks:
		messages = [built[message["name"]] for message in network["messages"]]
		networks.append({
			"name": network["name"],
			"type": network["type"],
			"index": network["index"],
			"groupId": network["groupId"],
			"messages": messages,
		})
	return networks


def _check_inline(inline, data):
	networks = {network["name"]: network for network in data["networks"]}
	for inline_network in inline.get("networks") or []:
		inline_messages = inline_network.get("messages") or []
		if not inline_messages:
			continue
		network = networks.get(inline_network.get("name"))
		if network is None:
			raise model_com.ComError(
				"Com.json 网络 %s 在 Com_Cfg 里不存在" % inline_network.get("name"))
		me = inline_network.get("me")
		by_name = {message["name"]: message for message in network["messages"]}
		for inline_message in inline_messages:
			message = by_name.get(inline_message.get("name"))
			if message is None:
				raise model_com.ComError(
					"Com.json 报文 %s 在 Com_Cfg 里不存在" % inline_message.get("name"))
			direction = "TX" if inline_message.get("node") == me else "RX"
			if (message["id"], message["dlc"], message["direction"]) != (
					int(inline_message.get("id")), int(inline_message.get("dlc")),
					direction):
				raise model_com.ComError(
					"Com.json 报文 %s 的 id/dlc/dir 与 Com_Cfg 不一致"
					% message["name"])
			if direction == "TX":
				if (message.get("cycleTime", 0), message.get("firstTime", 0)) != (
						int(inline_message.get("CycleTime", 0)),
						int(inline_message.get("FirstTime", 0))):
					raise model_com.ComError(
						"Com.json 报文 %s 的 CycleTime/FirstTime 与 Com_Cfg 不一致"
						% message["name"])
			else:
				if (message.get("timeout", 0), message.get("firstTimeout", 0)) != (
						int(inline_message.get("Timeout", 0)),
						int(inline_message.get("FirstTimeout", 0))):
					raise model_com.ComError(
						"Com.json 报文 %s 的 Timeout/FirstTimeout 与 Com_Cfg 不一致"
						% message["name"])
			signals = {signal["name"]: signal for signal in message["signals"]}
			for inline_signal in inline_message.get("signals") or []:
				signal = signals.get(inline_signal.get("name"))
				if signal is None:
					raise model_com.ComError(
						"Com.json 信号 %s/%s 在 Com_Cfg 里不存在"
						% (message["name"], inline_signal.get("name")))
				initial = inline_signal.get("InitialValue")
				if initial is None:
					initial = inline_signal.get("InitValue", 0)
				initial = 0 if initial is None else int(initial)
				if (signal["start"], signal["size"], signal["endian"],
						signal["sign"], signal["initial"]) != (
							int(inline_signal.get("start")),
							int(inline_signal.get("size")),
							inline_signal.get("endian", "little").lower(),
							inline_signal.get("sign", "+"),
							initial):
					raise model_com.ComError(
						"Com.json 信号 %s/%s 的布局/初值与 Com_Cfg 不一致"
						% (message["name"], signal["name"]))
				if direction == "RX":
					if (signal.get("timeout", 0), signal.get("firstTimeout", 0),
							signal.get("timeoutAction", "NONE"),
							signal.get("dataInvalidAction", "NOTIFY"),
							signal.get("substitution")) != (
								int(inline_signal.get("Timeout", 0)),
								int(inline_signal.get("FirstTimeout", 0)),
								inline_signal.get("RxDataTimeoutAction", "NONE"),
								inline_signal.get("DataInvalidAction", "NOTIFY"),
								inline_signal.get("TimeoutSubstitutionValue")):
						raise model_com.ComError(
							"Com.json 信号 %s/%s 的超时参数与 Com_Cfg 不一致"
							% (message["name"], signal["name"]))


def extract(cfg_c_text, cfg_h_text, inline_json=None):
	"""从入库 C/h 文本提取普通 dict；不读写文件。"""
	header_data = _parse_header(cfg_h_text)
	c_data = _parse_c(cfg_c_text)
	networks = _build_networks(header_data, c_data)
	data = {
		"mainFunctionPeriod": header_data["mainFunctionPeriod"],
		"usePbConfig": header_data["usePbConfig"],
		"networks": networks,
	}
	if inline_json is not None:
		_check_inline(inline_json, data)
	return data
