# -*- coding: utf-8 -*-
"""新配置工具：PduR 层数据模型（路由表）。

一张表跑完全部路由：
- 每条路由 = 发起方端点（src）+ 目的方端点数组（当前 1 个）；
- 端点 = 模块 + 模块侧 PDU 号 + 该模块的 API 表（API 表由渲染器固定生成）；
- 确认方向永远"往上游走"，所以 `txConfirmation` 用 src 端点。

路由编号（= 数组下标 = `pathId`）必须连续 0..N-1；前 `manualPaths` 条属于
手工段（诊断/NM/测试），其余属于通信矩阵段。
"""

import re

import yaml

PDUR_MODULES = {
	"CANIF": "PduR_CanIfApi",
	"CANTP": "PduR_CanTpApi",
	"CANNM": "PduR_CanNmApi",
	"COM": "PduR_ComApi",
	"DCM": "PduR_DcmApi",
}

MANUAL_PATHS_MACRO = "PDUR_MANUAL_PATHS"
MATRIX_PATHS_MACRO = "PDUR_CAN1_PATHS"
TOTAL_PATHS_MACRO = "PDUR_NUM_ROUTING_PATHS"


class PduRError(Exception):
	pass


class Endpoint(object):
	def __init__(self, raw, line):
		self.module = _str(raw, "module", line).upper()
		if self.module not in PDUR_MODULES:
			raise PduRError("%s: 未知模块 %r" % (line, self.module))
		self.pdu = _pdu(raw.get("pdu"), line)

	def api(self):
		return PDUR_MODULES[self.module]


class Route(object):
	def __init__(self, raw, line):
		self.id = _int(raw, "id", line)
		self.macro = raw.get("macro")
		self.doc = raw.get("doc")
		self.src = Endpoint(raw.get("src") or {}, str(line) + ".src")
		dests = raw.get("dests") or []
		if not dests:
			raise PduRError("%s: 缺少 dests" % line)
		if len(dests) > 1:
			raise PduRError("%s: 当前只支持单目的路由" % line)
		self.dests = [Endpoint(item, str(line) + ".dest") for item in dests]


class PduRModel(object):
	def __init__(self, routes, manual_paths, source=""):
		self.routes = routes
		self.manual_paths = manual_paths
		self.source = source

	def validate(self):
		ids = [route.id for route in self.routes]
		if ids != list(range(len(ids))):
			raise PduRError("路由编号必须连续 0..N-1，实际 %s" % ids)
		if not (0 <= self.manual_paths <= len(self.routes)):
			raise PduRError("manualPaths 超出路由总数")
		macros = [route.macro for route in self.routes if route.macro]
		if len(macros) != len(set(macros)):
			raise PduRError("路由宏名重复")

	def modules(self):
		modules = set()
		for route in self.routes:
			modules.add(route.src.module)
			for dest in route.dests:
				modules.add(dest.module)
		return modules


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict):
		raise PduRError("%s: 顶层应为映射" % path)
	routes = [Route(item, i) for i, item in enumerate(raw.get("routes") or [])]
	return PduRModel(routes, int(raw.get("manualPaths", 0)), source=path)


def to_yaml(model):
	lines = [
		"# PduR 层配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 PduR_Cfg.c/h；不要手改生成物。",
		"# 路由编号 = C 数组下标 = pathId，必须连续。",
		"# 端点字段：",
		"#   module  CANIF / CANTP / CANNM / COM / DCM",
		"#   pdu     模块侧 PDU 号（数字 0 = 该模块通道 0；或宏名，如 CANIF_TX_COM_TEST）",
		"# 确认方向永远往上游（txConfirmation 用 src 端点），无需单独配置。",
		"manualPaths: %d" % model.manual_paths,
		"routes:",
	]
	for route in model.routes:
		lines.append("  - id: %d" % route.id)
		if route.macro:
			lines.append("    macro: %s" % route.macro)
		if route.doc:
			lines.append("    doc: %s" % _scalar(route.doc))
		lines.append("    src: {module: %s, pdu: %s}"
		             % (route.src.module, _pdu_yaml(route.src.pdu)))
		lines.append("    dests:")
		for dest in route.dests:
			lines.append("      - {module: %s, pdu: %s}"
			             % (dest.module, _pdu_yaml(dest.pdu)))
	return "\n".join(lines) + "\n"


# ============================ [ 从入库配置反向提取 ] ============================

MACRO_RE = re.compile(r"#define\s+(PDUR_\w+)\s+\((\d+)u\)")
COMMENT_RE = re.compile(r"/\*.*?\*/", re.S)


def strip_comments(text):
	return COMMENT_RE.sub("", text)


def _collect_doc(lines, index):
	block = []
	i = index - 1
	while i >= 0:
		stripped = lines[i].strip()
		if stripped.startswith("/**") or stripped.startswith("*") or stripped.startswith("*/"):
			block.append(stripped)
			i -= 1
			continue
		break
	if not block:
		return None
	texts = []
	for line in reversed(block):
		line = re.sub(r"^/\*\*", "", line)
		line = re.sub(r"\*/$", "", line)
		line = re.sub(r"^\*\s?", "", line).strip()
		if not line:
			continue
		texts.append(line)
	for text in texts:
		if text.startswith("@brief"):
			return text[len("@brief"):].strip()
	return None


def extract(cfg_c_text, cfg_h_text):
	lines = cfg_h_text.splitlines()
	macros = {}
	for i, line in enumerate(lines):
		matched = MACRO_RE.search(line.strip())
		if not matched:
			continue
		name, number = matched.group(1), int(matched.group(2))
		if name in (MANUAL_PATHS_MACRO, MATRIX_PATHS_MACRO, TOTAL_PATHS_MACRO):
			continue
		macros[number] = (name, _collect_doc(lines, i))

	manual_paths = int(re.search(
		r"#define\s+%s\s+\((\d+)u\)" % MANUAL_PATHS_MACRO, cfg_h_text).group(1))

	src_block = re.search(r"PduR_SrcPdu\[[^\]]*\]\s*=\s*\{(.*?)\n\};",
	                      cfg_c_text, re.S).group(1)
	dst_block = re.search(r"PduR_DstPdu\[[^\]]*\]\[[^\]]*\]\s*=\s*\{(.*?)\n\};",
	                      cfg_c_text, re.S).group(1)

	endpoint_re = re.compile(
		r"\{\s*PDUR_MODULE_(\w+),\s*([^,}]+?),\s*&PduR_(\w+)Api\s*\}")
	srcs = endpoint_re.findall(strip_comments(src_block))
	dsts = endpoint_re.findall(strip_comments(dst_block))
	if len(srcs) != len(dsts):
		raise PduRError("SrcPdu/DstPdu 条数不一致：%d/%d" % (len(srcs), len(dsts)))
	if sorted(macros) != list(range(len(srcs))):
		raise PduRError("路由宏编号与端点条数不一致")

	routes = []
	for index, (src, dst) in enumerate(zip(srcs, dsts)):
		src_module, src_pdu, src_api = src
		dst_module, dst_pdu, dst_api = dst
		if src_api != PDUR_MODULES[src_module].replace("PduR_", "").replace("Api", ""):
			raise PduRError("路由 %d 的 Src API 表与模块不匹配" % index)
		if dst_api != PDUR_MODULES[dst_module].replace("PduR_", "").replace("Api", ""):
			raise PduRError("路由 %d 的 Dest API 表与模块不匹配" % index)
		macro, doc = macros[index]
		routes.append({
			"id": index,
			"macro": macro,
			"doc": doc,
			"src": {"module": src_module, "pdu": _parse_pdu(src_pdu)},
			"dests": [{"module": dst_module, "pdu": _parse_pdu(dst_pdu)}],
		})
	return {"routes": routes, "manualPaths": manual_paths}


def from_extracted(data):
	return PduRModel([Route(item, i) for i, item in enumerate(data["routes"])],
	                 data["manualPaths"])


def _pdu(value, line):
	if isinstance(value, int):
		return value
	if isinstance(value, str):
		text = value.strip()
		if re.match(r"^[A-Z][A-Z0-9_]+$", text):
			return text
		try:
			return int(text, 0)
		except ValueError:
			raise PduRError("%s: 无法解析 PDU 号 %r" % (line, value))
	raise PduRError("%s: PDU 号类型不支持：%r" % (line, value))


def _parse_pdu(expr):
	expr = expr.strip()
	matched = re.search(r"([A-Z][A-Z0-9_]+)$", expr)
	if matched and not expr.startswith("0"):
		return matched.group(1)
	number = re.search(r"(\d+)u?", expr)
	if not number:
		raise PduRError("无法解析 PDU 号：%r" % expr)
	return int(number.group(1))


def _pdu_yaml(pdu):
	return "0" if isinstance(pdu, int) and pdu == 0 else (
		str(pdu) if isinstance(pdu, int) else pdu)


def _scalar(text):
	escaped = text.replace("\\", "\\\\").replace('"', '\\"')
	return '"%s"' % escaped


def _int(raw, key, line, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise PduRError("%s: 缺少整数 %s" % (line, key))
		return default
	return int(raw[key])


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise PduRError("%s: 缺少字符串 %s" % (line, key))
	return raw[key]
