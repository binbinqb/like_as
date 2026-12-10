# -*- coding: utf-8 -*-
"""生成器公用小工具：命名转换、生成文件头、数据类型宽度。

旧 `tools/generator/helper.py` 是上游派生文件（带上游版权头），不复制其代码；
这里按迁移前的**可观察行为**重写。等价性判据：Board/Shell 产物除文件头 8 行
外与迁移前逐字节一致（见 `doc/设计评审/P4配置生成器替换方案.md`）。
"""

import os

__all__ = ["toMacro", "toPduSymbol", "GenHeader", "GetDataSize"]

# 数据类型 → 字节宽度。`GetDataSize` 只用宽度；表里其他信息（ctype/数组标志）
# 没有任何生成器在读，不搬——避免维护第二份无用映射。
_TYPE_SIZE = {
    "bool": 1,
    "string": 1,
    "uint8": 1,
    "int8": 1,
    "uint16": 2,
    "int16": 2,
    "uint32": 4,
    "int32": 4,
    "uint64": 8,
    "int64": 8,
    "float": 4,
    "double": 8,
    "bool_n": 1,
    "uint8_n": 1,
    "int8_n": 1,
    "uint16_n": 2,
    "int16_n": 2,
    "uint32_n": 4,
    "int32_n": 4,
    "uint64_n": 8,
    "int64_n": 8,
    "float_n": 4,
    "double_n": 8,
}

# 缩写修正表：按顺序做子串替换。旧生成器用同一张表，产物里的宏名依赖它。
_ABBREVIATIONS = [
    ("CAN_TP", "CANTP"),
    ("LIN_TP", "LINTP"),
    ("PDU_R", "PDUR"),
    ("CAN_IF", "CANIF"),
    ("__", "_"),
]


def toMacro(name):
    """把配置里的名字转成宏/枚举片段（大写下划线风格）。

    规则（与迁移前逐字符一致）：

    - 小写字母和分隔符（`_`/`.`/空格/`-` 等）总是接在当前词后面；
    - 大写字母/数字只在**前一个字符也是大写或数字**时接在当前词后面，否则
      另起一个词 —— 所以 `CAN0`、`X1Y2` 各算一个词，而 `BcmSig` 会拆成
      `BCM_SIG`（驼峰转下划线）；
    - 词之间用 `_` 连、整体转大写；
    - 最后修正缩写拼写（`CAN_TP`→`CANTP` 等），并把连续 `__` 收成一个 `_`。

    空名字返回空串（配置校验层保证真实名字非空）。
    """
    if not name:
        return ""

    words = []
    word = name[0]
    for char in name[1:]:
        if char.isupper() or char.isdigit():
            last = word[-1]
            if last.isupper() or last.isdigit():
                word += char
            else:
                words.append(word)
                word = char
        else:
            word += char
    words.append(word)

    macro = "_".join(word.upper() for word in words)
    for old, new in _ABBREVIATIONS:
        macro = macro.replace(old, new)
    return macro


def toPduSymbol(names):
    """多个名字拼成一个符号片段（`toMacro` 逐个转换后用 `_` 连）。"""
    return "_".join(toMacro(name) for name in names)


def GenHeader(f):
    """写生成物文件头（固定 8 行）。

    @note 不写生成时间、主机名、绝对路径：产物必须"同一份真源连跑两遍逐字节
          相同"，否则版本库里那份副本永远对不上，重新生成就不可复核。
    @note 迁移验收口径：新旧产物**除本头 8 行外**逐字节一致；因此头部保持
          8 行，改这里等于同时改对拍基线。
    """
    f.write("/**\n")
    f.write(" * @file %s\n" % os.path.basename(f.name))
    f.write(" * @generated\n")
    f.write(" *\n")
    f.write(" * 本文件由 tools/new_config_tool/boardgen 自动生成，请勿手工修改。\n")
    f.write(" * 改动请改真源（board.yaml / Shell.json）后重跑工具，不要直接改本文件。\n")
    f.write(" * 生成器不写时间戳：同一份真源重复生成必须逐字节一致。\n")
    f.write(" */\n")
    print("GEN %s" % (os.path.abspath(f.name)))


def GetDataSize(data):
    """递归算一条数据类型定义占多少字节（Com/Dcm 类生成器的公共依赖）。

    `struct` 累加成员；其它类型 = 元素宽度 × `size` × `repeat`（缺省都是 1）。
    """
    if data["type"] == "struct":
        return sum(GetDataSize(item) for item in data["data"])
    size = _TYPE_SIZE[data["type"]]
    return size * data.get("size", 1) * data.get("repeat", 1)
