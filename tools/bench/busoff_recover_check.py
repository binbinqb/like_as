#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
P6b-1 上板验收：CAN0 bus-off 后 PDU 模式回请求模式（`TX_OFFLINE` 不自愈缺陷）

## 验的是什么

| 用例 | 注入方式 | 判据 |
|---|---|---|
| B0 | 无 | 基线：`pduMode=3`(ONLINE)、`ctrlMode=1`(STARTED)，0x123 与 0x500 在发 |
| B1 | Kvaser 关闭 ch0 8~10 s（丢掉 ACK） | 重新打开后 **≤3 s** `pduMode=3`、`ctrlMode=1`，0x123/0x500 恢复；打印 bus-off 计数与 TEC/FLTCONF |
| B2 | J-Link 注入 `CanIf_ControllerBusOff()` 的可见副作用：CanSM `bBusOff=1` + CanIf `PduMode=TX_OFFLINE`；随后交叉 `can ctrl stop/start` | **≤3 s** `pduMode=3`，收发恢复（控制器重启路径真实执行） |
| B3 | J-Link 直接把 CanIf `PduMode` 写成 `TX_OFFLINE`（复现"恢复过程被手动启停/交叉打断后残留的只收不发状态"） | **≤3 s** 自愈回 `pduMode=3`，收发恢复；再交叉一次启停仍为 ONLINE |

每个用例连续跑 `--cycles`（缺省 3）次，任何一次不恢复即 FAIL。

## 为什么 B1 通常观察到 bus-off 计数 = 0（重要，不要误判）

ISO 11898-1 §7.1.3：节点进入 error passive（TEC ≥ 128）后，**ACK 错误不再累加
TEC**。所以"单节点 + 关掉对端 ACK"只能把 TEC 顶到 128 附近，物理上造不出
bus-off；本项目 M5 已在 `doc/历史验收记录.md`「M5 的三个硬事实」① 验证过同一
结论（TEC 卡在 128）。B1 因此只验证"断 ACK → 恢复"链路并**记录** bus-off 计数；
真正的 bus-off 事件由 B2 在 CanIf→CanSM 回调边界注入，这样 BOR 状态机（RESTART_CC
→ TX_OFF → E_TX_ON）才会被真实驱动。

## 注入地址怎么来（不写死绝对地址）

从 `App.map` 解析 `CanSm_ChannelContexts` / `CanIf_CtrlContexts` 的 `.bss` 地址，
`bBusOff` 偏移取 `offsetof(CanSM_ChannelContextType, bBusOff)`（见
`src/infras/communication/CanSM/CanSM_Priv.h`）。因此脚本要求本机上有 App 的构建
产物（`App.map`/`App.exe` 与烧进板子的镜像同一份）。

## 用法

```powershell
python tools/bench/busoff_recover_check.py --port COM4 --ch0 0
python tools/bench/busoff_recover_check.py --port COM4 --cycles 3 --ack-off-seconds 10
```

@author  binbina
@version V1.0.0
"""

import os as _os, sys as _sys
_ROOT = _os.path.dirname(_os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
if _ROOT not in _sys.path:
    _sys.path.insert(0, _ROOT)
from tools.bench import _env

import argparse
import re
import subprocess
import sys
import tempfile
import time

import can

from tools.bench.shell import Shell

ID_SELFTEST = 0x123      # CAN0 驱动层自测帧（`can auto on`）
ID_NM = 0x500            # CAN0 网络管理帧（ComM/CanNm 周期）

# CanSM_ChannelContextType 里 bBusOff 的字节偏移（CanSM_Priv.h：三个 uint16、
# 一个 uint8 counter、一个 ComM_ModeType、两个状态字节之后）。
CANSM_CTX_OFF_BUS_OFF = 10
# CanIf_CtrlContextType 当前只有 PduMode 一个 uint8，[0] 就在数组基址。
CANIF_CTX_OFF_PDU_MODE = 0

CANIF_ONLINE = 3
CANIF_TX_OFFLINE = 1


def note(results, name, ok, detail=""):
    results.append((name, ok, detail))


def clean(text):
    return text.replace("\r", "")


def map_symbols(map_path, names):
    """从 App.map 解析 .bss 符号地址；找不到返回空 dict。"""
    try:
        with open(map_path, encoding="utf-8", errors="replace") as fh:
            text = fh.read()
    except OSError:
        return {}
    out = {}
    for name in names:
        m = re.search(r"^\s*\.bss\.%s\s*$" % re.escape(name), text, re.M)
        if m is None:
            continue
        tail = text[m.end():m.end() + 300]
        m2 = re.search(r"0x([0-9a-fA-F]+)", tail)
        if m2 is not None:
            out[name] = int(m2.group(1), 16)
    return out


class JLinkPoke:
    """最小 J-Link 写字节工具：写 → 回读校验 → 恢复 CPU 运行。"""

    def __init__(self):
        self.exe = _env.jlink()
        self.last_error = ""

    def available(self):
        return self.exe is not None

    def write(self, pairs):
        """pairs: [(addr, byte), ...]；返回 (ok, readback dict 或 None)。"""
        if not self.available():
            self.last_error = "找不到 JLink.exe（见 tools/bench/_env.py）"
            return False, None
        script = ["device Cortex-M4", "si SWD", "speed 4000", "connect", "halt"]
        for addr, value in pairs:
            script.append("w1 0x%08X 0x%02X" % (addr, value))
        for addr, _ in pairs:
            script.append("mem 0x%08X, 1" % addr)
        script += ["g", "exit"]
        path = _os.path.join(tempfile.gettempdir(), "_busoff_recover_poke.jlink")
        with open(path, "w", encoding="ascii") as fh:
            fh.write("\n".join(script) + "\n")
        try:
            p = subprocess.run([self.exe, "-ExitOnError", "0",
                                "-CommanderScript", path],
                               capture_output=True, text=True, timeout=60,
                               stdin=subprocess.DEVNULL)
        except (OSError, subprocess.TimeoutExpired) as exc:
            self.last_error = "JLink 调用失败：%s" % exc
            return False, None
        out = (p.stdout or "") + (p.stderr or "")
        readback = {}
        for m in re.finditer(r"^([0-9A-Fa-f]{8}) = ([0-9A-Fa-f]{2})", out, re.M):
            readback[int(m.group(1), 16)] = int(m.group(2), 16)
        for addr, value in pairs:
            if readback.get(addr) != value:
                self.last_error = ("回读不符：0x%08X 期望 0x%02X 实际 %s"
                                   % (addr, value, readback.get(addr)))
                return False, readback
        return True, readback


class Rig:
    """串口 shell + Kvaser ch0 的台架夹具。"""

    def __init__(self, args):
        self.args = args
        self.shell = Shell(port=args.port, timeout=2.0)
        self.bus = None

    def cmd(self, line, timeout=2.0):
        return clean(self.shell.cmd(line, timeout=timeout))

    def read_serial(self, seconds):
        return clean(self.shell.read_some(seconds))

    def open_bus(self):
        if self.bus is None:
            self.bus = can.Bus(interface="kvaser", channel=self.args.ch0,
                               bitrate=self.args.bitrate)

    def close_bus(self):
        if self.bus is not None:
            self.bus.shutdown()
            self.bus = None

    def state(self):
        """(pduMode, ctrlMode)；解析不到返回 (None, None)。"""
        out = self.cmd("can")
        p = re.search(r"pduMode=(\d+)", out)
        c = re.search(r"ctrlMode=(\d+)", out)
        return (int(p.group(1)) if p else None,
                int(c.group(1)) if c else None)

    def wait_online(self, timeout):
        """等 pduMode=ONLINE 且 ctrlMode=STARTED；返回用时（秒）或 None。"""
        t0 = time.time()
        while (time.time() - t0) < timeout:
            pdu, ctrl = self.state()
            if (pdu == CANIF_ONLINE) and (ctrl == 1):
                return time.time() - t0
            time.sleep(0.1)
        return None

    def count_frames(self, ids, seconds):
        n = 0
        end = time.time() + seconds
        while time.time() < end:
            f = self.bus.recv(timeout=0.02)
            if (f is not None) and (f.arbitration_id in ids):
                n += 1
        return n

    def wait_frames(self, ids, timeout):
        """等到 ids 里每个 ID 至少出现一帧；返回用时（秒）或 None。"""
        seen = set()
        t0 = time.time()
        while (time.time() - t0) < timeout:
            f = self.bus.recv(timeout=0.05)
            if f is not None and f.arbitration_id in ids:
                seen.add(f.arbitration_id)
                if seen == set(ids):
                    return time.time() - t0
        return None


def regs_info(text):
    """从 `can regs` 输出提取 (TEC, REC, FLTCONF, BOFFINT)。"""
    m = re.search(r"TEC=(\d+)\s+REC=(\d+)\s+FLTCONF=(\d+)\s+BOFFINT=(\d+)", text)
    if m is None:
        return None
    return tuple(int(x) for x in m.groups())


def fmt_sec(value):
    return ("%.2fs" % value) if value is not None else "超时"


def busoff_lines(text):
    return [line.strip() for line in text.splitlines() if "BUS-OFF" in line]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM2", help="板级 shell 串口（本台架为 COM4）")
    ap.add_argument("--ch0", type=int, default=0, help="接 CAN0 的 Kvaser 通道")
    ap.add_argument("--bitrate", type=int, default=500000)
    ap.add_argument("--cycles", type=int, default=3)
    ap.add_argument("--ack-off-seconds", type=float, default=8.0,
                    help="B1 关闭 Kvaser（丢 ACK）的时长，任务要求 8~10 s")
    ap.add_argument("--timeout", type=float, default=3.0,
                    help="每个恢复判据的等待上限（秒）")
    a = ap.parse_args()

    results = []

    # ---- 注入需要的符号地址：App.map ----
    try:
        map_path = _env.firmware("App", "App.map")
    except Exception as exc:   # noqa: BLE001 - 缺构建产物时给出可读原因
        print("[FAIL] 找不到 App.map：%s" % exc)
        return 1
    syms = map_symbols(map_path, ("CanSm_ChannelContexts", "CanIf_CtrlContexts"))
    missing = [n for n in ("CanSm_ChannelContexts", "CanIf_CtrlContexts")
               if n not in syms]
    if missing:
        print("[FAIL] App.map 里找不到符号 %s（%s）" % (",".join(missing), map_path))
        return 1
    cansm_busoff_addr = syms["CanSm_ChannelContexts"] + CANSM_CTX_OFF_BUS_OFF
    canif_pdu_addr = syms["CanIf_CtrlContexts"] + CANIF_CTX_OFF_PDU_MODE
    jlink = JLinkPoke()

    print("== P6b-1 CAN0 bus-off / TX_OFFLINE 自愈上板验收 ==")
    print("   App.map : %s" % map_path)
    print("   注入地址: CanSM bBusOff=0x%08X  CanIf PduMode=0x%08X"
          % (cansm_busoff_addr, canif_pdu_addr))
    print("   Kvaser ch%d / %d bps，串口 %s" % (a.ch0, a.bitrate, a.port))

    rig = Rig(a)
    try:
        rig.cmd("can", timeout=1.5)
        rig.cmd("can auto on", timeout=1.0)
        # 测试前置：上一用例可能留下 TX_OFFLINE/STOPPED，先拉回 FULL 基线
        rig.cmd("can pdu online", timeout=1.0)
        rig.cmd("can ctrl start", timeout=1.0)
        rig.open_bus()
        # 丢掉上电/上一用例残留的帧
        rig.count_frames((ID_SELFTEST, ID_NM), 0.6)

        for cycle in range(1, a.cycles + 1):
            tag = "循环 %d/%d" % (cycle, a.cycles)

            # ---------- B0 基线 ----------
            pdu, ctrl = rig.state()
            n_hb = rig.count_frames((ID_SELFTEST,), 1.5)
            n_nm = rig.count_frames((ID_NM,), 1.2)
            note(results, "%s B0 基线 ONLINE + 0x123/0x500 在发" % tag,
                 (pdu == CANIF_ONLINE) and (ctrl == 1) and (n_hb >= 2) and (n_nm >= 2),
                 "pduMode=%s ctrlMode=%s 0x123=%d 0x500=%d" % (pdu, ctrl, n_hb, n_nm))

            # ---------- B1 关闭 Kvaser（丢 ACK）8~10 s ----------
            rig.close_bus()
            serial_text = rig.read_serial(a.ack_off_seconds)
            regs = regs_info(rig.cmd("can regs", timeout=1.5))
            pdu_off, ctrl_off = rig.state()
            boff = busoff_lines(serial_text)
            rig.open_bus()
            dt_online = rig.wait_online(a.timeout)
            dt_frames = rig.wait_frames((ID_SELFTEST, ID_NM), a.timeout) \
                if dt_online is not None else None
            note(results, "%s B1 断 ACK %.0fs 后恢复 ONLINE + 收发" % (tag, a.ack_off_seconds),
                 (dt_online is not None) and (dt_frames is not None),
                 "bus-off=%d 次 %s；断 ACK 时 pduMode=%s ctrlMode=%s TEC/REC/FLT/BOFF=%s；"
                 "恢复 pduMode=ONLINE 用时 %s"
                 % (len(boff), ("(" + "; ".join(boff[:2]) + ")") if boff else "",
                    pdu_off, ctrl_off, regs, fmt_sec(dt_online)))

            # ---------- B2 注入 bus-off 回调（bBusOff + PDU=TX_OFFLINE）并交叉启停 ----------
            rig.count_frames((ID_SELFTEST, ID_NM), 0.4)   # 排空注入前的旧帧
            ok, readback = jlink.write([(cansm_busoff_addr, 1),
                                        (canif_pdu_addr, CANIF_TX_OFFLINE)])
            cross = ""
            if ok:
                rig.cmd("can ctrl stop", timeout=1.5)
                time.sleep(0.05)
                cross = rig.cmd("can ctrl start", timeout=1.5)
            dt_online = rig.wait_online(a.timeout) if ok else None
            dt_frames = rig.wait_frames((ID_SELFTEST, ID_NM), a.timeout) \
                if dt_online is not None else None
            note(results, "%s B2 bus-off 事件注入后恢复 ONLINE + 收发" % tag,
                 ok and (dt_online is not None) and (dt_frames is not None),
                 (jlink.last_error if not ok else
                  "控制器重启后 ONLINE 用时 %s，收发恢复用时 %s；交叉启停回显 %s"
                  % (fmt_sec(dt_online), fmt_sec(dt_frames),
                     "有" if ("STOPPED" in cross and "STARTED" in cross) else "无")))

            # ---------- B3 残留 TX_OFFLINE（bus-off 事件触发链，无交叉启停） ----------
            rig.count_frames((ID_SELFTEST, ID_NM), 0.4)   # 排空注入前的旧帧
            ok, readback = jlink.write([(cansm_busoff_addr, 1),
                                        (canif_pdu_addr, CANIF_TX_OFFLINE)])
            dt_online = rig.wait_online(a.timeout) if ok else None
            dt_frames = rig.wait_frames((ID_SELFTEST, ID_NM), a.timeout) \
                if dt_online is not None else None
            # 再交叉一次启停，确认自愈后不会再被带偏
            if dt_online is not None:
                rig.cmd("can ctrl stop", timeout=1.5)
                rig.cmd("can ctrl start", timeout=1.5)
            pdu_after, ctrl_after = rig.state()
            note(results, "%s B3 残留 TX_OFFLINE 自愈回请求模式" % tag,
                 ok and (dt_online is not None) and (dt_frames is not None)
                 and (pdu_after == CANIF_ONLINE) and (ctrl_after == 1),
                 (jlink.last_error if not ok else
                  "注入回读=%s；自愈用时 %s；收发恢复 %s；交叉启停后 pduMode=%s ctrlMode=%s"
                  % (readback, fmt_sec(dt_online), fmt_sec(dt_frames),
                     pdu_after, ctrl_after)))

            # 若本循环有注入没自愈（修复前 B3 预期失败），手动复位成 ONLINE，
            # 让后续循环还能继续采集，而不是把一次失败放大成整轮不可用。
            pdu, ctrl = rig.state()
            if pdu != CANIF_ONLINE:
                rig.cmd("can pdu online", timeout=1.0)
            if ctrl != 1:
                rig.cmd("can ctrl start", timeout=1.0)
            rig.count_frames((ID_SELFTEST, ID_NM), 0.5)

        # 收尾：自测帧和 PDU 模式恢复到其它回归脚本期望的状态
        rig.cmd("can auto off", timeout=1.0)
        rig.cmd("can pdu online", timeout=1.0)
    finally:
        try:
            rig.cmd("can auto off", timeout=1.0)
        except Exception:   # noqa: BLE001 - 收尾尽力而为
            pass
        rig.close_bus()
        rig.shell.close()

    print()
    ok_n = 0
    for name, ok, detail in results:
        print("  %s %s%s" % ("[ OK ]" if ok else "[FAIL]", name,
                            ("   (" + detail + ")") if detail else ""))
        if ok:
            ok_n += 1
    print()
    print("%d 项，通过 %d，失败 %d" % (len(results), ok_n, len(results) - ok_n))
    return 0 if ok_n == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
