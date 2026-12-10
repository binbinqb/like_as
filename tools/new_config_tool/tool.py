# -*- coding: utf-8 -*-
"""新配置工具入口（纵切：CAN / CanIf / PduR / CanSM / CanTp / CanTrcv / Com）。

用法：
	python tools/new_config_tool/tool.py check
	python tools/new_config_tool/tool.py migrate
	python tools/new_config_tool/tool.py compare
	python tools/new_config_tool/tool.py generate --out <Can_Cfg.c>

	python tools/new_config_tool/tool.py canif-migrate
	python tools/new_config_tool/tool.py canif-check
	python tools/new_config_tool/tool.py canif-compare
	python tools/new_config_tool/tool.py canif-generate [--write]

	python tools/new_config_tool/tool.py com-migrate
	python tools/new_config_tool/tool.py com-check
	python tools/new_config_tool/tool.py com-compare
	python tools/new_config_tool/tool.py com-generate [--out DIR] [--write]

设计约束：
- 只读写本工具自己的 yaml 真源与生成物；不依赖 tools/config、tools/generator 旧代码。
- migrate/compare 只用于迁移期：从入库配置反推真源，并逐字段证明无损。
"""

import argparse
import json
import os
import re
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
	sys.path.insert(0, _HERE)

ROOT = os.path.dirname(os.path.dirname(_HERE))
if ROOT not in sys.path:
	sys.path.insert(0, ROOT)

import canif_legacy  # noqa: E402
import com_legacy  # noqa: E402
import model_cansm  # noqa: E402
import model_cantp  # noqa: E402
import model_com  # noqa: E402
import model_pdur  # noqa: E402
import model_cantrcv  # noqa: E402
import model  # noqa: E402
import model_canif  # noqa: E402
import render_can  # noqa: E402
import render_canif  # noqa: E402
import render_cansm  # noqa: E402
import render_cantp  # noqa: E402
import render_com  # noqa: E402
import render_pdur  # noqa: E402
import render_cantrcv  # noqa: E402
from tools.common.project import project_dir  # noqa: E402

PROJECT = project_dir()

DEFAULT_YAML = os.path.join(PROJECT, "config", "can.yaml")
DEFAULT_C = os.path.join(PROJECT, "config", "Can_Cfg.c")
LEGACY_JSON = os.path.join(PROJECT, "config", "Can", "Can.json")
HOH_HEADER = os.path.join(PROJECT, "config", "Can_HwCfg.h")

CANIF_YAML = os.path.join(PROJECT, "config", "canif.yaml")
CANIF_C = os.path.join(PROJECT, "config", "CanIf_Cfg.c")
CANIF_H = os.path.join(PROJECT, "config", "CanIf_Cfg.h")

CANTRCV_YAML = os.path.join(PROJECT, "config", "cantrcv.yaml")
CANTRCV_C = os.path.join(PROJECT, "config", "CanTrcv_Cfg.c")
CANTRCV_H = os.path.join(PROJECT, "config", "CanTrcv_Cfg.h")

CANTP_YAML = os.path.join(PROJECT, "config", "cantp.yaml")
CANTP_H = os.path.join(PROJECT, "config", "CanTp_Cfg.h")
CANTP_C = os.path.join(PROJECT, "config", "CanTp_Cfg.c")
CANTP_BOOT_C = os.path.join(PROJECT, "boot", "config", "CanTp_Cfg.c")

CANSM_YAML = os.path.join(PROJECT, "config", "cansm.yaml")
CANSM_C = os.path.join(PROJECT, "app", "config", "CanSM_Cfg.c")
CANSM_H = os.path.join(PROJECT, "app", "config", "CanSM_Cfg.h")
PDUR_CFG_H = os.path.join(PROJECT, "config", "PduR_Cfg.h")
PDUR_YAML = os.path.join(PROJECT, "config", "pduR.yaml")
PDUR_C = os.path.join(PROJECT, "config", "PduR_Cfg.c")
PDUR_H = os.path.join(PROJECT, "config", "PduR_Cfg.h")
DIO_CFG_H = os.path.join(PROJECT, "config", "Dio_Cfg.h")
CAN_HW_CFG = os.path.join(PROJECT, "config", "Can_HwCfg.h")

COM_YAML = os.path.join(PROJECT, "config", "com.yaml")
COM_C = os.path.join(PROJECT, "config", "Com_Cfg.c")
COM_H = os.path.join(PROJECT, "config", "Com_Cfg.h")
COM_INLINE_JSON = os.path.join(PROJECT, "config", "Com", "Com.json")
COMM_CFG_C = os.path.join(PROJECT, "app", "config", "ComM_Cfg.c")


# ============================ [ CAN 层 ] ============================

def hoh_count():
	"""从 Can_HwCfg.h 读 CAN_HW_HOH_NUM（HTH 表的静态维度）。"""
	with open(HOH_HEADER, encoding="utf-8") as stream:
		matched = re.search(r"#define\s+CAN_HW_HOH_NUM\s+\((\d+)u\)", stream.read())
	if not matched:
		raise SystemExit("Can_HwCfg.h 里找不到 CAN_HW_HOH_NUM")
	return int(matched.group(1))


def cmd_check(args):
	loaded = model.load(args.yaml)
	loaded.validate(hoh_count())
	print("check: OK（%d 通道，%d 邮箱，%d HTH）" % (
		len(loaded.channels),
		sum(len(ch.mailboxes) for ch in loaded.channels),
		len(loaded.hth_table())))
	return 0


def cmd_migrate(args):
	legacy = model.load_legacy_json(args.json)
	legacy.validate(hoh_count())
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model.to_yaml(legacy))
	print("migrate: %s -> %s" % (args.json, args.yaml))
	return 0


def cmd_generate(args):
	loaded = model.load(args.yaml)
	loaded.validate(hoh_count())
	text = render_can.render(loaded)
	if args.out:
		with open(args.out, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
		print("generate: %s" % args.out)
	else:
		sys.stdout.write(text)
	return 0


def cmd_compare(args):
	current = model.load(args.yaml)
	legacy = model.load_legacy_json(args.legacy)
	current.validate(hoh_count())
	legacy.validate(hoh_count())

	failures = 0

	def check(ok, what):
		nonlocal failures
		if not ok:
			failures += 1
			print("  [FAIL] %s" % what)

	check(len(current.channels) == len(legacy.channels), "通道数一致")
	for left, right in zip(current.channels, legacy.channels):
		check(left.index == right.index, "通道 %d 索引" % left.index)
		check(len(left.mailboxes) == len(right.mailboxes), "通道 %d 邮箱数" % left.index)
		for box_a, box_b in zip(left.mailboxes, right.mailboxes):
			same = (box_a.mb, box_a.name, box_a.can_id, box_a.ext, box_a.dir,
			        box_a.mask, box_a.len, box_a.dlc, box_a.int_enable,
			        box_a.hth, box_a.pf) == \
			       (box_b.mb, box_b.name, box_b.can_id, box_b.ext, box_b.dir,
			        box_b.mask, box_b.len, box_b.dlc, box_b.int_enable,
			        box_b.hth, box_b.pf)
			check(same, "通道 %d mb%d 字段" % (left.index, box_a.mb))

	print("compare: %s" % ("OK（逐字段一致）" if failures == 0 else "%d 项不一致" % failures))
	return 0 if failures == 0 else 1


# ============================ [ CanIf 层 ] ============================

def _tx_names(loaded):
	"""hoh → (mb, 报文名)：从 Can 层 HTH 表与 TX 邮箱解析。"""
	can = model.load(DEFAULT_YAML)
	hth = {}
	for row in can.hth_table():
		if row is not None:
			hth[row[0]] = row
	names = {}
	for channel in can.channels:
		for box in channel.mailboxes:
			if box.is_tx and box.hth is not None and box.hth in hth:
				names[box.hth] = (box.mb, box.name)
	return names


def _rx_mailbox_names(model):
	"""(controller, mb) → 报文名，用于 CAN0 RX 表注释。"""
	names = {}
	for channel in model.channels:
		for box in channel.mailboxes:
			names[(channel.index, box.mb)] = box.name
	return names


def _inject(path, begin, end, body):
	"""把 begin..end 之间的内容替换为 body。

	@note 顺便吃掉紧跟在 end marker 后面的那一个换行，再统一补一个 ——
	      否则每次生成都会多出一行空行，生成物不幂等。
	"""
	with open(path, encoding="utf-8") as stream:
		text = stream.read()
	a = text.index(begin)
	b = text.index(end, a) + len(end)
	if "\n" == text[b:b + 1]:
		b += 1
	with open(path, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(text[:a] + body.rstrip("\n") + "\n" + text[b:])


def cmd_canif_migrate(args):
	data = canif_legacy.extract(CANIF_C, CANIF_H, CAN_HW_CFG)
	loaded = canif_legacy.to_model(data)
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_canif.to_yaml(loaded))
	print("canif-migrate: RX 宏 %d + CAN0 RX %d + CAN1 RX %d + TX %d + shim %d -> %s"
	      % (len(loaded.rx_macros), len(loaded.rx_can0), len(loaded.rx_can1),
	         len(loaded.tx_pdus), len(loaded.callbacks), args.yaml))
	return 0


def cmd_canif_check(args):
	loaded = model_canif.load(args.yaml)
	loaded.validate()
	loaded.validate_against_can(DEFAULT_YAML)
	print("canif-check: OK（RX 宏 %d、CAN0 RX %d、CAN1 RX %d、TX %d、shim %d、RX 总数 %d）"
	      % (len(loaded.rx_macros), len(loaded.rx_can0), len(loaded.rx_can1),
	         len(loaded.tx_pdus), len(loaded.callbacks), loaded.rx_num))
	return 0


def _parse_rendered_c(text):
	"""把渲染出的 C 区块解析回元组，用于 compare。"""
	clean = canif_legacy.strip_comments(text)
	entries = []
	for fn, macro, canid, mask, hoh in canif_legacy.RX_ENTRY_RE.findall(clean):
		entries.append((fn, macro,
		                canif_legacy._resolve_token(str(canid), {}, "rendered"),
		                canif_legacy._resolve_token(str(mask), {}, "rendered"),
		                int(str(hoh))))
	return entries


def cmd_canif_compare(args):
	loaded = model_canif.load(args.yaml)
	loaded.validate()
	rendered = render_canif.render_c(loaded)
	entries = _parse_rendered_c(rendered)

	failures = 0
	if len(entries) != len(loaded.rx_can1):
		print("  [FAIL] RX 条数：渲染 %d / 模型 %d" % (len(entries), len(loaded.rx_can1)))
		failures += 1
	for got, want in zip(entries, loaded.rx_can1):
		expected = (want.rx_ind, want.macro, want.can_id, want.mask, want.hoh)
		if got != expected:
			failures += 1
			print("  [FAIL] RX %s：渲染 %r / 模型 %r" % (want.macro, got, expected))

	# TX：渲染→解析
	names = _tx_names(loaded)
	rendered_tx = render_canif.render_tx(loaded, names)
	tx_clean = canif_legacy.strip_comments(rendered_tx)
	tx_entries = []
	for fn, macro, canid, p_canid, hoh, controller in canif_legacy.TX_ENTRY_RE.findall(tx_clean):
		tx_entries.append((fn, macro, int(str(canid), 16), int(str(hoh)), int(str(controller))))
	want_tx = [(pdu.confirm, pdu.macro, pdu.can_id, pdu.hoh, pdu.controller)
	           for pdu in loaded.tx_pdus]
	if tx_entries != want_tx:
		failures += 1
		print("  [FAIL] TX 表不一致：渲染 %d 条 / 模型 %d 条"
		      % (len(tx_entries), len(want_tx)))

	# CAN0 区块：shim 名 + 表项渲染回读
	can = model.load(DEFAULT_YAML)
	rendered0 = render_canif.render_can0(loaded, _rx_mailbox_names(can))
	parsed_cbs = re.findall(r"static void (CanIfCfg_\w+)\(", rendered0)
	want_cbs = [cb.name for cb in loaded.callbacks]
	if parsed_cbs != want_cbs:
		failures += 1
		print("  [FAIL] CAN0 shim 列表不一致：%r / %r" % (parsed_cbs, want_cbs))
	entries0 = _parse_rendered_c(rendered0)
	want0 = [(pdu.rx_ind, pdu.macro, pdu.can_id, pdu.mask, pdu.hoh)
	         for pdu in loaded.rx_can0]
	if entries0 != want0:
		failures += 1
		print("  [FAIL] CAN0 RX 表渲染回读与模型不一致")

	# 头文件：整文件生成后的编号宏集合
	header = render_canif.render_header_full(loaded, names, len(can.channels))
	rx_found = dict((macro, int(num)) for macro, num in
	                re.findall(r"#define (CANIF_RX_\w+)\s+\((\d+)u\)", header))
	want_rx = dict((macro.macro, macro.pdu_id) for macro in loaded.rx_macros)
	want_rx.update(dict((pdu.macro, pdu.pdu_id) for pdu in loaded.rx_can1))
	want_rx["CANIF_RX_PDU_NUM"] = loaded.rx_num
	want_rx["CANIF_RX_CAN1_NUM"] = len(loaded.rx_can1)
	for macro, number in want_rx.items():
		if rx_found.get(macro) != number:
			failures += 1
			print("  [FAIL] 头文件 RX 宏 %s 编号不一致" % macro)

	tx_found = dict((macro, int(num)) for macro, num in
	                re.findall(r"#define (CANIF_TX_\w+)\s+\((\d+)u\)", header))
	want_tx_macros = dict((pdu.macro, pdu.pdu_id) for pdu in loaded.tx_pdus)
	want_tx_macros["CANIF_TX_PDU_NUM"] = len(loaded.tx_pdus)
	for macro, number in want_tx_macros.items():
		if tx_found.get(macro) != number:
			failures += 1
			print("  [FAIL] 头文件 TX 宏 %s 编号不一致" % macro)

	if "#define CANIF_MAIN_FUNCTION_PERIOD  (%du)" % loaded.options.main_function_period not in header:
		failures += 1
		print("  [FAIL] 头文件周期宏不一致")

	print("canif-compare: %s" % ("OK（渲染回读与模型一致）" if failures == 0
	                             else "%d 项不一致" % failures))
	return 0 if failures == 0 else 1


def cmd_canif_generate(args):
	loaded = model_canif.load(args.yaml)
	loaded.validate()
	loaded.validate_against_can(DEFAULT_YAML)
	can = model.load(DEFAULT_YAML)
	names = _tx_names(loaded)
	header = render_canif.render_header_full(loaded, names, len(can.channels))
	can0_block = render_canif.render_can0(loaded, _rx_mailbox_names(can))
	c_block = render_canif.render_c(loaded)
	tx_block = render_canif.render_tx(loaded, names)

	if not args.write:
		print("canif-generate: 预览（RX 宏 %d / CAN0 RX %d + CAN1 RX %d / TX %d）；"
		      "加 --write 才落盘"
		      % (len(loaded.rx_macros), len(loaded.rx_can0), len(loaded.rx_can1),
		         len(loaded.tx_pdus)))
		return 0

	with open(CANIF_H, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(header)
	_inject(CANIF_C, model_canif.CAN0_BEGIN, model_canif.CAN0_END, can0_block)
	_inject(CANIF_C, model_canif.MARK_BEGIN, model_canif.MARK_END, c_block)
	_inject(CANIF_C, model_canif.TX_BEGIN, model_canif.TX_END, tx_block)
	print("canif-generate: 已写入 CanIf_Cfg.c/h（RX 宏 %d / CAN0 RX %d + CAN1 RX %d / TX %d）"
	      % (len(loaded.rx_macros), len(loaded.rx_can0), len(loaded.rx_can1),
	         len(loaded.tx_pdus)))
	return 0


# ============================ [ CanTrcv 层 ] ============================

def cmd_cantrcv_migrate(args):
	with open(CANTRCV_C, encoding="utf-8") as stream:
		cfg_c = stream.read()
	with open(CANTRCV_H, encoding="utf-8") as stream:
		cfg_h = stream.read()
	loaded = model_cantrcv.from_extracted(model_cantrcv.extract(cfg_c, cfg_h))
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_cantrcv.to_yaml(loaded))
	print("cantrcv-migrate: %d 通道 -> %s" % (len(loaded.channels), args.yaml))
	return 0


def cmd_cantrcv_check(args):
	loaded = model_cantrcv.load(args.yaml)
	loaded.validate(DEFAULT_YAML, DIO_CFG_H)
	print("cantrcv-check: OK（%d 通道）" % len(loaded.channels))
	return 0


def cmd_cantrcv_compare(args):
	loaded = model_cantrcv.load(args.yaml)
	loaded.validate(DEFAULT_YAML, DIO_CFG_H)
	rendered = model_cantrcv.from_extracted(
		model_cantrcv.extract(render_cantrcv.render_c(loaded),
		                      render_cantrcv.render_h(loaded)))
	want = [(c.controller, c.stb_pin, c.normal_level) for c in loaded.channels]
	got = [(c.controller, c.stb_pin, c.normal_level) for c in rendered.channels]
	failures = 0 if got == want else 1
	print("cantrcv-compare: %s" % ("OK（渲染回读与模型一致）" if failures == 0
	                               else "不一致"))
	return failures


def cmd_cantrcv_generate(args):
	loaded = model_cantrcv.load(args.yaml)
	loaded.validate(DEFAULT_YAML, DIO_CFG_H)
	texts = [(CANTRCV_C, render_cantrcv.render_c(loaded)),
	         (CANTRCV_H, render_cantrcv.render_h(loaded))]
	if not args.write:
		print("cantrcv-generate: 预览（%d 通道）；加 --write 才落盘"
		      % len(loaded.channels))
		return 0
	for path, text in texts:
		with open(path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
	print("cantrcv-generate: 已写入 CanTrcv_Cfg.c/h（%d 通道）" % len(loaded.channels))
	return 0


# ============================ [ CanTp 层 ] ============================

def cmd_cantp_migrate(args):
	with open(CANTP_H, encoding="utf-8") as stream:
		header = stream.read()
	with open(CANTP_C, encoding="utf-8") as stream:
		cfg_c = stream.read()
	loaded = model_cantp.from_extracted(model_cantp.extract(header, cfg_c))
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_cantp.to_yaml(loaded))
	print("cantp-migrate: %d 通道（变体 %s）-> %s"
	      % (len(loaded.channels), "/".join(loaded.variants), args.yaml))
	return 0


def cmd_cantp_check(args):
	loaded = model_cantp.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(CANIF_YAML, PDUR_CFG_H)
	print("cantp-check: OK（%d 通道，变体 %s，N_As/N_Bs/N_Cr = %d/%d/%d ms）"
	      % (len(loaded.channels), "/".join(loaded.variants),
	         loaded.channels[0].n_as_ms, loaded.channels[0].n_bs_ms,
	         loaded.channels[0].n_cr_ms))
	return 0


def cmd_cantp_compare(args):
	loaded = model_cantp.load(args.yaml)
	loaded.validate()
	rendered = model_cantp.from_extracted(
		model_cantp.extract(render_cantp.render_h(loaded),
		                    render_cantp.render_c(loaded, "app")))
	want = [(c.name, c.addressing, c.com_type, c.can_if_tx_pdu, c.pdur_rx_pdu,
	         c.pdur_tx_pdu, c.n_as_ms, c.n_bs_ms, c.n_cr_ms, c.st_min_ms,
	         c.block_size, c.n_ta, c.rx_wft_max, c.ll_dl, c.padding)
	        for c in loaded.channels]
	got = [(c.name, c.addressing, c.com_type, c.can_if_tx_pdu, c.pdur_rx_pdu,
	        c.pdur_tx_pdu, c.n_as_ms, c.n_bs_ms, c.n_cr_ms, c.st_min_ms,
	        c.block_size, c.n_ta, c.rx_wft_max, c.ll_dl, c.padding)
	       for c in rendered.channels]
	failures = 0 if got == want else 1
	print("cantp-compare: %s" % ("OK（渲染回读与模型一致）" if failures == 0
	                             else "不一致"))
	return failures


def cmd_cantp_generate(args):
	loaded = model_cantp.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(CANIF_YAML, PDUR_CFG_H)
	texts = [
		(CANTP_H, render_cantp.render_h(loaded)),
		(CANTP_C, render_cantp.render_c(loaded, "app")),
		(CANTP_BOOT_C, render_cantp.render_c(loaded, "boot")),
	]
	if not args.write:
		print("cantp-generate: 预览（1 头 + app/boot 2 份 C）；加 --write 才落盘")
		return 0
	for path, text in texts:
		with open(path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
	print("cantp-generate: 已写入 CanTp_Cfg.h + app/boot 两份 CanTp_Cfg.c")
	return 0


# ============================ [ CanSM 层 ] ============================

def cmd_cansm_migrate(args):
	with open(CANSM_H, encoding="utf-8") as stream:
		header = stream.read()
	with open(CANSM_C, encoding="utf-8") as stream:
		cfg_c = stream.read()
	loaded = model_cansm.from_extracted(model_cansm.extract(header, cfg_c))
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_cansm.to_yaml(loaded))
	print("cansm-migrate: %d 网络 -> %s" % (len(loaded.networks), args.yaml))
	return 0


def cmd_cansm_check(args):
	loaded = model_cansm.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(DEFAULT_YAML, CANTRCV_YAML)
	print("cansm-check: OK（%d 网络，L1/L2 = %d/%d ms）"
	      % (len(loaded.networks), loaded.networks[0].bor_time_l1_ms,
	         loaded.networks[0].bor_time_l2_ms))
	return 0


def cmd_cansm_compare(args):
	loaded = model_cansm.load(args.yaml)
	loaded.validate()
	rendered = model_cansm.from_extracted(
		model_cansm.extract(render_cansm.render_h(loaded), render_cansm.render_c(loaded)))
	want = [(n.controller_id, n.transceiver_id, n.comm_handle, n.bor_time_l1_ms,
	         n.bor_time_l2_ms, n.bor_time_tx_ensured_ms, n.tx_recovery_time_ms,
	         n.bor_counter_l1_to_l2) for n in loaded.networks]
	got = [(n.controller_id, n.transceiver_id, n.comm_handle, n.bor_time_l1_ms,
	        n.bor_time_l2_ms, n.bor_time_tx_ensured_ms, n.tx_recovery_time_ms,
	        n.bor_counter_l1_to_l2) for n in rendered.networks]
	failures = 0 if got == want else 1
	print("cansm-compare: %s" % ("OK（渲染回读与模型一致）" if failures == 0
	                             else "不一致"))
	return failures


def cmd_cansm_generate(args):
	loaded = model_cansm.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(DEFAULT_YAML, CANTRCV_YAML)
	texts = [(CANSM_H, render_cansm.render_h(loaded)),
	         (CANSM_C, render_cansm.render_c(loaded))]
	if not args.write:
		print("cansm-generate: 预览（%d 网络）；加 --write 才落盘" % len(loaded.networks))
		return 0
	for path, text in texts:
		with open(path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
	print("cansm-generate: 已写入 app/config/CanSM_Cfg.c/h（%d 网络）"
	      % len(loaded.networks))
	return 0


# ============================ [ PduR 层 ] ============================

def cmd_pdur_migrate(args):
	with open(PDUR_C, encoding="utf-8") as stream:
		cfg_c = stream.read()
	with open(PDUR_H, encoding="utf-8") as stream:
		cfg_h = stream.read()
	loaded = model_pdur.from_extracted(model_pdur.extract(cfg_c, cfg_h))
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_pdur.to_yaml(loaded))
	print("pdur-migrate: %d 条路由（手工 %d / 矩阵 %d）-> %s"
	      % (len(loaded.routes), loaded.manual_paths,
	         len(loaded.routes) - loaded.manual_paths, args.yaml))
	return 0


def cmd_pdur_check(args):
	loaded = model_pdur.load(args.yaml)
	loaded.validate()
	print("pdur-check: OK（%d 条路由，模块：%s）"
	      % (len(loaded.routes), "/".join(sorted(loaded.modules()))))
	return 0


def cmd_pdur_compare(args):
	loaded = model_pdur.load(args.yaml)
	loaded.validate()
	rendered = model_pdur.from_extracted(
		model_pdur.extract(render_pdur.render_c(loaded), render_pdur.render_h(loaded)))
	checks = []
	for want, got in zip(loaded.routes, rendered.routes):
		checks.append((want.id, want.macro, want.doc,
		               want.src.module, want.src.pdu,
		               tuple((d.module, d.pdu) for d in want.dests)) ==
		              (got.id, got.macro, got.doc,
		               got.src.module, got.src.pdu,
		               tuple((d.module, d.pdu) for d in got.dests)))
	failures = 0 if all(checks) and len(checks) == len(loaded.routes) else 1
	print("pdur-compare: %s" % ("OK（渲染回读与模型一致）" if failures == 0
	                            else "不一致"))
	return failures


def cmd_pdur_generate(args):
	loaded = model_pdur.load(args.yaml)
	loaded.validate()
	texts = [(PDUR_H, render_pdur.render_h(loaded)),
	         (PDUR_C, render_pdur.render_c(loaded))]
	if not args.write:
		print("pdur-generate: 预览（%d 条路由）；加 --write 才落盘" % len(loaded.routes))
		return 0
	for path, text in texts:
		with open(path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
	print("pdur-generate: 已写入 PduR_Cfg.c/h（%d 条路由）" % len(loaded.routes))
	return 0


# ============================ [ Com 层 ] ============================

def _read_text(path):
	with open(path, encoding="utf-8") as stream:
		return stream.read()


def cmd_com_migrate(args):
	cfg_c = _read_text(args.c)
	cfg_h = _read_text(args.h)
	inline = None
	if os.path.isfile(args.inline_json):
		with open(args.inline_json, encoding="utf-8") as stream:
			inline = json.load(stream)
	loaded = model_com.from_extracted(
		com_legacy.extract(cfg_c, cfg_h, inline))
	loaded.validate()
	with open(args.yaml, "w", encoding="utf-8", newline="\n") as stream:
		stream.write(model_com.to_yaml(loaded))
	networks, messages, signals, groups, rx_signals, tx_signals = loaded.stats()
	print("com-migrate: %s/%s -> %s（%d 网络 / %d 报文 / %d 信号 / "
	      "%d 组 / RX 信号 %d / TX 信号 %d）"
	      % (os.path.basename(args.c), os.path.basename(args.h), args.yaml,
	         networks, messages, signals, groups, rx_signals, tx_signals))
	return 0


def cmd_com_check(args):
	loaded = model_com.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(PDUR_CFG_H, PDUR_C, COMM_CFG_C)
	networks, messages, signals, groups, rx_signals, tx_signals = loaded.stats()
	print("com-check: OK（%d 网络 / %d 报文 / %d 信号 / %d 组 / "
	      "RX 信号 %d / TX 信号 %d）"
	      % (networks, messages, signals, groups, rx_signals, tx_signals))
	return 0


def cmd_com_compare(args):
	loaded = model_com.load(args.yaml)
	loaded.validate()

	header_text = render_com.render_h(loaded)
	c_text = render_com.render_c(loaded)
	rendered = model_com.from_extracted(
		com_legacy.extract(c_text, header_text, None))
	rendered.validate()

	want = loaded.semantic()
	got = rendered.semantic()
	if got != want:
		print("com-compare: 渲染回读与 com.yaml 不一致")
		print(_first_semantic_diff(want, got))
		return 1
	print("com-compare: OK（渲染回读与 com.yaml 逐字段一致）")
	return 0


def _first_semantic_diff(want, got, path="root"):
	if type(want) is not type(got):
		return "  [FAIL] %s：类型 %s / %s" % (path, type(want).__name__,
		                                      type(got).__name__)
	if isinstance(want, dict):
		for key in want:
			if key not in got:
				return "  [FAIL] %s.%s：渲染结果缺少字段" % (path, key)
			diff = _first_semantic_diff(want[key], got[key], "%s.%s" % (path, key))
			if diff:
				return diff
		for key in got:
			if key not in want:
				return "  [FAIL] %s.%s：渲染结果多出字段" % (path, key)
		return None
	if isinstance(want, list):
		if len(want) != len(got):
			return "  [FAIL] %s：长度 %d / %d" % (path, len(want), len(got))
		for index, (left, right) in enumerate(zip(want, got)):
			diff = _first_semantic_diff(left, right, "%s[%d]" % (path, index))
			if diff:
				return diff
		return None
	if want != got:
		return "  [FAIL] %s：%r / %r" % (path, want, got)
	return None


def cmd_com_generate(args):
	loaded = model_com.load(args.yaml)
	loaded.validate()
	loaded.validate_against_project(PDUR_CFG_H, PDUR_C, COMM_CFG_C)
	header_text = render_com.render_h(loaded)
	c_text = render_com.render_c(loaded)

	if not args.write and not args.out:
		networks, messages, signals, groups, rx_signals, tx_signals = loaded.stats()
		print("com-generate: 预览（%d 网络 / %d 报文 / %d 信号 / %d 组 / "
		      "RX 信号 %d / TX 信号 %d）；加 --write 才落盘"
		      % (networks, messages, signals, groups, rx_signals, tx_signals))
		return 0

	target_dir = args.out or os.path.join(PROJECT, "config")
	if args.out:
		os.makedirs(target_dir, exist_ok=True)
	for name, text in (("Com_Cfg.h", header_text), ("Com_Cfg.c", c_text)):
		path = os.path.join(target_dir, name)
		with open(path, "w", encoding="utf-8", newline="\n") as stream:
			stream.write(text)
	print("com-generate: 已写入 %s" % os.path.join(target_dir, "Com_Cfg.c/h"))
	return 0


# ============================ [ 生成物漂移 ] ============================

def _first_diff(got, want):
	"""返回第一处差异的描述（行号 + 两侧内容）；无差异返回 None。"""
	got_lines = got.splitlines()
	want_lines = want.splitlines()
	for index in range(max(len(got_lines), len(want_lines))):
		left = got_lines[index] if index < len(got_lines) else "<无>"
		right = want_lines[index] if index < len(want_lines) else "<无>"
		if left != right:
			return "第 %d 行：\n    生成物: %s\n    重渲染: %s" % (
				index + 1, left.strip()[:120], right.strip()[:120])
	return None


def _read_block(path, begin, end):
	with open(path, encoding="utf-8") as stream:
		text = stream.read()
	a = text.index(begin) + len(begin)
	b = text.index(end, a)
	return text[a:b].strip("\n")


def cmd_drift(args):
	"""生成物漂移断言：Can_Cfg.c 与 CanIf_Cfg.c/h 的三个区块必须等于重渲染结果。"""
	failures = 0

	# CAN 层：整文件生成
	can = model.load(DEFAULT_YAML)
	can.validate(hoh_count())
	expected = render_can.render(can)
	with open(DEFAULT_C, encoding="utf-8") as stream:
		actual = stream.read()
	diff = _first_diff(actual, expected)
	if diff:
		failures += 1
		print("[DRIFT] Can_Cfg.c 与 can.yaml 重渲染结果不一致")
		print(diff)
	else:
		print("[ OK ] Can_Cfg.c")

	# CanIf 层：两个文件里的三个区块
	canif = model_canif.load(CANIF_YAML)
	canif.validate()
	canif.validate_against_can(DEFAULT_YAML)
	names = _tx_names(canif)

	can = model.load(DEFAULT_YAML)
	header_text = render_canif.render_header_full(canif, names, len(can.channels))
	with open(CANIF_H, encoding="utf-8") as stream:
		actual = stream.read()
	diff = _first_diff(actual, header_text)
	if diff:
		failures += 1
		print("[DRIFT] CanIf_Cfg.h 与 canif.yaml 重渲染结果不一致")
		print(diff)
	else:
		print("[ OK ] CanIf_Cfg.h（整文件）")

	checks = [
		(CANIF_C, model_canif.CAN0_BEGIN, model_canif.CAN0_END,
		 render_canif.render_can0(canif, _rx_mailbox_names(can)), "CanIf_Cfg.c#CAN0 RX 表"),
		(CANIF_C, model_canif.MARK_BEGIN, model_canif.MARK_END,
		 render_canif.render_c(canif), "CanIf_Cfg.c#CAN1 RX 表"),
		(CANIF_C, model_canif.TX_BEGIN, model_canif.TX_END,
		 render_canif.render_tx(canif, names), "CanIf_Cfg.c#TX PDU 表"),
	]
	for path, begin, end, body, label in checks:
		actual = _read_block(path, begin, end)
		# 渲染结果是"含 marker 的完整区块"，入库文件里 marker 在区块外，
		# 比较前把 marker 行去掉
		expected = "\n".join(
			line for line in body.splitlines()
			if line.strip() not in (begin, end))
		diff = _first_diff(actual, expected.strip("\n"))
		if diff:
			failures += 1
			print("[DRIFT] %s 与 canif.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	# CanTrcv 层：整文件生成
	trcv = model_cantrcv.load(CANTRCV_YAML)
	trcv.validate(DEFAULT_YAML, DIO_CFG_H)
	for path, expected_text, label in [
		(CANTRCV_C, render_cantrcv.render_c(trcv), "CanTrcv_Cfg.c"),
		(CANTRCV_H, render_cantrcv.render_h(trcv), "CanTrcv_Cfg.h"),
	]:
		with open(path, encoding="utf-8") as stream:
			actual = stream.read()
		diff = _first_diff(actual, expected_text)
		if diff:
			failures += 1
			print("[DRIFT] %s 与 cantrcv.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	# CanTp 层：共享头 + app/boot 两份 C
	cantp = model_cantp.load(CANTP_YAML)
	cantp.validate()
	for path, expected_text, label in [
		(CANTP_H, render_cantp.render_h(cantp), "CanTp_Cfg.h"),
		(CANTP_C, render_cantp.render_c(cantp, "app"), "CanTp_Cfg.c(app)"),
		(CANTP_BOOT_C, render_cantp.render_c(cantp, "boot"), "CanTp_Cfg.c(boot)"),
	]:
		with open(path, encoding="utf-8") as stream:
			actual = stream.read()
		diff = _first_diff(actual, expected_text)
		if diff:
			failures += 1
			print("[DRIFT] %s 与 cantp.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	# CanSM 层：整文件生成
	cansm = model_cansm.load(CANSM_YAML)
	cansm.validate()
	for path, expected_text, label in [
		(CANSM_H, render_cansm.render_h(cansm), "CanSM_Cfg.h"),
		(CANSM_C, render_cansm.render_c(cansm), "CanSM_Cfg.c"),
	]:
		with open(path, encoding="utf-8") as stream:
			actual = stream.read()
		diff = _first_diff(actual, expected_text)
		if diff:
			failures += 1
			print("[DRIFT] %s 与 cansm.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	# PduR 层：整文件生成
	pdur = model_pdur.load(PDUR_YAML)
	pdur.validate()
	for path, expected_text, label in [
		(PDUR_H, render_pdur.render_h(pdur), "PduR_Cfg.h"),
		(PDUR_C, render_pdur.render_c(pdur), "PduR_Cfg.c"),
	]:
		with open(path, encoding="utf-8") as stream:
			actual = stream.read()
		diff = _first_diff(actual, expected_text)
		if diff:
			failures += 1
			print("[DRIFT] %s 与 pduR.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	# Com 层：整文件生成
	com = model_com.load(COM_YAML)
	com.validate()
	com.validate_against_project(PDUR_CFG_H, PDUR_C, COMM_CFG_C)
	for path, expected_text, label in [
		(COM_H, render_com.render_h(com), "Com_Cfg.h"),
		(COM_C, render_com.render_c(com), "Com_Cfg.c"),
	]:
		with open(path, encoding="utf-8") as stream:
			actual = stream.read()
		diff = _first_diff(actual, expected_text)
		if diff:
			failures += 1
			print("[DRIFT] %s 与 com.yaml 重渲染结果不一致" % label)
			print(diff)
		else:
			print("[ OK ] %s" % label)

	print("drift: %s" % ("OK（生成物与真源一致）" if failures == 0
	                     else "%d 处漂移" % failures))
	return 0 if failures == 0 else 1


# ============================ [ 入口 ] ============================

def main(argv=None):
	parser = argparse.ArgumentParser(
		description="新配置工具（CAN / CanIf / PduR / CanSM / CanTp / CanTrcv / Com 层）")
	parser.add_argument("--yaml", default=DEFAULT_YAML)
	sub = parser.add_subparsers(dest="command", required=True)

	sub.add_parser("check").set_defaults(func=cmd_check)

	migrate = sub.add_parser("migrate", help="从旧 Can.json 生成 can.yaml")
	migrate.add_argument("--json", default=LEGACY_JSON)
	migrate.set_defaults(func=cmd_migrate)

	generate = sub.add_parser("generate", help="渲染 Can_Cfg.c")
	generate.add_argument("--out", default=None)
	generate.set_defaults(func=cmd_generate)

	compare = sub.add_parser("compare", help="迁移期：yaml 与旧 JSON 逐字段比对")
	compare.add_argument("--legacy", default=LEGACY_JSON)
	compare.set_defaults(func=cmd_compare)

	canif_migrate = sub.add_parser("canif-migrate", help="从入库 CanIf_Cfg 反推 canif.yaml")
	canif_migrate.add_argument("--yaml", default=CANIF_YAML)
	canif_migrate.set_defaults(func=cmd_canif_migrate)

	canif_check = sub.add_parser("canif-check", help="校验 canif.yaml（含跨层 HTH 断言）")
	canif_check.add_argument("--yaml", default=CANIF_YAML)
	canif_check.set_defaults(func=cmd_canif_check)

	canif_compare = sub.add_parser("canif-compare", help="渲染回读与模型比对")
	canif_compare.add_argument("--yaml", default=CANIF_YAML)
	canif_compare.set_defaults(func=cmd_canif_compare)

	pdur_migrate = sub.add_parser("pdur-migrate", help="从入库 PduR_Cfg 反推 pduR.yaml")
	pdur_migrate.add_argument("--yaml", default=PDUR_YAML)
	pdur_migrate.set_defaults(func=cmd_pdur_migrate)

	pdur_check = sub.add_parser("pdur-check", help="校验 pduR.yaml")
	pdur_check.add_argument("--yaml", default=PDUR_YAML)
	pdur_check.set_defaults(func=cmd_pdur_check)

	pdur_compare = sub.add_parser("pdur-compare", help="渲染回读与模型比对")
	pdur_compare.add_argument("--yaml", default=PDUR_YAML)
	pdur_compare.set_defaults(func=cmd_pdur_compare)

	pdur_generate = sub.add_parser("pdur-generate", help="渲染 PduR_Cfg.c/h")
	pdur_generate.add_argument("--yaml", default=PDUR_YAML)
	pdur_generate.add_argument("--write", action="store_true")
	pdur_generate.set_defaults(func=cmd_pdur_generate)

	cansm_migrate = sub.add_parser("cansm-migrate", help="从入库 CanSM_Cfg 反推 cansm.yaml")
	cansm_migrate.add_argument("--yaml", default=CANSM_YAML)
	cansm_migrate.set_defaults(func=cmd_cansm_migrate)

	cansm_check = sub.add_parser("cansm-check", help="校验 cansm.yaml（含跨层断言）")
	cansm_check.add_argument("--yaml", default=CANSM_YAML)
	cansm_check.set_defaults(func=cmd_cansm_check)

	cansm_compare = sub.add_parser("cansm-compare", help="渲染回读与模型比对")
	cansm_compare.add_argument("--yaml", default=CANSM_YAML)
	cansm_compare.set_defaults(func=cmd_cansm_compare)

	cansm_generate = sub.add_parser("cansm-generate", help="渲染 CanSM_Cfg.c/h")
	cansm_generate.add_argument("--yaml", default=CANSM_YAML)
	cansm_generate.add_argument("--write", action="store_true")
	cansm_generate.set_defaults(func=cmd_cansm_generate)

	cantp_migrate = sub.add_parser("cantp-migrate", help="从入库 CanTp_Cfg 反推 cantp.yaml")
	cantp_migrate.add_argument("--yaml", default=CANTP_YAML)
	cantp_migrate.set_defaults(func=cmd_cantp_migrate)

	cantp_check = sub.add_parser("cantp-check", help="校验 cantp.yaml（含跨层断言）")
	cantp_check.add_argument("--yaml", default=CANTP_YAML)
	cantp_check.set_defaults(func=cmd_cantp_check)

	cantp_compare = sub.add_parser("cantp-compare", help="渲染回读与模型比对")
	cantp_compare.add_argument("--yaml", default=CANTP_YAML)
	cantp_compare.set_defaults(func=cmd_cantp_compare)

	cantp_generate = sub.add_parser("cantp-generate", help="渲染 CanTp_Cfg.h + app/boot C")
	cantp_generate.add_argument("--yaml", default=CANTP_YAML)
	cantp_generate.add_argument("--write", action="store_true")
	cantp_generate.set_defaults(func=cmd_cantp_generate)

	cantrcv_migrate = sub.add_parser("cantrcv-migrate", help="从入库 CanTrcv_Cfg 反推 cantrcv.yaml")
	cantrcv_migrate.add_argument("--yaml", default=CANTRCV_YAML)
	cantrcv_migrate.set_defaults(func=cmd_cantrcv_migrate)

	cantrcv_check = sub.add_parser("cantrcv-check", help="校验 cantrcv.yaml（含跨层断言）")
	cantrcv_check.add_argument("--yaml", default=CANTRCV_YAML)
	cantrcv_check.set_defaults(func=cmd_cantrcv_check)

	cantrcv_compare = sub.add_parser("cantrcv-compare", help="渲染回读与模型比对")
	cantrcv_compare.add_argument("--yaml", default=CANTRCV_YAML)
	cantrcv_compare.set_defaults(func=cmd_cantrcv_compare)

	cantrcv_generate = sub.add_parser("cantrcv-generate", help="渲染 CanTrcv_Cfg.c/h")
	cantrcv_generate.add_argument("--yaml", default=CANTRCV_YAML)
	cantrcv_generate.add_argument("--write", action="store_true")
	cantrcv_generate.set_defaults(func=cmd_cantrcv_generate)

	com_migrate = sub.add_parser("com-migrate", help="从入库 Com_Cfg 反推 com.yaml")
	com_migrate.add_argument("--yaml", default=COM_YAML)
	com_migrate.add_argument("--c", default=COM_C)
	com_migrate.add_argument("--h", default=COM_H)
	com_migrate.add_argument("--inline-json", default=COM_INLINE_JSON)
	com_migrate.set_defaults(func=cmd_com_migrate)

	com_check = sub.add_parser("com-check", help="校验 com.yaml（含 PduR/ComM 跨层断言）")
	com_check.add_argument("--yaml", default=COM_YAML)
	com_check.set_defaults(func=cmd_com_check)

	com_compare = sub.add_parser("com-compare", help="Com 渲染回读与模型比对")
	com_compare.add_argument("--yaml", default=COM_YAML)
	com_compare.set_defaults(func=cmd_com_compare)

	com_generate = sub.add_parser("com-generate", help="渲染 Com_Cfg.c/h")
	com_generate.add_argument("--yaml", default=COM_YAML)
	com_generate.add_argument("--out", default=None,
	                          help="输出目录（默认 project/.../config）")
	com_generate.add_argument("--write", action="store_true",
	                          help="写回 project/.../config")
	com_generate.set_defaults(func=cmd_com_generate)

	drift = sub.add_parser("drift", help="生成物漂移断言（生成物必须等于重渲染结果）")
	drift.set_defaults(func=cmd_drift)

	canif_generate = sub.add_parser("canif-generate", help="渲染并注入 CanIf_Cfg 区块")
	canif_generate.add_argument("--yaml", default=CANIF_YAML)
	canif_generate.add_argument("--write", action="store_true")
	canif_generate.set_defaults(func=cmd_canif_generate)

	args = parser.parse_args(argv)
	return args.func(args)


if __name__ == "__main__":
	sys.exit(main())
