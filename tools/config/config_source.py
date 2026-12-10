# -*- coding: utf-8 -*-
"""配置源加载：YAML 是真源，JSON 是构建中间产物。

## 为什么有这一层

上游生成器只认 JSON 文件路径（内部 `json.load`）。我们不想为了换格式去改上游
代码，也不想让同一个配置以两种格式各自入库。所以（迁移期）：

	YAML（入库、可注释、可锚点） --load--> dict --dump--> build/.../*.json --> 上游生成器

JSON 只落在构建目录，是中间产物，不提交。读者看到的真源只有一份。

@note P4-3 起生成链已切到 `tools/new_config_tool`（直接读 YAML），`materialize()`
      只剩迁移期/兼容用途；新代码请直接 `load()`。

@author binbina
"""

import json
import os

import yaml

YAML_SUFFIXES = (".yaml", ".yml")


def is_yaml(path):
	"""按后缀判断格式。"""
	return str(path).lower().endswith(YAML_SUFFIXES)


def load(path):
	"""读 YAML 或 JSON，统一返回 dict。"""
	with open(path, encoding="utf-8") as stream:
		if is_yaml(path):
			return yaml.safe_load(stream)
		return json.load(stream)


def dump_json(data, path):
	"""按仓库约定写 JSON（2 空格、LF、末尾换行）。"""
	os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
	with open(path, "w", encoding="utf-8", newline="\n") as stream:
		json.dump(data, stream, ensure_ascii=False, indent=2)
		stream.write("\n")
	return path


def materialize(source, out_dir):
	"""把配置写成 out_dir 下的同名 .json，返回路径（给只认 JSON 的上游生成器）。"""
	name = os.path.splitext(os.path.basename(source))[0] + ".json"
	return dump_json(load(source), os.path.join(out_dir, name))
