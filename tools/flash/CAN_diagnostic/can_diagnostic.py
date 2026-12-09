"""PySide6 bench application for manual CAN, ISO-TP and UDS diagnostics."""

from __future__ import annotations

from dataclasses import dataclass
from functools import partial
import sys

import can
import isotp
from PySide6.QtCore import QObject, Qt, QThread, Signal, Slot
from PySide6.QtGui import QCloseEvent, QFontDatabase
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QComboBox, QDoubleSpinBox, QFormLayout, QHBoxLayout,
    QLabel, QLineEdit, QMainWindow, QMessageBox, QPlainTextEdit, QPushButton, QSpinBox, QSplitter,
    QTabWidget, QVBoxLayout, QWidget,
)

if __package__:
    from .pytester.isotp_transport import MAX_PAYLOAD_SIZE, IsoTp
    from .pytester.kvaser_bus import DEFAULT_BITRATE, DEFAULT_CHANNEL, KvaserBus
    from .pytester.log import log_output
    from .pytester.uds import UdsClient, UdsProtocolError
else:
    from pytester.isotp_transport import MAX_PAYLOAD_SIZE, IsoTp
    from pytester.kvaser_bus import DEFAULT_BITRATE, DEFAULT_CHANNEL, KvaserBus
    from pytester.log import log_output
    from pytester.uds import UdsClient, UdsProtocolError


@dataclass(frozen=True)
class UdsPreset:
    title: str
    prefix: str
    label: str = ""
    default: str = ""
    placeholder: str = ""
    size: int = 0
    ascii: bool = False


UDS_PRESETS = (
    UdsPreset("10 01 · 默认会话", "10 01"),
    UdsPreset("10 03 · 扩展会话", "10 03"),
    UdsPreset("10 02 · 编程会话 / 进入 Boot", "10 02"),
    UdsPreset("11 01 · 硬复位", "11 01"),
    UdsPreset("11 03 · 软复位", "11 03"),
    UdsPreset("14 · 清除 DTC", "14", "DTC（Hex）", placeholder="3 字节；FF FF FF 清全部", size=3),
    UdsPreset("19 01 · 查询 DTC 数量", "19 01", "状态掩码（Hex）", "FF", size=1),
    UdsPreset("19 02 · 按状态读取 DTC", "19 02", "状态掩码（Hex）", "FF", size=1),
    UdsPreset("19 0A · 列出支持的 DTC", "19 0A"),
    UdsPreset("22 · 读取 DID", "22", "DID（Hex）", "F190", "F190 VIN / F187 零件号", 2),
    UdsPreset("27 01 · 请求 Level 1 Seed", "27 01"),
    UdsPreset("27 02 · 发送 Level 1 Key", "27 02", "Key（Hex）", placeholder="4 字节", size=4),
    UdsPreset("2E F190 · 写 VIN", "2E F1 90", "VIN（ASCII）", placeholder="17 个字符", size=17, ascii=True),
    UdsPreset("31 01 FF00 · 擦除例程", "31 01 FF 00", "参数（Hex）", placeholder="地址 4 字节 + 大小 4 字节", size=8),
    UdsPreset("31 01 FF01 · 镜像完整性校验", "31 01 FF 01", "参数（Hex）",
              placeholder="地址 4 字节 + 大小 4 字节 + CRC 4 字节", size=12),
    UdsPreset("3E 00 · TesterPresent", "3E 00"),
    UdsPreset("3E 80 · TesterPresent（抑制肯定响应）", "3E 80"),
    UdsPreset("自定义 UDS 请求", "", "请求（Hex）", "22 F1 90", size=MAX_PAYLOAD_SIZE),
)


class BusWorker(QObject):
    traffic = Signal(str)
    completed = Signal(bool, object)

    def __init__(self) -> None:
        super().__init__()
        self._bus: KvaserBus | None = None

    @Slot(object)
    def run(self, operation) -> None:
        with log_output(self.traffic.emit):
            try:
                result = operation(self)
            except (TimeoutError, isotp.FlowControlTimeoutError, isotp.ConsecutiveFrameTimeoutError) as exc:
                self.completed.emit(False, f"超时 · {exc}")
            except (can.CanError, OSError, isotp.IsoTpError, UdsProtocolError, ValueError, RuntimeError) as exc:
                self.completed.emit(False, str(exc))
            else:
                self.completed.emit(True, result)

    def scan(self) -> list[dict]:
        return KvaserBus.list_channels()

    def connect_bus(self, channel: int, bitrate: int) -> str:
        self._bus = KvaserBus(channel, bitrate)
        return f"通道 {channel} 已连接 · {bitrate:,} bit/s"

    def disconnect_bus(self) -> str:
        if self._bus is not None:
            bus, self._bus = self._bus, None
            bus.close()
        return "已断开"

    def _connected_bus(self) -> KvaserBus:
        if self._bus is None:
            raise RuntimeError("请先连接 Kvaser 通道")
        return self._bus

    def can_send(self, frame: can.Message, timeout: float) -> str:
        self._connected_bus().send(frame, timeout=timeout)
        return "已发送 1 帧"

    def can_receive(self, can_id: int | None, extended: bool, count: int, timeout: float) -> str:
        frames = self._connected_bus().receive(arbitration_id=can_id, extended=extended,
                                               count=count, timeout=timeout)
        if len(frames) < count:
            return f"接收超时 · 已收到 {len(frames)} / {count} 帧"
        return f"已收到 {len(frames)} 帧"

    def isotp_operation(self, action: str, tx_id: int, rx_id: int, extended: bool,
                        payload: bytes, timeout: float) -> str:
        session = IsoTp(self._connected_bus(), tx_id=tx_id, rx_id=rx_id, extended=extended)
        if action == "send":
            session.send(payload, timeout=timeout)
            return f"已发送 {len(payload)} 字节"
        reply = (session.receive(timeout=timeout) if action == "receive"
                 else session.request(payload, timeout=timeout))
        return f"已收到完整 ISO-TP 报文 · {len(reply)} 字节"

    def uds_operation(self, tx_id: int, rx_id: int, extended: bool,
                      payload: bytes, timeout: float) -> str:
        client = UdsClient(IsoTp(self._connected_bus(), tx_id=tx_id, rx_id=rx_id, extended=extended))
        if payload == b"\x3E\x80":
            client.tester_present_suppressed(timeout=timeout)
            return "已发送 TesterPresent · 抑制肯定响应"
        if payload == b"\x3E\x00":
            reply = client.tester_present(timeout=timeout)
        elif len(payload) == 3 and payload[0] == 0x22:
            reply = client.read_did(int.from_bytes(payload[1:], "big"), timeout=timeout)
        else:
            reply = client.request(payload, timeout=timeout)
        if not reply.positive:
            return f"UDS 否定响应 · NRC 0x{reply.nrc:02X}"
        if payload == b"\x22\xF1\x90":
            vin = reply.payload[3:].decode("ascii", errors="replace")
            return f"UDS 肯定响应 · VIN {vin}"
        if payload == b"\x22\xF1\x87":
            part_number = reply.payload[3:].decode("ascii", errors="replace")
            return f"UDS 肯定响应 · 零件号 {part_number}"
        if reply.payload[:2] == b"\x59\x01" and len(reply.payload) == 6:
            return f"UDS 肯定响应 · DTC 数量 {int.from_bytes(reply.payload[4:6], 'big')}"
        if (reply.payload[:2] in (b"\x59\x02", b"\x59\x0A") and len(reply.payload) >= 3
                and (len(reply.payload) - 3) % 4 == 0):
            return f"UDS 肯定响应 · 收到 {(len(reply.payload) - 3) // 4} 条 DTC 记录"
        return f"UDS 肯定响应 · {len(reply.payload)} 字节"


class DiagnosticWindow(QMainWindow):
    submit = Signal(object)

    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("CAN 诊断台")
        self.resize(1150, 720)
        self.setMinimumSize(860, 550)
        self._busy = False
        self._connected = False
        self._closing = False
        self._stopped = False
        self._job = ""

        self._worker_thread = QThread(self)
        self._worker = BusWorker()
        self._worker.moveToThread(self._worker_thread)
        self.submit.connect(self._worker.run)
        self._worker.completed.connect(self._completed)
        self._worker.traffic.connect(self._append_log)
        self._worker_thread.finished.connect(self._worker.deleteLater)
        self._worker_thread.finished.connect(self._thread_stopped)

        self._build_window()
        self._sync_controls()
        self._worker_thread.start()

    def _build_window(self) -> None:
        central = QWidget()
        layout = QVBoxLayout(central)
        layout.setContentsMargins(24, 20, 24, 20)
        layout.setSpacing(14)
        self.setCentralWidget(central)

        heading = QHBoxLayout()
        title = QLabel("CAN 诊断台")
        title.setObjectName("title")
        heading.addWidget(title)
        heading.addStretch()
        self.connection_status = QLabel("未连接")
        self.connection_status.setObjectName("connectionStatus")
        heading.addWidget(self.connection_status)
        layout.addLayout(heading)

        connection = QWidget()
        connection.setObjectName("panel")
        row = QHBoxLayout(connection)
        row.setContentsMargins(14, 10, 14, 10)
        self.channels = QComboBox()
        self.channels.setMinimumContentsLength(18)
        self.channels.setEditable(True)
        self.channels.setInsertPolicy(QComboBox.InsertPolicy.NoInsert)
        self.channels.addItem(str(DEFAULT_CHANNEL), DEFAULT_CHANNEL)
        self.bitrate = QSpinBox()
        self.bitrate.setRange(1_000, 1_000_000)
        self.bitrate.setValue(DEFAULT_BITRATE)
        self.bitrate.setSuffix(" bit/s")
        self.scan_button = QPushButton("扫描")
        self.scan_button.clicked.connect(lambda: self._queue(BusWorker.scan, "scan", "正在扫描 Kvaser…"))
        self.connect_button = QPushButton("连接")
        self.connect_button.setObjectName("primary")
        self.connect_button.clicked.connect(self._toggle_connection)
        row.addWidget(QLabel("Kvaser 通道"))
        row.addWidget(self.channels, 1)
        row.addWidget(self.scan_button)
        row.addSpacing(10)
        row.addWidget(QLabel("波特率"))
        row.addWidget(self.bitrate)
        row.addWidget(self.connect_button)
        layout.addWidget(connection)

        split = QSplitter(Qt.Orientation.Horizontal)
        self.tabs = QTabWidget()
        self.tabs.addTab(self._can_page(), "CAN")
        self.tabs.addTab(self._isotp_page(), "ISO-TP")
        self.tabs.addTab(self._uds_page(), "UDS")
        split.addWidget(self.tabs)

        traffic = QWidget()
        traffic.setObjectName("panel")
        traffic_layout = QVBoxLayout(traffic)
        traffic_layout.setContentsMargins(14, 12, 14, 14)
        traffic_heading = QHBoxLayout()
        label = QLabel("报文日志")
        label.setObjectName("sectionTitle")
        traffic_heading.addWidget(label)
        traffic_heading.addStretch()
        clear = QPushButton("清空")
        traffic_heading.addWidget(clear)
        traffic_layout.addLayout(traffic_heading)
        self.traffic = QPlainTextEdit()
        self.traffic.setReadOnly(True)
        self.traffic.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self.traffic.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self.traffic.setMaximumBlockCount(2000)
        self.traffic.setPlaceholderText("发送或接收后显示报文")
        clear.clicked.connect(self.traffic.clear)
        traffic_layout.addWidget(self.traffic, 1)
        split.addWidget(traffic)
        split.setSizes([455, 620])
        split.setStretchFactor(0, 0)
        split.setStretchFactor(1, 1)
        split.setChildrenCollapsible(False)
        layout.addWidget(split, 1)
        self.result = QLabel("请选择 Kvaser 通道并连接")
        self.result.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        self.result.setWordWrap(True)
        self.result.setObjectName("result")
        layout.addWidget(self.result)

    @staticmethod
    def _page() -> tuple[QWidget, QVBoxLayout, QFormLayout]:
        page = QWidget()
        layout = QVBoxLayout(page)
        layout.setContentsMargins(20, 22, 20, 18)
        layout.setSpacing(18)
        form = QFormLayout()
        form.setFieldGrowthPolicy(QFormLayout.FieldGrowthPolicy.AllNonFixedFieldsGrow)
        form.setVerticalSpacing(12)
        form.setHorizontalSpacing(14)
        layout.addLayout(form)
        return page, layout, form

    @staticmethod
    def _timeout(default: float) -> QDoubleSpinBox:
        timeout = QDoubleSpinBox()
        timeout.setRange(0.05, 60.0)
        timeout.setDecimals(2)
        timeout.setValue(default)
        timeout.setSuffix(" s")
        return timeout

    @staticmethod
    def _buttons(layout: QVBoxLayout, *actions) -> None:
        row = QHBoxLayout()
        for label, callback in actions:
            button = QPushButton(label)
            button.clicked.connect(lambda _checked=False, run=callback: run())
            row.addWidget(button)
        layout.addLayout(row)

    def _can_page(self) -> QWidget:
        page, layout, form = self._page()
        self.can_tx = QLineEdit("7E0")
        self.can_rx = QLineEdit()
        self.can_rx.setPlaceholderText("留空接收所有 ID")
        self.can_data = QLineEdit("02 3E 00 CC CC CC CC CC")
        self.can_extended = QCheckBox("29 位 ID")
        self.can_count = QSpinBox()
        self.can_count.setRange(1, 1000)
        self.can_timeout = self._timeout(2.0)
        for label, widget in (("发送 ID", self.can_tx), ("接收过滤 ID", self.can_rx),
                              ("数据（Hex）", self.can_data), ("帧格式", self.can_extended),
                              ("接收帧数", self.can_count), ("超时", self.can_timeout)):
            form.addRow(label, widget)
        self._buttons(layout, ("发送帧", partial(self._start_action, "can", "send")),
                      ("接收帧", partial(self._start_action, "can", "receive")))
        layout.addStretch()
        return page

    def _isotp_page(self) -> QWidget:
        page, layout, form = self._page()
        self.tp_tx = QLineEdit("7E0")
        self.tp_rx = QLineEdit("7E8")
        self.tp_extended = QCheckBox("29 位 ID")
        self.tp_data = QLineEdit("22 F1 90")
        self.tp_timeout = self._timeout(2.0)
        for label, widget in (("发送 ID", self.tp_tx), ("接收 ID", self.tp_rx),
                              ("帧格式", self.tp_extended), ("ISO-TP 载荷（Hex）", self.tp_data),
                              ("超时", self.tp_timeout)):
            form.addRow(label, widget)
        self._buttons(layout, ("发送整包", partial(self._start_action, "isotp", "send")),
                      ("接收整包", partial(self._start_action, "isotp", "receive")),
                      ("请求并等响应", partial(self._start_action, "isotp", "request")))
        layout.addStretch()
        return page

    def _uds_page(self) -> QWidget:
        page, layout, form = self._page()
        self.uds_tx = QLineEdit("7E0")
        self.uds_rx = QLineEdit("7E8")
        self.uds_extended = QCheckBox("29 位 ID")
        self.uds_service = QComboBox()
        for preset in UDS_PRESETS:
            self.uds_service.addItem(preset.title, preset.prefix)
        self.uds_argument_label = QLabel()
        self.uds_argument = QLineEdit()
        self.uds_timeout = self._timeout(6.0)
        for label, widget in (("请求 ID", self.uds_tx), ("响应 ID", self.uds_rx),
                              ("帧格式", self.uds_extended), ("服务", self.uds_service),
                              (self.uds_argument_label, self.uds_argument), ("总超时", self.uds_timeout)):
            form.addRow(label, widget)
        self.uds_service.currentIndexChanged.connect(self._show_uds_parameter)
        self.uds_service.setCurrentIndex(self.uds_service.findData("3E 00"))
        self._buttons(layout, ("发送所选服务", partial(self._start_action, "uds", "request")))
        layout.addStretch()
        return page

    @Slot(int)
    def _show_uds_parameter(self, index: int) -> None:
        preset = UDS_PRESETS[index]
        self.uds_argument_label.setText(preset.label)
        self.uds_argument_label.setVisible(bool(preset.label))
        self.uds_argument.setVisible(bool(preset.label))
        self.uds_argument.setPlaceholderText(preset.placeholder)
        self.uds_argument.setText(preset.default)

    def _uds_payload(self) -> bytes:
        preset = UDS_PRESETS[self.uds_service.currentIndex()]
        prefix = bytes.fromhex(preset.prefix)
        if not preset.label:
            return prefix

        text = self.uds_argument.text()
        if preset.ascii:
            if len(text) != preset.size or not text.isascii() or not text.isprintable():
                raise ValueError(f"VIN 必须为 {preset.size} 个可打印 ASCII 字符")
            return prefix + text.encode("ascii")

        parameter = self._payload(text, required=True, limit=preset.size)
        if prefix and len(parameter) != preset.size:
            raise ValueError(f"{preset.label}必须为 {preset.size} 字节")
        return prefix + parameter

    def _confirm_uds_action(self, payload: bytes) -> bool:
        sid = payload[0]
        effect = {
            0x11: "复位 ECU，中断当前应用与诊断连接。",
            0x14: "清除所选 ECU 的故障码记录。",
            0x2E: "写入 ECU 数据，VIN 写入会保存至 NvM。",
            0x34: "启动 ECU 下载。",
            0x36: "向 ECU 传输下载数据。",
            0x37: "结束 ECU 下载。",
            0x3D: "写入 ECU 内存。",
        }.get(sid)
        if sid == 0x10 and len(payload) >= 2 and (payload[1] & 0x7F) == 0x02:
            effect = "进入编程会话，App 可能重启进入 Boot。"
        elif sid == 0x31 and payload[:4] != b"\x31\x01\xFF\x01":
            effect = "执行 ECU 例程，擦除例程会修改 Flash。"
        if effect is None:
            return True
        choice = QMessageBox.question(self, "确认发送", effect, QMessageBox.StandardButton.Yes |
                                      QMessageBox.StandardButton.No, QMessageBox.StandardButton.No)
        return choice == QMessageBox.StandardButton.Yes

    @staticmethod
    def _hex(text: str, label: str, limit: int) -> int:
        try:
            value = int(text, 16)
        except ValueError:
            raise ValueError(f"{label}必须是十六进制数") from None
        if not 0 <= value <= limit:
            raise ValueError(f"{label}必须在 0 到 0x{limit:X} 之间")
        return value

    @staticmethod
    def _payload(text: str, *, required: bool, limit: int) -> bytes:
        try:
            data = bytes.fromhex(text)
        except ValueError:
            raise ValueError("数据必须由完整的十六进制字节组成，例如 22 F1 90") from None
        if len(data) > limit or (required and not data):
            raise ValueError(f"数据长度必须为 {1 if required else 0} 到 {limit} 字节")
        return data

    def _address(self, tx: QLineEdit, rx: QLineEdit, use_extended: QCheckBox) -> tuple[int, int, bool]:
        extended = use_extended.isChecked()
        limit = 0x1FFFFFFF if extended else 0x7FF
        tx_id = self._hex(tx.text(), "发送 ID", limit)
        rx_id = self._hex(rx.text(), "接收 ID", limit)
        if tx_id == rx_id:
            raise ValueError("发送 ID 和接收 ID 必须不同")
        return tx_id, rx_id, extended

    def _start_action(self, layer: str, action: str) -> None:
        if self._busy or not self._connected:
            return
        try:
            if layer == "can":
                extended = self.can_extended.isChecked()
                limit = 0x1FFFFFFF if extended else 0x7FF
                if action == "send":
                    can_id = self._hex(self.can_tx.text(), "发送 ID", limit)
                    data = self._payload(self.can_data.text(), required=False, limit=8)
                    frame = KvaserBus.make_frame(can_id, data, extended=extended)
                    operation = partial(BusWorker.can_send, frame=frame, timeout=self.can_timeout.value())
                else:
                    text = self.can_rx.text().strip()
                    can_id = self._hex(text, "接收过滤 ID", limit) if text else None
                    operation = partial(BusWorker.can_receive, can_id=can_id, extended=extended,
                                        count=self.can_count.value(), timeout=self.can_timeout.value())
            elif layer == "isotp":
                tx_id, rx_id, extended = self._address(self.tp_tx, self.tp_rx, self.tp_extended)
                data = (b"" if action == "receive" else
                        self._payload(self.tp_data.text(), required=True, limit=MAX_PAYLOAD_SIZE))
                operation = partial(BusWorker.isotp_operation, action=action, tx_id=tx_id, rx_id=rx_id,
                                    extended=extended, payload=data, timeout=self.tp_timeout.value())
            else:
                tx_id, rx_id, extended = self._address(self.uds_tx, self.uds_rx, self.uds_extended)
                payload = self._uds_payload()
                if not self._confirm_uds_action(payload):
                    self.result.setText("已取消发送")
                    return
                operation = partial(BusWorker.uds_operation, tx_id=tx_id, rx_id=rx_id,
                                    extended=extended, payload=payload, timeout=self.uds_timeout.value())
        except ValueError as exc:
            self.result.setText(str(exc))
            return
        self._queue(operation, layer, "正在处理报文…")

    def _toggle_connection(self) -> None:
        if self._connected:
            self._queue(BusWorker.disconnect_bus, "disconnect", "正在断开…")
            return
        try:
            index = self.channels.currentIndex()
            if index >= 0 and self.channels.currentText() == self.channels.itemText(index):
                channel = self.channels.itemData(index)
            else:
                channel = int(self.channels.currentText())
            if channel < 0:
                raise ValueError
        except (TypeError, ValueError):
            self.result.setText("请选择 Kvaser 通道或输入非负索引")
            return
        bitrate = self.bitrate.value()
        self._queue(partial(BusWorker.connect_bus, channel=channel, bitrate=bitrate),
                    "connect", "正在连接…")

    def _queue(self, operation, job: str, status: str) -> None:
        if self._busy:
            return
        self._busy = True
        self._job = job
        self.result.setText(status)
        self._sync_controls()
        self.submit.emit(operation)

    def _sync_controls(self) -> None:
        idle = not self._busy and not self._closing
        for control in (self.channels, self.bitrate, self.scan_button):
            control.setEnabled(idle and not self._connected)
        self.connect_button.setEnabled(idle)
        self.connect_button.setText("断开" if self._connected else "连接")
        for index in range(self.tabs.count()):
            self.tabs.widget(index).setEnabled(idle and self._connected)

    @Slot(str)
    def _append_log(self, line: str) -> None:
        self.traffic.appendPlainText(line)

    @Slot(bool, object)
    def _completed(self, ok: bool, result) -> None:
        self._busy = False
        if self._job == "shutdown":
            self._worker_thread.quit()
            return
        if self._job == "connect" and ok:
            self._connected = True
            self.connection_status.setText(result)
        elif self._job == "disconnect":
            self._connected = False
            self.connection_status.setText("未连接")
        if self._job == "scan" and ok:
            self._load_channels(result)
            self.result.setText(f"发现 {len(result)} 个 Kvaser 通道" if result else "未发现 Kvaser 通道")
        else:
            self.result.setText(str(result))
        if self._closing:
            self._queue(BusWorker.disconnect_bus, "shutdown", "正在关闭连接…")
        else:
            self._sync_controls()

    def _load_channels(self, channels: list[dict]) -> None:
        previous = self.channels.currentText()
        index = self.channels.currentIndex()
        selected = (self.channels.itemData(index) if index >= 0 and previous == self.channels.itemText(index)
                    else int(previous) if previous.isdecimal() else DEFAULT_CHANNEL)
        self.channels.clear()
        for channel in channels:
            number = channel["channel"]
            name = channel.get("device_name", "Kvaser")
            self.channels.addItem(f"{number} · {name}", number)
        index = self.channels.findData(selected)
        if index < 0:
            self.channels.setCurrentText(str(selected))
        else:
            self.channels.setCurrentIndex(index)

    def closeEvent(self, event: QCloseEvent) -> None:
        if self._stopped:
            event.accept()
            return
        event.ignore()
        self._closing = True
        if self._busy:
            self.result.setText("正在等待当前操作结束…")
            self._sync_controls()
        else:
            self._queue(BusWorker.disconnect_bus, "shutdown", "正在关闭连接…")

    @Slot()
    def _thread_stopped(self) -> None:
        self._stopped = True
        self.close()


STYLE = """
QMainWindow { background: #101822; }
QWidget { color: #e5edf6; font-size: 14px; }
QLabel#title { font-size: 28px; font-weight: 650; }
QLabel#sectionTitle { font-weight: 650; }
QLabel#connectionStatus { color: #76d4cc; }
QLabel#result { background: #182535; border-radius: 6px; padding: 10px; }
QWidget#panel, QTabWidget::pane { background: #172130; border: 1px solid #2b3b4c; border-radius: 8px; }
QTabBar::tab { background: #1d2a3a; color: #acbfd1; padding: 11px 24px; margin-right: 4px;
               border-top-left-radius: 6px; border-top-right-radius: 6px; }
QTabBar::tab:selected { background: #273a4b; color: #9ce9df; }
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit {
    background: #101a26; border: 1px solid #36495d; border-radius: 5px; padding: 5px 8px;
    selection-background-color: #267e77; color: #e5edf6;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color: #65c9bc; }
QComboBox QAbstractItemView { background: #1d2a3a; selection-background-color: #267e77; }
QPlainTextEdit { color: #a8e4db; }
QPushButton { background: #293b4e; border: 1px solid #42576b; border-radius: 6px; padding: 7px 12px; }
QPushButton:hover { background: #36516a; }
QPushButton#primary { background: #77d7c8; color: #102420; border-color: #77d7c8; font-weight: 650; }
QPushButton#primary:hover { background: #9ce9df; }
QWidget:disabled, QPushButton#primary:disabled { color: #8b9aab; }
QPushButton#primary:disabled { background: #273647; border-color: #42576b; }
QSplitter::handle { width: 10px; background: #101822; }
"""


def main() -> int:
    app = QApplication(sys.argv)
    app.setStyle("Fusion")
    app.setStyleSheet(STYLE)
    window = DiagnosticWindow()
    window.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
