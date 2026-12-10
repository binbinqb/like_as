# -*- coding: utf-8 -*-
"""Shell.json → `Shell_Cfg.h` / `Shell_Cfg.c`（自研实现）。

旧 Shell 生成器是 AS 派生文件，不复制其代码；这里按旧产物的
**可观察行为**重写：Shell 的配置目前全是编译期常量（提示符/容量/特性开关/
版本），所以只落一份宏定义头；`Shell_Cfg.c` 只提供一个配置指纹常量，便于在
镜像里确认烧的是哪份配置。

@note 换行：旧生成器在 Windows 构建机上用文本模式写文件，产物是 CRLF；为
      保持迁移前后构建产物逐字节一致，这里显式写 CRLF（Board 产物是 LF）。
"""

import os

from .helpers import GenHeader

__all__ = ["Gen_Shell"]


def Gen_Shell(cfg, out_dir):
	"""生成 Shell 两个产物，返回写出的文件路径列表。"""
	os.makedirs(out_dir, exist_ok=True)

	board_name = cfg.get("boardName", "CVM014x-BCM")
	version = cfg.get("version", "1.0.0")
	mode = cfg.get("defaultMode", "manual")

	h_path = os.path.join(out_dir, "Shell_Cfg.h")
	with open(h_path, "w", encoding="utf-8", newline="\r\n") as h:
		GenHeader(h)
		h.write("#ifndef SHELL_CFG_H\n")
		h.write("#define SHELL_CFG_H\n")
		h.write("/* ================================ [ MACROS    ] ============================================== */\n")
		h.write("/* 本文件由 tools/new_config_tool/boardgen/shell_cfg.py 生成，勿手改；改 app/config/Shell/Shell.json */\n\n")

		h.write('#define SH_BOARD_NAME               "%s"\n' % board_name)
		h.write('#define SH_VERSION_STR              "%s"\n' % version)
		h.write('#define SH_PROMPT                   "%s"\n' % cfg.get("prompt", "CVM014x >> "))
		h.write("\n")
		h.write("#define SH_CMD_LINE_MAX             (%uU)\n" % cfg.get("lineMax", 128))
		h.write("#define SH_MAX_ARGS                 (%uU)\n" % cfg.get("maxArgs", 16))
		h.write("#define SH_TX_RING                  (%uU)\n" % cfg.get("txRing", 1024))
		h.write("#define SH_PRINT_BUF                (%uU)\n" % cfg.get("printBuf", 256))
		h.write("#define SH_HISTORY_DEPTH            (%uU)\n" % cfg.get("historyDepth", 8))
		h.write("#define SH_CTX_POOL                 (%uU)\n" % cfg.get("ctxPool", 2))
		h.write("\n")
		h.write("#define SH_DEFAULT_MODE             (SH_MODE_%s)\n" % mode.upper())
		h.write("\n")
		h.write("/* 配置指纹：改 Shell.json 这个字符串就变 */\n")
		h.write('#define SH_CFG_ID                   "%s/%s/%s"\n' % (board_name, version, mode))
		h.write("/* ================================ [ TYPES     ] ============================================== */\n")
		h.write("/* ================================ [ DECLARES  ] ============================================== */\n")
		h.write("/* ================================ [ DATAS     ] ============================================== */\n")
		h.write("/* ================================ [ LOCALS    ] ============================================== */\n")
		h.write("/* ================================ [ FUNCTIONS ] ============================================== */\n")
		h.write("#endif /* SHELL_CFG_H */\n")

	c_path = os.path.join(out_dir, "Shell_Cfg.c")
	with open(c_path, "w", encoding="utf-8", newline="\r\n") as c:
		GenHeader(c)
		c.write("/* ================================ [ INCLUDES  ] ============================================== */\n")
		c.write('#include "Shell_Cfg.h"\n')
		c.write("/* ================================ [ MACROS    ] ============================================== */\n")
		c.write("/* ================================ [ TYPES     ] ============================================== */\n")
		c.write("/* ================================ [ DECLARES  ] ============================================== */\n")
		c.write("/* ================================ [ DATAS     ] ============================================== */\n")
		c.write("/** @brief 配置指纹（镜像里可 grep 到，用于确认烧的是哪份配置） */\n")
		c.write("const char Shell_Cfg_Id[] = SH_CFG_ID;\n")
		c.write("/* ================================ [ LOCALS    ] ============================================== */\n")
		c.write("/* ================================ [ FUNCTIONS ] ============================================== */\n")

	return [h_path, c_path]
