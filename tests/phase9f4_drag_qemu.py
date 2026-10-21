"""Deterministic Aero window-drag and presentation-path regression for Phase 9F.4."""

import json
import re
import socket
import subprocess
import sys
import time
from pathlib import Path


if len(sys.argv) != 5:
    raise SystemExit("usage: phase9f4_drag_qemu.py QEMU ISO ACCEL EVIDENCE_DIR")

qemu, iso, accel, evidence = sys.argv[1:]
if accel not in ("tcg", "whpx"):
    raise SystemExit("ACCEL must be tcg or whpx")
out = Path(evidence).resolve()
out.mkdir(parents=True, exist_ok=True)
serial = out / f"drag-{accel}-serial.log"
serial.unlink(missing_ok=True)
qemu_log_path = out / f"drag-{accel}-qemu.log"
listener = socket.socket()
listener.bind(("127.0.0.1", 0))
port = listener.getsockname()[1]
listener.close()
args = [
    qemu, "-machine", "q35,i8042=off", "-accel", accel, "-m", "128", "-smp", "1",
    "-cdrom", str(Path(iso).resolve()), "-boot", "order=d", "-display", "none",
    "-serial", f"file:{serial}", "-no-reboot", "-no-shutdown",
    "-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,id=keys,bus=xhci.0,port=1",
    "-device", "usb-mouse,id=mouse,bus=xhci.0,port=2",
    "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off",
]
result = {
    "status": "RUNNING", "accelerator": accel, "vcpus": 1, "ramMiB": 128,
    "bootMode": "BIOS", "display": "none", "physicalDisksAttached": False,
    "qemuArguments": args,
    "timingLimitations": "QEMU observes the software presentation path, not physical panel scanout or tear-free behavior.",
}
qemu_log = open(qemu_log_path, "w", encoding="utf-8")
proc = subprocess.Popen(args, stdout=qemu_log, stderr=qemu_log)
sock = None
stream = None
mouse_x, mouse_y = 640, 400
screen_number = 0


def serial_text():
    return serial.read_text(errors="replace") if serial.exists() else ""


def wait_serial(marker, timeout=45):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = serial_text()
        if marker in content:
            return
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited {proc.returncode}: {content[-3000:]}")
        time.sleep(0.01)
    raise TimeoutError(f"serial marker {marker!r} missing: {serial_text()[-3000:]}")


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
            raise RuntimeError(response["error"])
        return response.get("return")


def send_key(key):
    command("human-monitor-command", {"command-line": f"sendkey {key} 35"})
    time.sleep(0.03)


def type_line(value):
    for char in value + "\n":
        send_key({" ": "spc", "\n": "ret", "/": "slash", "-": "minus"}.get(char, char))


def send_relative(dx, dy):
    global mouse_x, mouse_y
    events = []
    if dx:
        events.append({"type": "rel", "data": {"axis": "x", "value": dx}})
    if dy:
        events.append({"type": "rel", "data": {"axis": "y", "value": dy}})
    if events:
        command("input-send-event", {"events": events})
        mouse_x = max(0, min(1279, mouse_x + dx))
        mouse_y = max(0, min(799, mouse_y + dy))


def move_pointer_to(x, y, delay=0.01):
    while mouse_x != x or mouse_y != y:
        dx = max(-4, min(4, x - mouse_x))
        dy = max(-4, min(4, y - mouse_y))
        send_relative(dx, dy)
        if delay:
            time.sleep(delay)
    if delay:
        time.sleep(0.15)


def click():
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]})
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]})


def read_ppm(path):
    data = path.read_bytes()
    index = 0

    def token():
        nonlocal index
        while index < len(data):
            if data[index] in b" \t\r\n":
                index += 1
                continue
            if data[index] == 35:
                while index < len(data) and data[index] not in b"\r\n":
                    index += 1
                continue
            break
        start = index
        while index < len(data) and data[index] not in b" \t\r\n":
            index += 1
        return data[start:index]

    magic, width, height, maximum = token(), int(token()), int(token()), int(token())
    if magic != b"P6" or maximum != 255:
        raise RuntimeError("unexpected screendump format")
    if data[index:index + 2] == b"\r\n":
        index += 2
    elif index < len(data):
        index += 1
    pixels = data[index:]
    if len(pixels) != width * height * 3:
        raise RuntimeError("truncated screendump")
    return width, height, pixels


def take(label):
    global screen_number
    screen_number += 1
    path = out / f"drag-{accel}-{screen_number:02d}-{label}.ppm"
    command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
    return read_ppm(path)


def take_stable(label, timeout=10, interval=0.05):
    global screen_number
    screen_number += 1
    path = out / f"drag-{accel}-{screen_number:02d}-{label}.ppm"
    started = time.monotonic()
    deadline = started + timeout
    previous = None
    stable_samples = 0
    while time.monotonic() < deadline:
        command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
        current = read_ppm(path)
        if previous is not None and current[2] == previous[2]:
            stable_samples += 1
            if stable_samples >= 2:
                return current, round((time.monotonic() - started) * 1000, 3)
        else:
            stable_samples = 0
        previous = current
        time.sleep(interval)
    raise TimeoutError(f"screen did not settle after {timeout}s: {label}")


def crop(image, x, y, width, height):
    image_width, image_height, pixels = image
    if x < 0 or y < 0 or x + width > image_width or y + height > image_height:
        raise RuntimeError(f"crop outside screenshot: {(x, y, width, height)} / {(image_width, image_height)}")
    return b"".join(
        pixels[(row * image_width + x) * 3:(row * image_width + x + width) * 3]
        for row in range(y, y + height)
    )


def pixel_match_ratio(left, right):
    if len(left) != len(right) or len(left) % 3:
        return 0.0
    total = len(left) // 3
    matches = sum(left[index:index + 3] == right[index:index + 3] for index in range(0, len(left), 3))
    return matches / total if total else 1.0


def pixel_difference_count(left, right):
    if len(left) != len(right) or len(left) % 3:
        raise RuntimeError("pixel comparison dimensions differ")
    return sum(left[index:index + 3] != right[index:index + 3] for index in range(0, len(left), 3))


try:
    stream = None
    sock = connect_qmp()
    stream = sock.makefile("rwb", buffering=0)
    stream.readline()
    command("qmp_capabilities")
    wait_serial("$ ")
    type_line("aerocomp --perf")
    wait_serial("AERO_SHELL_READY")
    desktop = take("desktop")
    if desktop[:2] != (1280, 800):
        raise RuntimeError(f"unexpected desktop size {desktop[:2]}")

    move_pointer_to(712, 760)
    click()
    wait_serial("AERO_FRAME_PRESENTED id=3")
    time.sleep(0.15)
    initial_position = (400, 200)
    initial_window = (initial_position[0], initial_position[1], 648, 378)
    start_x, start_y = 480, 208
    move_pointer_to(start_x, start_y)
    initial, initial_settle_ms = take_stable("window-initial")

    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]})
    time.sleep(0.1)
    drag_events = 0
    drag_started = time.monotonic_ns()
    steps = max(1, (max(200, 160) + 2) // 3)
    sent_x = sent_y = 0
    for step in range(1, steps + 1):
        next_x = round(200 * step / steps)
        next_y = round(160 * step / steps)
        send_relative(next_x - sent_x, next_y - sent_y)
        sent_x, sent_y = next_x, next_y
        drag_events += 1
        time.sleep(0.02)
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]})
    drag_elapsed_ms = round((time.monotonic_ns() - drag_started) / 1_000_000, 3)
    final_position = (initial_position[0] + 200, initial_position[1] + 160)
    if final_position != (600, 360):
        raise AssertionError("test drag path calculation changed unexpectedly")
    dragged, drag_settle_ms = take_stable("window-dragged")
    move_pointer_to(50, 750)
    final, final_settle_ms = take_stable("window-final")

    new_window = (final_position[0], final_position[1], initial_window[2], initial_window[3])
    static_window_height = 184
    moved_window_static_match = pixel_match_ratio(
        crop(initial, *initial_window[:2], initial_window[2], static_window_height),
        crop(dragged, new_window[0], new_window[1], new_window[2], static_window_height),
    )
    scroll_list_differences = pixel_difference_count(
        crop(initial, initial_window[0], initial_window[1] + static_window_height,
             initial_window[2], initial_window[3] - static_window_height),
        crop(dragged, new_window[0], new_window[1] + static_window_height,
             new_window[2], new_window[3] - static_window_height),
    )
    shadow_extent = 6
    shadow_top_extent = 3
    old_left_restore = pixel_difference_count(
        crop(final, initial_position[0], initial_position[1], 200 - shadow_extent, 378),
        crop(desktop, initial_position[0], initial_position[1], 200 - shadow_extent, 378)
    )
    old_top_restore = pixel_difference_count(
        crop(final, final_position[0], initial_position[1], 648, 160 - shadow_top_extent),
        crop(desktop, final_position[0], initial_position[1], 648, 160 - shadow_top_extent)
    )
    result["drag"] = {
        "requestedStart": [start_x, start_y],
        "requestedDelta": [200, 160],
        "expectedWindowPosition": list(final_position),
        "mouseEventsInjected": drag_events,
        "wallTimeMs": drag_elapsed_ms,
        "initialScreenSettleMs": initial_settle_ms,
        "dragScreenSettleMs": drag_settle_ms,
        "finalScreenSettleMs": final_settle_ms,
        "windowStaticPixelMatchRatio": round(moved_window_static_match, 6),
        "windowScrollListDifferingPixels": scroll_list_differences,
        "staticWindowComparisonHeight": static_window_height,
        "restoredOldAreaDifferingPixels": old_left_restore + old_top_restore,
        "screenshots": [
            f"drag-{accel}-01-desktop.ppm",
            f"drag-{accel}-02-window-initial.ppm",
            f"drag-{accel}-03-window-dragged.ppm",
            f"drag-{accel}-04-window-final.ppm",
        ],
    }
    if moved_window_static_match < 0.999:
        raise AssertionError(f"window static content changed during drag (pixel match {moved_window_static_match:.6f})")
    if old_left_restore or old_top_restore:
        raise AssertionError(f"stale pixels remain at the old position: {old_left_restore + old_top_restore}")

    move_pointer_to(20, 12)
    click()
    move_pointer_to(20, 85)
    click()
    wait_serial("AERO_PERF_SUMMARY_END", 30)
    wait_serial("AERO_COMPOSITOR_EXIT PASS", 30)
    log = serial_text()
    if "AERO_GRAPHICS_CLEANUP PASS" not in log or "AERO_IPC_CLEANUP PASS" not in log or "AERO_RENDER_MEMORY_CLEANUP PASS" not in log:
        raise AssertionError("compositor did not report all cleanup checks")

    metrics = {}
    for line in log.splitlines():
        match = re.match(r"AERO_PERF_([A-Z0-9_]+) (-?\d+)$", line)
        if match:
            metrics[match.group(1)] = int(match.group(2))
    required_metrics = (
        "DAMAGE_TILES", "DAMAGE_BATCHES", "DAMAGE_BATCH_MAX_TILES",
        "FRAMEBUFFER_BYTES_WRITTEN", "REGION_PRESENT_P50_UPPER_NS",
        "REGION_PRESENT_P95_UPPER_NS", "REGION_PRESENT_MAX_NS",
        "REGION_CLOCK_RESOLUTION_NS", "REGION_TSC_HZ",
        "DRAG_DAMAGE_PRESENTATIONS", "DRAG_DAMAGE_PIXELS",
        "DRAG_INPUT_TO_PRESENT_MAX_NS",
        "RENDER_P95_UPPER_NS", "RENDER_MAX_NS", "COPY_P95_NS",
        "PRESENT_P95_NS", "INPUT_TO_CURSOR_MAX_NS",
    )
    missing = [name for name in required_metrics if name not in metrics]
    if missing:
        raise AssertionError(f"performance summary fields missing: {missing}")
    if metrics["DAMAGE_BATCHES"] <= 0 or metrics["DAMAGE_BATCH_MAX_TILES"] != 2:
        raise AssertionError(f"adjacent damage batching was not exercised: {metrics}")
    if metrics["FRAMEBUFFER_BYTES_WRITTEN"] <= 0 or metrics["REGION_PRESENT_MAX_NS"] <= 0:
        raise AssertionError("presentation diagnostics did not record positive work")
    if metrics["REGION_TSC_HZ"]:
        if metrics["REGION_PRESENT_P95_UPPER_NS"] <= 0:
            raise AssertionError("resolved presentation timing is missing its p95")
    elif metrics["REGION_PRESENT_P50_UPPER_NS"] != -1 or metrics["REGION_PRESENT_P95_UPPER_NS"] != -1:
        raise AssertionError("coarse clock quantiles must be reported unresolved")
    if metrics["DRAG_DAMAGE_PRESENTATIONS"] <= 0 or metrics["DRAG_DAMAGE_PIXELS"] <= 0:
        raise AssertionError("the drag did not produce measured damage presentations")
    result.update({"status": "PASS", "presentationMetrics": metrics,
                   "cleanup": "graphics, IPC, render memory, and compositor exit passed"})
    (out / f"drag-{accel}-result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(f"PASS: Phase 9F.4 drag presentation checks: {json.dumps(result, separators=(',', ':'))}")
except BaseException as error:
    result.update(status="FAIL", error=str(error), serialTail=serial_text()[-4000:])
    (out / f"drag-{accel}-result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    raise
finally:
    if stream:
        try:
            stream.close()
            sock.close()
        except Exception:
            pass
    if proc.poll() is None:
        proc.terminate()
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    qemu_log.close()
