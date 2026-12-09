# -*- coding: utf-8 -*-
"""新配置工具入口（第一纵切：CAN 层）。

用法：
	python tools/new_config_tool/tool.py check
	python tools/new_config_tool/tool.py migrate --json <Can.json> --yaml <can.yaml>
	python tools/new_config_tool/tool.py generate [--write]
	python tools/new_config_tool/tool.py compare --legacy <Can.json>

设计约束：
- 只读写本工具自己的 yaml 真源与生成物；不依赖 tools/config、tools/generator 的旧代码。
- `compare` 只用于迁移期：逐字段比对 yaml 模型与旧 JSON，确认迁移无损。
"""

import argparse
import os
import re
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
	sys.path.insert(0, _HERE)

import model
import render_can

ROOT = os.path.dirname(os.path.dirname(_HERE))
if ROOT not in sys.path:
	sys.path.insert(0, ROOT)

from tools.common.project import project_dir  # noqa: E402

PROJECT = project_dir()
DEFAULT_YAML = os.path.join(PROJECT, "config", "can.yaml")
DEFAULT_C = os.path.join(PROJECT, "config", "Can_Cfg.c")
LEGACY_JSON = os.path.join(PROJECT, "config", "Can", "Can.json")
HOH_HEADER = os.path.join(PROJECT, "config", "Can_HwCfg.h")


def hoh_count():
	"""从 Can_HwCfg.h 读 CAN_HW_HOH_NUM（HTH 表的静态维度）。"""
	with open(HOH_HEADER, encoding="utf-8") as stream:
		matched = re.search(r"#define\s+CAN_HW_HOH_NUM\s+\((\d+)u\)", stream.read())
	if not matched:
		raise SystemExit("Can_HwCfg.h 里找不到 CAN_HW_HOH_NUM")
	return int(matched.group(1))


def load_model(yaml_path):
	return model.load(yaml_path)


def cmd_check(args):
	loaded = load_model(args.yaml)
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
	loaded = load_model(args.yaml)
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
	"""迁移期校验：yaml 模型与旧 JSON 逐字段一致。"""
	current = load_model(args.yaml)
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
		check(len(left.mailboxes) == len(right.mailboxes),
		      "通道 %d 邮箱数" % left.index)
		for box_a, box_b in zip(left.mailboxes, right.mailboxes):
			same = (box_a.mb, box_a.name, box_a.can_id, box_a.ext, box_a.dir,
			        box_a.mask, box_a.len, box_a.dlc, box_a.int_enable,
			        box_a.hth, box_a.pf) == \
			       (box_b.mb, box_b.name, box_b.can_id, box_b.ext, box_b.dir,
			        box_b.mask, box_b.len, box_b.dlc, box_b.int_enable,
			        box_b.hth, box_b.pf)
			check(same, "通道 %d mb%d 字段" % (left.index, box_a.mb))
			check((box_a.can_if_macro, box_a.tx_confirm, box_a.note) ==
			      (box_b.can_if_macro, box_b.tx_confirm, box_b.note),
			      "通道 %d mb%d 项目字段（宏/回调/注释）" % (left.index, box_a.mb))

	print("compare: %s" % ("OK（逐字段一致）" if failures == 0 else "%d 项不一致" % failures))
	return 0 if failures == 0 else 1


def main(argv=None):
	parser = argparse.ArgumentParser(description="新配置工具（CAN 层）")
	parser.add_argument("--yaml", default=DEFAULT_YAML)
	sub = parser.add_subparsers(dest="command", required=True)

	sub.add_parser("check").set_defaults(func=cmd_check)

	migrate = sub.add_parser("migrate", help="从旧 Can.json 生成 can.yaml")
	migrate.add_argument("--json", default=LEGACY_JSON)
	migrate.set_defaults(func=cmd_migrate)

	generate = sub.add_parser("generate", help="渲染 Can_Cfg.c")
	generate.add_argument("--out", default=None,
	                      help="输出路径；不给则打印到标准输出（写工程文件用项目默认路径）")
	generate.set_defaults(func=cmd_generate)

	compare = sub.add_parser("compare", help="迁移期：yaml 与旧 JSON 逐字段比对")
	compare.add_argument("--legacy", default=LEGACY_JSON)
	compare.set_defaults(func=cmd_compare)

	args = parser.parse_args(argv)
	return args.func(args)


if __name__ == "__main__":
	sys.exit(main())
