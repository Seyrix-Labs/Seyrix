import json
import re
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

from phase9f_windows import process_cpu_seconds


if len(sys.argv) not in (9, 10):
    raise SystemExit(
        "usage: phase9f3_smp.py QEMU ISO ACCEL VCPUS DISPLAY SERIAL INPUT EVIDENCE_DIR [input|execution]"
    )

qemu, iso, accel, cpu_count, display, serial_backend, input_backend, evidence = sys.argv[1:9]
scenario = sys.argv[9] if len(sys.argv) == 10 else "input"
cpu_count = int(cpu_count)
if cpu_count not in (1, 2, 4):
    raise SystemExit("VCPUS must be 1, 2, or 4")
if scenario not in ("input", "execution"):
    raise SystemExit("SCENARIO must be input or execution")
if display not in ("none", "gtk"):
    raise SystemExit("DISPLAY must be none or gtk")
if serial_backend not in ("file", "stdio"):
    raise SystemExit("SERIAL must be file or stdio")
if input_backend not in ("qmp", "win32"):
    raise SystemExit("INPUT must be qmp or win32")
if input_backend == "win32" and display != "gtk":
    raise SystemExit("Win32 keyboard input requires DISPLAY=gtk")

out = Path(evidence).resolve()
out.mkdir(parents=True, exist_ok=False)
serial = out / "serial.log"
qemu_log_path = out / "qemu.log"
qmp_listener = socket.socket()
qmp_listener.bind(("127.0.0.1", 0))
qmp_port = qmp_listener.getsockname()[1]
qmp_listener.close()
gdb_listener = socket.socket()
gdb_listener.bind(("127.0.0.1", 0))
gdb_port = gdb_listener.getsockname()[1]
gdb_listener.close()

arguments = [
    qemu,
    "-machine", "q35,i8042=off",
    "-accel", accel,
    "-m", "128M",
    "-smp", str(cpu_count),
    "-cdrom", str(Path(iso).resolve()),
    "-boot", "order=d",
    "-display", "gtk,zoom-to-fit=on,keep-aspect-ratio=on" if display == "gtk" else "none",
    "-serial", f"file:{serial}" if serial_backend == "file" else "stdio",
    "-monitor", "none",
    "-no-reboot",
    "-no-shutdown",
    "-device", "qemu-xhci,id=xhci",
    "-device", "usb-kbd,id=keys,bus=xhci.0,port=1",
    "-device", "usb-mouse,id=mouse,bus=xhci.0,port=2",
    "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off",
    "-gdb", f"tcp:127.0.0.1:{gdb_port}",
]

result = {
    "status": "RUNNING",
    "accelerator": accel,
    "vcpus": cpu_count,
    "display": display,
    "scenario": scenario,
    "ramMiB": 128,
    "bootMode": "BIOS",
    "serialBackend": serial_backend,
    "inputBackend": input_backend,
    "physicalDisksAttached": False,
    "clock": "host time.monotonic_ns / Windows QPC",
    "clockResolutionNs": round(time.get_clock_info("monotonic").resolution * 1e9),
    "serialObserverPollIntervalMs": 1,
    "qemuArguments": arguments,
}
process = None
qmp_socket = None
qmp_stream = None
qemu_log = None
serial_capture = bytearray()
serial_lock = threading.Lock()
serial_reader = None
host_input = None


class ScenarioComplete(Exception):
    pass


def serial_bytes():
    if serial_backend == "stdio":
        with serial_lock:
            return bytes(serial_capture)
    try:
        return serial.read_bytes()
    except FileNotFoundError:
        return b""


def wait_serial(marker, timeout=90, after=0):
    deadline = time.monotonic() + timeout
    marker = marker.encode()
    while time.monotonic() < deadline:
        current = serial_bytes()
        if current[after:].count(marker):
            return current
        if process.poll() is not None:
            raise RuntimeError(
                f"QEMU exited {process.returncode}: {current[-3000:].decode(errors='replace')}"
            )
        time.sleep(0.001)
    raise TimeoutError(f"serial marker {marker!r} not seen: {serial_bytes()[-3000:]!r}")


def connect_qmp():
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        try:
            client = socket.create_connection(("127.0.0.1", qmp_port), timeout=5)
            stream = client.makefile("rwb", buffering=0)
            greeting = json.loads(stream.readline())
            return client, stream, greeting
        except OSError:
            if process.poll() is not None:
                raise RuntimeError(f"QEMU exited before QMP connect: {process.returncode}")
            time.sleep(0.05)
    raise TimeoutError("QMP did not open")


def qmp_command(execute, arguments=None):
    request = {"execute": execute}
    if arguments is not None:
        request["arguments"] = arguments
    qmp_stream.write(json.dumps(request).encode() + b"\n")
    while True:
        response = json.loads(qmp_stream.readline())
        if "event" in response:
            continue
        if "error" in response:
            raise RuntimeError(f"QMP {execute}: {response['error']}")
        return response.get("return")


def hmp(command):
    return qmp_command(
        "human-monitor-command", {"command-line": command}
    )


class Win32Keyboard:
    def __init__(self, pid):
        import ctypes
        from ctypes import wintypes

        self.ctypes = ctypes
        self.wintypes = wintypes
        self.user32 = ctypes.WinDLL("user32", use_last_error=True)
        self.user32.EnumWindows.argtypes = [ctypes.c_void_p, wintypes.LPARAM]
        self.user32.EnumWindows.restype = wintypes.BOOL
        self.user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        self.user32.GetWindowThreadProcessId.restype = wintypes.DWORD
        self.user32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
        self.user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        self.user32.GetWindowTextW.restype = ctypes.c_int
        self.user32.IsWindowVisible.argtypes = [wintypes.HWND]
        self.user32.IsWindow.argtypes = [wintypes.HWND]
        self.user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.c_void_p]
        self.user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.c_void_p]
        self.user32.GetCursorPos.argtypes = [ctypes.c_void_p]
        self.user32.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
        self.user32.SetForegroundWindow.argtypes = [wintypes.HWND]
        self.user32.GetForegroundWindow.restype = wintypes.HWND
        self.user32.GetKeyState.argtypes = [ctypes.c_int]
        self.user32.GetKeyState.restype = ctypes.c_short
        self.user32.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]
        self.user32.MapVirtualKeyW.restype = wintypes.UINT
        self.user32.SendInput.argtypes = [wintypes.UINT, ctypes.c_void_p, ctypes.c_int]
        self.user32.SendInput.restype = wintypes.UINT
        self.previous_foreground = self.user32.GetForegroundWindow()
        self.window, self.title = self._find_window(pid)
        self.caps_locked = bool(self.user32.GetKeyState(0x14) & 1)

        class KeyInput(ctypes.Structure):
            _fields_ = [
                ("wVk", wintypes.WORD), ("wScan", wintypes.WORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD),
                ("dwExtraInfo", ctypes.c_size_t),
            ]

        class MouseInput(ctypes.Structure):
            _fields_ = [
                ("dx", wintypes.LONG), ("dy", wintypes.LONG),
                ("mouseData", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.c_size_t),
            ]

        class HardwareInput(ctypes.Structure):
            _fields_ = [
                ("uMsg", wintypes.DWORD), ("wParamL", wintypes.WORD), ("wParamH", wintypes.WORD)
            ]

        class Point(ctypes.Structure):
            _fields_ = [("x", wintypes.LONG), ("y", wintypes.LONG)]

        class Rect(ctypes.Structure):
            _fields_ = [
                ("left", wintypes.LONG), ("top", wintypes.LONG),
                ("right", wintypes.LONG), ("bottom", wintypes.LONG),
            ]

        class InputUnion(ctypes.Union):
            _fields_ = [("ki", KeyInput), ("mi", MouseInput), ("hi", HardwareInput)]

        class Input(ctypes.Structure):
            _anonymous_ = ("payload",)
            _fields_ = [("type", wintypes.DWORD), ("payload", InputUnion)]

        self.Input = Input
        self.MouseInput = MouseInput
        self.Point = Point
        self.Rect = Rect
        if ctypes.sizeof(Input) != 40:
            raise RuntimeError(f"Unexpected Win32 INPUT size: {ctypes.sizeof(Input)}")
        self.previous_cursor = Point()
        self.user32.GetCursorPos(ctypes.byref(self.previous_cursor))
        self._focus()

    def _find_window(self, pid):
        ctypes = self.ctypes
        wintypes = self.wintypes
        matches = []
        callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def visit(hwnd, _):
            owner = wintypes.DWORD()
            self.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
            if owner.value == pid and self.user32.IsWindowVisible(hwnd):
                length = self.user32.GetWindowTextLengthW(hwnd)
                title = ctypes.create_unicode_buffer(max(2, length + 1))
                self.user32.GetWindowTextW(hwnd, title, len(title))
                matches.append((hwnd, title.value))
            return True

        callback = callback_type(visit)
        self.user32.EnumWindows(callback, 0)
        if not matches:
            raise RuntimeError(f"No visible GTK window found for QEMU PID {pid}")
        return max(matches, key=lambda item: bool(item[1]))

    def _focus(self):
        self.user32.SetForegroundWindow(self.window)
        time.sleep(0.15)
        if self.user32.GetForegroundWindow() != self.window:
            raise RuntimeError(
                f"Could not focus QEMU window {self.title!r}; refusing to send host keys"
            )
        rect = self.Rect()
        if not self.user32.GetClientRect(self.window, self.ctypes.byref(rect)):
            raise self.ctypes.WinError(self.ctypes.get_last_error())
        point = self.Point((rect.right - rect.left) // 2, (rect.bottom - rect.top) // 2)
        if not self.user32.ClientToScreen(self.window, self.ctypes.byref(point)):
            raise self.ctypes.WinError(self.ctypes.get_last_error())
        self.clientSize = [rect.right - rect.left, rect.bottom - rect.top]
        self.clickPointScreen = [point.x, point.y]
        if not self.user32.SetCursorPos(point.x, point.y):
            raise self.ctypes.WinError(self.ctypes.get_last_error())
        for flags in (0x0002, 0x0004):  # MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP
            item = self.Input()
            item.type = 0  # INPUT_MOUSE
            item.mi.dwFlags = flags
            sent = self.user32.SendInput(1, self.ctypes.byref(item), self.ctypes.sizeof(item))
            if sent != 1:
                raise self.ctypes.WinError(self.ctypes.get_last_error())
        time.sleep(0.1)

    def send(self, key, duration_ms):
        key_codes = {"backspace": 0x08, "ret": 0x0D, "-": 0xBD}
        virtual_key = key_codes.get(key, ord(key.upper()) if len(key) == 1 else None)
        if virtual_key is None:
            raise ValueError(f"Unsupported Win32 key: {key}")

        def inject(virtual_key, flags):
            item = self.Input()
            item.type = 1  # INPUT_KEYBOARD
            item.ki.wScan = self.user32.MapVirtualKeyW(virtual_key, 0)
            item.ki.dwFlags = flags | 0x0008  # KEYEVENTF_SCANCODE
            sent = self.user32.SendInput(1, self.ctypes.byref(item), self.ctypes.sizeof(item))
            if sent != 1:
                raise self.ctypes.WinError(self.ctypes.get_last_error())

        shifted = key.isalpha() and self.caps_locked
        if shifted:
            inject(0x10, 0)
        inject(virtual_key, 0)
        time.sleep(duration_ms / 1000)
        inject(virtual_key, 0x0002)  # KEYEVENTF_KEYUP
        if shifted:
            inject(0x10, 0x0002)

    def restore_focus(self):
        self.user32.SetCursorPos(self.previous_cursor.x, self.previous_cursor.y)
        if self.previous_foreground and self.user32.IsWindow(self.previous_foreground):
            self.user32.SetForegroundWindow(self.previous_foreground)

    def refocus(self):
        self._focus()
        return self.user32.GetForegroundWindow() == self.window


class GdbRemote:
    def __init__(self, port):
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.socket.settimeout(5)

    def _read_byte(self):
        value = self.socket.recv(1)
        if not value:
            raise ConnectionError("QEMU GDB stub closed the connection")
        return value

    def _read_packet(self):
        while self._read_byte() != b"$":
            pass
        payload = bytearray()
        while True:
            value = self._read_byte()
            if value == b"#":
                self._read_byte()
                self._read_byte()
                self.socket.sendall(b"+")
                return payload.decode(errors="replace")
            payload.extend(value)

    def request(self, payload):
        raw = payload.encode()
        checksum = sum(raw) & 0xFF
        self.socket.sendall(b"$" + raw + f"#{checksum:02x}".encode())
        while True:
            value = self._read_byte()
            if value == b"+":
                break
            if value == b"$":
                # Some QEMU versions send the stop reply before the ACK.
                body = bytearray()
                while True:
                    current = self._read_byte()
                    if current == b"#":
                        self._read_byte()
                        self._read_byte()
                        self.socket.sendall(b"+")
                        break
                    body.extend(current)
                return body.decode(errors="replace")
        return self._read_packet()

    def close(self):
        self.socket.close()


def inspect_gdb_threads(port):
    remote = GdbRemote(port)
    try:
        stop_reason = remote.request("?")
        features = remote.request("qSupported:multiprocess+;qXfer:features:read+")
        thread_ids = []
        thread_packets = []
        packet = remote.request("qfThreadInfo")
        while packet.startswith("m"):
            thread_packets.append(packet)
            thread_ids.extend(thread_id for thread_id in packet[1:].split(",") if thread_id)
            packet = remote.request("qsThreadInfo")
        if packet != "l":
            raise RuntimeError(f"unexpected GDB thread-list response: {packet!r}")
        states = []
        for thread_id in thread_ids:
            extra_hex = remote.request(f"qThreadExtraInfo,{thread_id}")
            try:
                extra = bytes.fromhex(extra_hex).decode(errors="replace")
            except ValueError:
                extra = extra_hex
            selected = remote.request(f"Hg{thread_id}")
            rip_hex = remote.request("p10")
            try:
                rip = int.from_bytes(bytes.fromhex(rip_hex), "little")
            except ValueError:
                rip = None
            states.append({
                "threadId": thread_id,
                "extraInfo": extra,
                "selectResult": selected,
                "ripHex": f"{rip:016x}" if rip is not None else None,
            })
        return {
            "stopReply": stop_reason,
            "features": features,
            "threadListPackets": thread_packets,
            "threads": states,
        }
    finally:
        remote.close()


def measure_cpu(label, seconds):
    start_wall = time.monotonic()
    start_cpu = process_cpu_seconds(process.pid)
    time.sleep(seconds)
    elapsed = time.monotonic() - start_wall
    used = process_cpu_seconds(process.pid) - start_cpu
    return {
        "phase": label,
        "durationSeconds": round(elapsed, 4),
        "qemuCpuSeconds": round(used, 4),
        "percentOfOneLogicalCpu": round(100 * used / elapsed, 2),
    }


def send_key(key, duration_ms=20):
    if input_backend == "win32":
        host_input.send(key, duration_ms)
    else:
        hmp(f"sendkey {key} {duration_ms}")


def type_character(key, echoed_char):
    before = serial_bytes().count(echoed_char.encode())
    send_key(key)
    observed = wait_for_char_count(echoed_char, before + 1)
    time.sleep(0.01)
    return observed


def wait_for_char_count(char, count, timeout=3):
    target = char.encode()
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        current = serial_bytes().count(target)
        if current >= count:
            return time.monotonic_ns()
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited during input: {serial_bytes()[-1000:]!r}")
        time.sleep(0.001)
    raise TimeoutError(f"did not observe echoed {char!r}: {serial_bytes()[-1000:]!r}")


def summarize(samples):
    ordered = sorted(samples)
    if not ordered:
        return {"count": 0}
    percentile = lambda p: ordered[min(len(ordered) - 1, int((len(ordered) - 1) * p))]
    return {
        "count": len(ordered),
        "medianMs": round(percentile(0.5), 3),
        "p95Ms": round(percentile(0.95), 3),
        "p99Ms": round(percentile(0.99), 3),
        "maxMs": round(ordered[-1], 3),
        "sampling": f"host QPC from {input_backend} key injection to serial echo observed by a 1 ms poll",
    }


try:
    qemu_log = open(qemu_log_path, "w", encoding="utf-8")
    if serial_backend == "stdio":
        process = subprocess.Popen(
            arguments, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=qemu_log
        )

        def collect_serial():
            while True:
                chunk = process.stdout.read1(4096)
                if not chunk:
                    return
                with serial_lock:
                    serial_capture.extend(chunk)

        serial_reader = threading.Thread(target=collect_serial, daemon=True)
        serial_reader.start()
    else:
        process = subprocess.Popen(arguments, stdout=qemu_log, stderr=qemu_log)
    qmp_socket, qmp_stream, greeting = connect_qmp()
    qmp_command("qmp_capabilities")
    result["qmpGreeting"] = greeting
    wait_serial("$ ")
    wait_serial("BOOT shell done")
    if input_backend == "win32":
        host_input = Win32Keyboard(process.pid)
        result["win32InputWindow"] = host_input.title
        result["win32WindowClientSize"] = host_input.clientSize
        result["win32ClickPointScreen"] = host_input.clickPointScreen
        result["win32CapsLockInitiallyEnabled"] = host_input.caps_locked
    result["bootSerialTail"] = serial_bytes()[-1200:].decode(errors="replace")

    # Inspect QEMU vCPU objects, then pause only for the GDB register snapshot.
    cpus = qmp_command("query-cpus-fast")
    result["qmpCpuStateAtPrompt"] = cpus
    try:
        result["qmpCpuDetailedStateAtPrompt"] = qmp_command("query-cpus")
    except RuntimeError as error:
        result["qmpCpuDetailedStateError"] = str(error)
    qmp_command("stop")
    result["hmpCpuInventoryAtPrompt"] = hmp("info cpus")
    result["gdbCpuExecutionAtPrompt"] = inspect_gdb_threads(gdb_port)
    qmp_command("cont")

    if scenario == "execution":
        result["idleCpu"] = measure_cpu("shell-idle", 5)
        aero_command = "aerocomp --perf"
        command_start = len(serial_bytes())
        for char in aero_command:
            key = char
            if input_backend == "qmp":
                key = {" ": "spc", "-": "minus"}.get(char, char)
            send_key(key)
            time.sleep(0.04)
        typed_text = serial_bytes()[command_start:].decode(errors="replace")
        typed_input = re.sub(r"USB xHCI ISR count: 0x[0-9a-fA-F]+\r?\n", "", typed_text)
        typed_input = re.sub(r"USB PHASE: [^\r\n]*\r?\n", "", typed_input)
        if aero_command not in typed_input:
            raise AssertionError(f"Aero command was not echoed completely: {typed_text[-200:]!r}")
        send_key("ret")
        wait_serial("AERO_SHELL_READY", timeout=90)
        for dx, dy in ((72, 90), (0, 90), (0, 90), (0, 90)):
            events = []
            if dx:
                events.append({"type": "rel", "data": {"axis": "x", "value": dx}})
            if dy:
                events.append({"type": "rel", "data": {"axis": "y", "value": dy}})
            qmp_command("input-send-event", {"events": events})
            time.sleep(0.01)
        qmp_command("input-send-event", {
            "events": [{"type": "btn", "data": {"button": "left", "down": True}}]
        })
        qmp_command("input-send-event", {
            "events": [{"type": "btn", "data": {"button": "left", "down": False}}]
        })
        wait_serial("AERO_APP_LAUNCH id=3", timeout=90)
        wait_serial("AERO_FRAME_PRESENTED id=3", timeout=90)
        result["qmpCpuStateDuringAero"] = qmp_command("query-cpus-fast")
        try:
            result["qmpCpuDetailedStateDuringAero"] = qmp_command("query-cpus")
        except RuntimeError as error:
            result["qmpCpuDetailedStateDuringAeroError"] = str(error)
        qmp_command("stop")
        result["gdbCpuExecutionDuringAero"] = inspect_gdb_threads(gdb_port)
        qmp_command("cont")
        result["status"] = "PASS"
        (out / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
        print(json.dumps({
            "status": result["status"],
            "scenario": scenario,
            "accelerator": accel,
            "vcpus": cpu_count,
            "gdbCpuExecutionAtPrompt": result["gdbCpuExecutionAtPrompt"],
            "qmpCpuStateDuringAero": result["qmpCpuStateDuringAero"],
            "gdbCpuExecutionDuringAero": result["gdbCpuExecutionDuringAero"],
            "idleCpu": result["idleCpu"],
        }, separators=(",", ":")))
        raise ScenarioComplete()

    result["idleCpu"] = measure_cpu("shell-idle", 5)

    # Individual key response: one printable key, observed in the serial echo,
    # then removed with one Backspace before the next sample.
    if host_input:
        result["win32FocusBeforeKeys"] = host_input.refocus()
    key_latencies_ms = []
    for _ in range(24):
        before = serial_bytes().count(b"x")
        start = time.monotonic_ns()
        send_key("x")
        observed = wait_for_char_count("x", before + 1)
        key_latencies_ms.append((observed - start) / 1_000_000)
        send_key("backspace")
        time.sleep(0.04)
    result["singleCharacterEcho"] = summarize(key_latencies_ms)

    # Sustained keyboard input and held Backspace are kept at the shell prompt.
    rapid = "abcdefghijklmnopqrstuvwx"
    rapid_start = len(serial_bytes())
    for char in rapid:
        type_character(char, char)
    serial_after_rapid = serial_bytes()[rapid_start:].decode(errors="replace")
    result["rapidSequentialInput"] = {
        "charactersSent": len(rapid),
        "allCharactersObservedInSerial": rapid in serial_after_rapid,
    }
    backspace_before = serial_bytes().count(b"\x08")
    send_key("backspace", 700)
    time.sleep(0.1)
    backspaces_observed = serial_bytes().count(b"\x08") - backspace_before
    result["heldBackspace"] = {
        "holdMs": 700,
        "backspaceEchoesObserved": backspaces_observed,
        "note": "This records current guest key-repeat behavior; it is not a latency score.",
    }

    # Clear any remaining command text, then submit a harmless shell command.
    for _ in range(40):
        send_key("backspace")
        time.sleep(0.04)
    prompt_count = serial_bytes().count(b"$ ")
    for char in "help":
        type_character(char, char)
    time.sleep(0.05)
    submit_start = time.monotonic_ns()
    send_key("ret")
    deadline = time.monotonic() + 10
    while serial_bytes().count(b"$ ") <= prompt_count:
        if time.monotonic() >= deadline:
            raise TimeoutError("shell prompt did not return after submitting help")
        if process.poll() is not None:
            raise RuntimeError("QEMU exited before shell prompt returned")
        time.sleep(0.001)
    result["commandSubmissionToPromptMs"] = round(
        (time.monotonic_ns() - submit_start) / 1_000_000, 3
    )

    # Exercise the xHCI mouse path while holding the QEMU process CPU-time clock.
    start_wall = time.monotonic()
    start_cpu = process_cpu_seconds(process.pid)
    event_count = 100
    for _ in range(event_count):
        qmp_command("input-send-event", {
            "events": [{"type": "rel", "data": {"axis": "x", "value": 1}}]
        })
    elapsed = time.monotonic() - start_wall
    cpu_used = process_cpu_seconds(process.pid) - start_cpu
    result["sustainedUsbMouseInput"] = {
        "qmpEvents": event_count,
        "elapsedSeconds": round(elapsed, 4),
        "qemuCpuSeconds": round(cpu_used, 4),
        "percentOfOneLogicalCpuDuringInjection": round(100 * cpu_used / elapsed, 2),
    }
    result["postInputCpu"] = measure_cpu("post-input-idle", 5)
    result["qmpCpuStateAfterInput"] = qmp_command("query-cpus-fast")
    qmp_command("stop")
    result["gdbCpuExecutionAfterInput"] = inspect_gdb_threads(gdb_port)
    qmp_command("cont")

    for char in "exit":
        type_character(char, char)
    time.sleep(0.05)
    send_key("ret")
    wait_serial("Phase5C interactive session recovered.", timeout=10)
    statistics_text = serial_bytes().decode(errors="replace")
    labels = {
        "keyboardDropped": "Phase5C keyboard dropped: ",
        "xhciIsrCalls": "Phase6A xHCI ISR calls: ",
        "xhciPollEvents": "Phase6A polled events: ",
        "xhciInterrupts": "Phase6A USB IRQs: ",
        "hidReports": "Phase6A HID reports: ",
        "unexpectedUsbEvents": "Phase6A unexpected events: ",
        "usbErrors": "Phase6A USB errors: ",
    }
    result["kernelInputStatistics"] = {}
    for key, label in labels.items():
        match = re.search(re.escape(label) + r"0x([0-9a-fA-F]+)", statistics_text)
        result["kernelInputStatistics"][key] = int(match.group(1), 16) if match else None

    result["status"] = "PASS"
    (out / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps({
        "status": result["status"],
        "scenario": scenario,
        "accelerator": accel,
        "vcpus": cpu_count,
        "display": display,
        "serialBackend": serial_backend,
        "inputBackend": input_backend,
        "gdbCpuExecutionAtPrompt": result["gdbCpuExecutionAtPrompt"],
        "gdbCpuExecutionAfterInput": result["gdbCpuExecutionAfterInput"],
        "gdbCpuExecutionDuringAero": result.get("gdbCpuExecutionDuringAero"),
        "qmpCpuDetailedStateAtPrompt": result.get("qmpCpuDetailedStateAtPrompt"),
        "idleCpu": result["idleCpu"],
        "singleCharacterEcho": result["singleCharacterEcho"],
        "rapidSequentialInput": result["rapidSequentialInput"],
        "heldBackspace": result["heldBackspace"],
        "commandSubmissionToPromptMs": result["commandSubmissionToPromptMs"],
        "sustainedUsbMouseInput": result["sustainedUsbMouseInput"],
        "postInputCpu": result["postInputCpu"],
        "kernelInputStatistics": result["kernelInputStatistics"],
    }, separators=(",", ":")))
except ScenarioComplete:
    pass
except BaseException as error:
    result.update(status="FAIL", error=str(error), serialTail=serial_bytes()[-3000:].decode(errors="replace"))
    (out / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    raise
finally:
    if qmp_stream:
        try:
            qmp_stream.close()
        except Exception:
            pass
    if qmp_socket:
        try:
            qmp_socket.close()
        except Exception:
            pass
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    if qemu_log:
        qemu_log.close()
    if serial_reader:
        serial_reader.join(timeout=1)
    if serial_backend == "stdio":
        (out / "serial.log").write_bytes(serial_bytes())
    if host_input:
        host_input.restore_focus()
