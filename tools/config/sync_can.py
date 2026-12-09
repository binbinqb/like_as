#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
@file    sync_can.py
@brief   把 `Can/Can.json` 的邮箱表 / HTH 表注入 `Can_Cfg.c` 的 `@generated` 区块

@details 与 `sync_canif.py` / `sync_pdur.py` 同一套做法：**只改标记之间的内容**，
          其余一字不动。理由见那两个脚本的文件头——整文件生成会把人工写的
          设计说明（M14 的掩码教训、邮箱分组原理）冲掉。

@note    没有 `@generated` 标记时**直接报错**，不尝试"智能插入"。
          自动插入要猜位置，猜错一次就是半张表被覆盖。

@author  binbina
@version V1.0.0

@par 修改记录
| 版本   | 日期       | 作者    | 变更说明 |
|--------|------------|---------|----------|
| V1.0.0 | 2026-11-17 | binbina | 首版：CAN0/CAN1 邮箱表 + HTH 表 |
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)

from tools.config.gen_gate import PROJECT_REL
import io
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = _ROOT
sys.path.insert(0, HERE)

from tools.generator.Can import gen_all  # noqa: E402

CFG_DIR = os.path.join(ROOT, *PROJECT_REL.split("/"), "config")
CAN_JSON = os.path.join(CFG_DIR, "Can", "Can.json")
CAN_C = os.path.join(CFG_DIR, "Can_Cfg.c")
CANIF_C = os.path.join(CFG_DIR, "CanIf_Cfg.c")


def inject(text, name, body):
	"""替换 `/* @generated BEGIN: <name> */` 与 `END` 之间的内容。"""
	begin = "/* @generated BEGIN: %s */" % name
	end = "/* @generated END: %s */" % name
	i = text.find(begin)
	j = text.find(end)
	if (i < 0) or (j < 0) or (j < i):
		raise SystemExit("Can_Cfg.c 找不到标记对：%s" % name)
	return text[:i + len(begin)] + "\n" + body + "\n" + text[j:]


def main():
	dry = "--dry-run" in sys.argv
	with io.open(CAN_JSON, encoding="utf-8") as f:
		cfg = json.load(f)

	blocks, stats = gen_all(cfg)

	# 两个落地文件，职责不同：
	#   Can_Cfg.c   ← 邮箱表 + HTH 表（硬件资源）
	#   CanIf_Cfg.c ← TX PDU 表（上层视图：txPduId / txConfirm / ControllerId）
	# TX 表放在 CanIf 里而不是 Can 里，是因为它的字段（回调、PDU 号）属于 CanIf 语义。
	targets = [
		(CAN_C, ("CAN0 mailboxes", "CAN1 mailboxes", "HTH table")),
		(CANIF_C, ("CanIf TX PDUs",)),
	]

	for path, names in targets:
		with io.open(path, encoding="utf-8") as f:
			text = f.read()
		for name in names:
			text = inject(text, name, blocks[name])
		if dry:
			print("\n/* ===== %s ===== */" % os.path.basename(path))
			print("\n\n".join(blocks[k] for k in names))
		else:
			with io.open(path, "w", encoding="utf-8", newline="\n") as f:
				f.write(text)
			print("%s 已更新" % os.path.basename(path))

	if dry:
		print("\n[dry-run] 不写文件")
		return 0

	print("共 %s" % ", ".join("%s %d 条" % (k, v) for k, v in stats.items()))
	return 0


if __name__ == "__main__":
	sys.exit(main())
