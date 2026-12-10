# -*- coding: utf-8 -*-
"""新配置工具：CanIf 层数据模型（YAML 真源）。

范围（第一纵切）：
- CAN1 的 34 条 RX（旧链路从 can1.dbc 生成，DBC 已不在库，只能从入库配置反向提取）；
- 全部 TX PDU（13 条；CAN0 手写部分与 CAN1 生成部分都进模型）；
- 编号起点/总数（CANIF_RX_PDU_NUM、CANIF_RX_CAN1_NUM）。

CAN0 的 RX 表暂留手写（M14 的区间掩码项，与 CAN1 的逐条精确项性质不同），
后续纵切再收进模型。
"""

import re

import yaml

from tools.new_config_tool import model as can_model

MARK_BEGIN = "/* @generated BEGIN: CAN1 real matrix */"
MARK_END = "/* @generated END: CAN1 real matrix */"
TX_BEGIN = "/* @generated BEGIN: CanIf TX PDUs */"
TX_END = "/* @generated END: CanIf TX PDUs */"


class CanIfError(Exception):
	pass


class RxPdu(object):
	def __init__(self, raw, line):
		self.macro = _str(raw, "macro", line)
		self.pdu_id = _int(raw, "pduId", line)
		self.can_id = _int(raw, "canid", line)
		self.mask = _int(raw, "mask", line)
		self.hoh = _int(raw, "hoh", line)
		self.rx_ind = _str(raw, "rxInd", line)          # 函数名（App_* 或 shim）
		self.pdur_macro = raw.get("pdurMacro")          # shim 内的 PduR 宏
		self.name = _str(raw, "name", line)             # 短名（用于 shim 命名）

	def is_generated(self):
		return self.pdur_macro is not None


class TxPdu(object):
	def __init__(self, raw, line):
		self.macro = _str(raw, "macro", line)
		self.pdu_id = _int(raw, "pduId", line)
		self.can_id = _int(raw, "canid", line)
		self.hoh = _int(raw, "hoh", line)
		self.controller = _int(raw, "controller", line)
		self.confirm = _str(raw, "txConfirm", line)     # 函数名（App_*/CanIfCfg_*）
		self.pdur_macro = raw.get("pdurMacro")          # 仅 CAN1 的 PduR 转发
		self.dbc_name = raw.get("dbc")                  # 注释里用的 DBC 报文名
		self.short = raw.get("short")                   # CAN1 shim 后缀


class CanIfModel(object):
	def __init__(self, rx_can1, tx_pdus, rx_num, source=""):
		self.rx_can1 = rx_can1
		self.tx_pdus = tx_pdus
		self.rx_num = rx_num
		self.source = source

	def validate(self):
		# CAN1 RX：编号唯一、canid 升序、自身落在掩码区间内
		seen = set()
		previous = -1
		for pdu in self.rx_can1:
			if pdu.pdu_id in seen:
				raise CanIfError("RX 编号重复：%d" % pdu.pdu_id)
			seen.add(pdu.pdu_id)
			if pdu.can_id <= previous:
				raise CanIfError("RX 表未按 canid 升序：%s" % pdu.macro)
			previous = pdu.can_id
			if (pdu.can_id & pdu.mask) != pdu.can_id:
				raise CanIfError("RX %s 不在自己的掩码区间内（canid & mask != canid）"
				                 % pdu.macro)

		# TX：编号连续 0..N-1，hoh 连续
		ids = sorted(pdu.pdu_id for pdu in self.tx_pdus)
		if ids != list(range(len(ids))):
			raise CanIfError("TX 编号必须连续 0..N-1，实际 %s" % ids)
		hohs = sorted(pdu.hoh for pdu in self.tx_pdus)
		if hohs != list(range(len(hohs))):
			raise CanIfError("TX hoh 必须连续 0..N-1（与 CanHw_Hohs 同号），实际 %s" % hohs)

	def validate_against_can(self, can_yaml_path):
		"""跨层断言：TX 的 hoh/canid/controller 必须与 Can 层的 HTH 表一致。"""
		can = can_model.load(can_yaml_path)
		hth = {index: row for index, row in enumerate(can.hth_table()) if row is not None}
		for pdu in self.tx_pdus:
			row = hth.get(pdu.hoh)
			if row is None:
				raise CanIfError("TX %s 的 hoh=%d 在 Can 层 HTH 表里不存在"
				                 % (pdu.macro, pdu.hoh))
			controller, mb, can_id, _dlc = row
			if (controller, can_id) != (pdu.controller, pdu.can_id):
				raise CanIfError(
					"TX %s 与 Can 层 HTH 不一致：hoh=%d 要求 CAN%d 0x%X，配置为 CAN%d 0x%X"
					% (pdu.macro, pdu.hoh, controller, can_id, pdu.controller, pdu.can_id))


def load(path):
	with open(path, encoding="utf-8") as stream:
		raw = yaml.safe_load(stream)
	if not isinstance(raw, dict):
		raise CanIfError("%s: 顶层应为映射" % path)
	rx = [RxPdu(item, i) for i, item in enumerate(raw.get("rxCan1") or [])]
	tx = [TxPdu(item, i) for i, item in enumerate(raw.get("tx") or [])]
	loaded = CanIfModel(rx, tx, int(raw.get("rxPduNum", 0)), source=path)
	return loaded


def to_yaml(loaded):
	lines = [
		"# CanIf 层配置（真源）。",
		"#",
		"# 由 tools/new_config_tool 生成 CanIf_Cfg.c/h 的 @generated 区块。",
		"# 注意：CAN1 的 RX 表原本由 can1.dbc 生成，DBC 不在库；这里是从入库配置反向",
		"#       提取后的等价数据。后续接矩阵更新时，改这里即可。",
		"#",
		"# 字段：",
		"#   macro        CanIf RX PDU 宏名 / TX PDU 宏名",
		"#   pduId        编号（RX 从 rxPduIdBase 起；TX 必须 0..N-1 连续）",
		"#   canid/mask   RX 软件过滤；mask 是 29 位或 11 位原值（不是硬件移位值）",
		"#   hoh          RX：来源邮箱号（Mirror/诊断用）；TX：HTH 编号（与 Can 层同号）",
		"#   rxInd/txConfirm  上层回调函数名",
		"#   pdurMacro    该条走 PduR 时的路由宏（同时决定是否生成 shim）",
		"#   dbc/short    仅 TX：注释里的 DBC 名与 shim 后缀",
		"rxPduNum: %d" % loaded.rx_num,
		"",
		"rxCan1:",
	]
	for pdu in loaded.rx_can1:
		lines.append("  - macro: %s" % pdu.macro)
		lines.append("    name: %s" % pdu.name)
		lines.append("    pduId: %d" % pdu.pdu_id)
		lines.append("    canid: 0x%08X" % pdu.can_id)
		lines.append("    mask: 0x%08X" % pdu.mask)
		lines.append("    hoh: %d" % pdu.hoh)
		lines.append("    rxInd: %s" % pdu.rx_ind)
		if pdu.pdur_macro:
			lines.append("    pdurMacro: %s" % pdu.pdur_macro)
	lines.append("")
	lines.append("tx:")
	for pdu in loaded.tx_pdus:
		lines.append("  - macro: %s" % pdu.macro)
		lines.append("    pduId: %d" % pdu.pdu_id)
		lines.append("    canid: 0x%X" % pdu.can_id)
		lines.append("    hoh: %d" % pdu.hoh)
		lines.append("    controller: %d" % pdu.controller)
		lines.append("    txConfirm: %s" % pdu.confirm)
		if pdu.pdur_macro:
			lines.append("    pdurMacro: %s" % pdu.pdur_macro)
		if pdu.dbc_name:
			lines.append("    dbc: %s" % pdu.dbc_name)
		if pdu.short:
			lines.append("    short: %s" % pdu.short)
	return "\n".join(lines) + "\n"


# ── 基础类型 ──

def _int(raw, key, line, default=None):
	if key not in raw or raw[key] is None:
		if default is None:
			raise CanIfError("%s: 缺少整数 %s" % (line, key))
		return default
	value = raw[key]
	if isinstance(value, str):
		return int(value, 0)
	return int(value)


def _str(raw, key, line):
	if key not in raw or not isinstance(raw[key], str):
		raise CanIfError("%s: 缺少字符串 %s" % (line, key))
	return raw[key]
