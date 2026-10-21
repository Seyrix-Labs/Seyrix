import json
import pathlib
import socket
import subprocess
import sys
import time


qemu, iso, accel, evidence = sys.argv[1:5]
out = pathlib.Path(evidence).resolve()
out.mkdir(parents=True, exist_ok=True)
serial = out / f"mouse-{accel}-serial.log"
serial.unlink(missing_ok=True)
listener = socket.socket()
listener.bind(("127.0.0.1", 0))
port = listener.getsockname()[1]
listener.close()
args = [
    qemu, "-machine", "q35,i8042=off", "-accel", accel, "-m", "128", "-smp", "1",
    "-cdrom", str(pathlib.Path(iso).resolve()), "-boot", "order=d", "-display", "none",
    "-serial", f"file:{serial}", "-no-reboot", "-no-shutdown",
    "-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,id=keys,bus=xhci.0,port=1",
    "-device", "usb-mouse,id=mouse,bus=xhci.0,port=2",
    "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off",
]
qemu_log = open(out / f"mouse-{accel}-qemu.log", "w", encoding="utf-8")
proc = subprocess.Popen(args, stdout=qemu_log, stderr=qemu_log)
sock = None
result = {
    "status": "RUNNING", "accelerator": accel, "bootMode": "BIOS",
    "physicalDisksAttached": False, "display": "headless QMP injection",
    "measurements": [],
}


def serial_text():
    return serial.read_text(errors="replace") if serial.exists() else ""


def connect_qmp():
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        try:
            return socket.create_connection(("127.0.0.1", port), timeout=5)
        except OSError:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited {proc.returncode}: {serial_text()[-2000:]}")
            time.sleep(0.05)
    raise TimeoutError("QMP connection timeout")


def wait_serial(marker, timeout=70):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = serial_text()
        if marker in content:
            return
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited {proc.returncode}: {content[-3000:]}")
        time.sleep(0.05)
    raise TimeoutError(f"serial marker {marker!r} missing: {serial_text()[-3000:]}")


try:
    sock = connect_qmp()
    stream = sock.makefile("rwb", buffering=0)
    stream.readline()

    def command(execute, arguments=None):
        request = {"execute": execute}
        if arguments is not None:
            request["arguments"] = arguments
        stream.write(json.dumps(request).encode() + b"\n")
        while True:
            response = json.loads(stream.readline())
            if "event" in response:
                continue
            if "error" in response:
                raise RuntimeError(response)
            return response.get("return")

    command("qmp_capabilities")
    wait_serial("$ ")
    for key in "aerocomp --mouse-diag":
        if key == " ":
            key = "spc"
        elif key == "-":
            key = "minus"
        command("human-monitor-command", {"command-line": f"sendkey {key} 35"})
    command("human-monitor-command", {"command-line": "sendkey ret 35"})
    wait_serial("AERO_SHELL_READY", 120)

    def read_ppm(path):
        data = path.read_bytes()
        index = 0

        def token():
            nonlocal index
            while index < len(data) and data[index] in b" \t\r\n":
                index += 1
            start = index
            while index < len(data) and data[index] not in b" \t\r\n":
                index += 1
            return data[start:index]

        assert token() == b"P6"
        width, height, maximum = int(token()), int(token()), int(token())
        assert maximum == 255
        if data[index:index + 2] == b"\r\n":
            index += 2
        elif index < len(data) and data[index] in b" \t\r\n":
            index += 1
        pixels = data[index:]
        assert len(pixels) == width * height * 3
        return width, height, pixels

    screen_number = 0

    def screenshot(label):
        global screen_number
        screen_number += 1
        path = out / f"mouse-{accel}-{screen_number:02d}-{label}.ppm"
        command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
        assert path.exists() and path.stat().st_size > 64
        return read_ppm(path)

    def diff_bounds(before, after):
        width, height, left = before
        other_width, other_height, right = after
        assert (width, height) == (other_width, other_height)
        xs, ys, changed = [], [], 0
        for offset in range(0, len(left), 3):
            if left[offset:offset + 3] != right[offset:offset + 3]:
                pixel = offset // 3
                xs.append(pixel % width)
                ys.append(pixel // width)
                changed += 1
        bounds = None if not changed else (min(xs), min(ys), max(xs), max(ys))
        return changed, bounds

    width, height, _ = (initial := screenshot("desktop"))
    assert (width, height) == (1280, 800), (width, height)
    mouse_x, mouse_y = width // 2, height // 2

    def move_by(dx, dy):
        global mouse_x, mouse_y
        events = []
        if dx:
            events.append({"type": "rel", "data": {"axis": "x", "value": dx}})
        if dy:
            events.append({"type": "rel", "data": {"axis": "y", "value": dy}})
        if events:
            command("input-send-event", {"events": events})
            mouse_x = max(0, min(width - 1, mouse_x + dx))
            mouse_y = max(0, min(height - 1, mouse_y + dy))
            time.sleep(0.18)

    def check_move(label, dx, dy):
        global current
        before_x, before_y = mouse_x, mouse_y
        before = current
        move_by(dx, dy)
        after = screenshot(label)
        changed, bounds = diff_bounds(before, after)
        moved_x, moved_y = abs(mouse_x - before_x), abs(mouse_y - before_y)
        if not moved_x and not moved_y:
            expected = 0
        else:
            expected = (moved_x + 4, moved_y + 11)
        observed = None if bounds is None else (bounds[2] - bounds[0] + 1, bounds[3] - bounds[1] + 1)
        assert (changed == 0 if expected == 0 else observed == expected), {
            "label": label, "delta": (dx, dy), "from": (before_x, before_y),
            "to": (mouse_x, mouse_y), "changedPixels": changed,
            "observedBounds": observed, "expectedBounds": expected,
        }
        result["measurements"].append({
            "label": label, "requestedDelta": [dx, dy],
            "cursorBefore": [before_x, before_y], "cursorAfter": [mouse_x, mouse_y],
            "changedPixels": changed, "changedBounds": bounds,
        })
        current = after

    current = initial
    check_move("small-y-positive", 0, 1)
    check_move("small-y-negative", 0, -1)
    check_move("y-positive-32", 0, 32)
    check_move("y-negative-32", 0, -32)
    check_move("x-positive-32", 32, 0)
    check_move("x-negative-32", -32, 0)
    check_move("diagonal-positive-24", 24, 24)
    check_move("diagonal-negative-24", -24, -24)
    check_move("large-positive-127", 127, 127)
    check_move("large-negative-128", -128, -128)
    check_move("recenter-one", 1, 1)

    def move_to(x, y):
        while mouse_x != x or mouse_y != y:
            dx = max(-100, min(100, x - mouse_x))
            dy = max(-100, min(100, y - mouse_y))
            move_by(dx, dy)

    move_to(width - 1, height - 1)
    current = screenshot("bottom-right-boundary")
    check_move("positive-boundary-clamp", 127, 127)
    move_to(0, 0)
    current = screenshot("top-left-boundary")
    check_move("negative-boundary-clamp", -128, -128)
    move_to(width // 2, height // 2)

    log = serial_text()
    assert "USB TRACE: HID mouse dx=00 dy=01 raw_x=00 raw_y=01 signed=(+0,+1)" in log, log[-4000:]
    assert "USB TRACE: HID mouse dx=00 dy=ff raw_x=00 raw_y=ff signed=(+0,-1)" in log, log[-4000:]
    assert "GFX TRACE: kernel event dx=+0 dy=+1 cursor=(640,401)" in log, log[-4000:]
    assert "AERO_MOUSE_TRACE: received_delta=(0,1) event=(640,401) cursor=(640,401)" in log, log[-4000:]
    assert "GFX TRACE: kernel event dx=+0 dy=-1 cursor=(640,400)" in log, log[-4000:]
    keyboard_trace_reports = log.count("USB TRACE: HID keyboard report:")
    xhci_trace_events = log.count("USB TRACE: xHCI event type:")
    assert keyboard_trace_reports <= 32, keyboard_trace_reports
    assert xhci_trace_events <= 32, xhci_trace_events
    result["keyboardTraceReports"] = keyboard_trace_reports
    result["xhciTraceEvents"] = xhci_trace_events
    result["status"] = "PASS"
    result["measurementsSource"] = "QMP relative USB mouse input and framebuffer screenshots; not physical mouse verification"
    (out / f"mouse-{accel}-result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"PASS: Phase 9F.1 QMP mouse movement, {accel.upper()}, signed HID, kernel, compositor and cursor pixels.")
finally:
    if sock:
        sock.close()
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    qemu_log.close()
    assert proc.poll() is not None, "QEMU process did not exit"
