# SSAS - Simple Smart Automotive Software
# Copyright (C) 2022 Parai Wang <parai@foxmail.com>
#
# 上游生成器入口，like_as 侧只保留一个明确的失败出口：
# 本文件依赖 SCons 的 Package 助手拉取外部 arxml/cfile 仓库，而 SCons 已随
# 构建收敛移除。like_as 的 RTE 实际由 generator/BcmRte.py 生成，不走这条路径。

__all__ = ["Gen"]


def Gen(cfg):
    raise SystemExit(
        "Rte（ARXML）生成器已随 SCons 移除；like_as 的 RTE 由 generator/BcmRte.py 生成。")
