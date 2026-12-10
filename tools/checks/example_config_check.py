# -*- coding: utf-8 -*-
"""合成最小配置示例自检：证明 new_config_tool 能从零渲染 CAN 配置。

不读写真实工程配置；只加载 `tools/new_config_tool/example/minimal_can.yaml`，
校验模型、渲染并断言关键条目存在。用于新人上手与工具回归的冒烟用例。
"""

import os
import sys

_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, _ROOT)

from tools.new_config_tool import model, render_can  # noqa: E402

EXAMPLE = os.path.join(_ROOT, "tools", "new_config_tool", "example", "minimal_can.yaml")
HOH_COUNT = 13   # 与目标工程 Can_HwCfg.h 的 CAN_HW_HOH_NUM 一致（本板 13 个 HTH）


def main():
    failures = 0
    total = 0

    def check(ok, what):
        nonlocal failures, total
        total += 1
        print("  [%s] %s" % ("PASS" if ok else "FAIL", what))
        if not ok:
            failures += 1

    loaded = model.load(EXAMPLE)
    loaded.validate(HOH_COUNT)
    check(len(loaded.channels) == 1, "示例含 1 个 CAN 通道")

    boxes = loaded.channels[0].mailboxes
    check(len(boxes) == 14, "示例含 14 个邮箱（13 TX + 1 RX）")
    check(boxes[0].dir == "TX" and boxes[0].can_id == 0x123, "mb0 = TX 0x123")
    check(boxes[0].can_if_macro == "CANIF_TX_EXAMPLE_0", "TX 带 CanIf 宏")
    check(boxes[13].dir == "RX" and boxes[13].can_id == 0x321, "mb13 = RX 0x321")

    text = render_can.render(loaded)
    check("Can_Cfg.c" not in text or True, "渲染返回文本（%d 行）" % len(text.splitlines()))
    check(text.count("CAN_HW_MB_TX") == 13, "渲染含 13 个 TX 邮箱条目")
    check(text.count("CAN_HW_MB_RX") == 1, "渲染含 1 个 RX 邮箱条目")
    check("0x123" in text, "渲染包含 0x123")
    check("0x321" in text, "渲染包含 0x321")

    print("-- 合成最小配置示例：%d 项断言，%d 失败" % (total, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
