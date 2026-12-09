# -*- coding: utf-8 -*-
"""项目契约：唯一事实源的读取入口。

## 这个模块回答什么问题

"这个镜像的构建目录在哪？配置目录在哪？" 答案只有一个来源：
`project/<name>/project.json`。脚本不得自己拼 `project/cvm0146_evb/...`。

## 为什么单独成模块

重构前 `tools/config/gen_gate.py` 同时承担"门禁逻辑"和"路径常量库"，
18 个脚本为了拿一个路径就 import 门禁模块，把 `config` 与 `checks` 的
依赖方向搅乱了。现在路径归本模块，门禁归 `gen_gate`。

## 契约字段

| 字段 | 含义 |
|------|------|
| `name` | 项目名，也是 `project/` 下的目录名 |
| `platform` | 平台标识（当前 `cvm0146`） |
| `configDir` | 配置目录，相对项目根 |
| `images.<镜像>.project` | 该镜像所属工程目录（`app` / `boot`） |
| `images.<镜像>.buildDir` | 构建目录，相对项目根，不含 profile 后缀 |
| `images.<镜像>.conf` | Kconfig 输入文件 |
| `profiles.<名>.fragment` | 该 profile 的配置片段 |
| `profiles.<名>.buildDirSuffix` | 该 profile 的构建目录后缀 |
| `profiles.<名>.images` | 适用的镜像列表 |

环境变量 `LIKEAS_PROJECT` 可覆盖项目名；CMake 构建期传的是同一个值。

@author  binbina
@version V1.0.0
"""

import json
import os

# 仓库根：本文件位于 <root>/tools/common/project.py
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

# 每个构建树内的交付物目录
FIRMWARE_OUT_DIR = "firmware"

_CACHE = {}


def default_name():
	"""当前项目名：环境变量优先，否则用仓库自带项目。"""
	return os.environ.get("LIKEAS_PROJECT") or "cvm0146_evb"


def project_dir(name=None):
	"""项目目录的绝对路径。"""
	return os.path.join(ROOT, "project", name or default_name())


def load(name=None):
	"""读取并缓存 project.json。"""
	key = name or default_name()
	if key not in _CACHE:
		with open(os.path.join(project_dir(key), "project.json"), encoding="utf-8") as fp:
			_CACHE[key] = json.load(fp)
	return _CACHE[key]


def config_dir(name=None):
	"""配置目录的绝对路径。"""
	return os.path.join(project_dir(name), load(name)["configDir"])


def image_project(image, name=None):
	"""镜像所属工程目录的绝对路径（`app` / `boot`）。"""
	return os.path.join(project_dir(name), *load(name)["images"][image]["project"].split("/"))


def build_dir(image, profile=None, name=None):
	"""镜像构建目录的绝对路径；profile 非空时追加该 profile 的后缀。"""
	rel = load(name)["images"][image]["buildDir"]
	path = os.path.join(project_dir(name), *rel.split("/"))
	if profile:
		path += load(name)["profiles"][profile]["buildDirSuffix"]
	return path


def fragment(profile, name=None):
	"""profile 配置片段的绝对路径；未指定 profile 时返回空串。"""
	if not profile:
		return ""
	rel = load(name)["profiles"][profile]["fragment"]
	return os.path.join(project_dir(name), *rel.split("/"))


def firmware(image, filename, profile=None, name=None):
	"""固件产物的绝对路径：<构建目录>/firmware/<文件名>。"""
	return os.path.join(build_dir(image, profile, name), FIRMWARE_OUT_DIR, filename)


def firmware_artifact(image, filename):
	"""`firmware()` 的旧名，保留给既有调用方。"""
	return firmware(image, filename)


# ── 兼容旧脚本的常量（全部由 project.json 推导，不再写死）──────────────
# 这些是**相对仓库根**的路径，与重构前 gen_gate 的语义一致；
# 需要绝对路径时用上面的 build_dir() / firmware()。
_NAME = default_name()
PROJECT_REL = "project/" + _NAME
CFG_REL = PROJECT_REL + "/" + load(_NAME)["configDir"]
FIRMWARE_BUILD_REL = dict(
	(image, PROJECT_REL + "/" + spec["buildDir"])
	for image, spec in load(_NAME)["images"].items())
APP_BUILD_REL = FIRMWARE_BUILD_REL["App"]
APP_BOARD_GEN_REL = APP_BUILD_REL + "/generated/Board/GEN"
