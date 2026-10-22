import json
import re
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

from phase9f_windows import process_cpu_seconds


root = Path(__file__).resolve().parents[1]
qemu, iso, accel, evidence = sys.argv[1:5]
vcpus = int(sys.argv[5]) if len(sys.argv) > 5 else 1
if vcpus not in (1, 2, 4):
    raise SystemExit("VCPUS must be 1, 2, or 4")
display = sys.argv[6] if len(sys.argv) > 6 else "none"
if display not in ("none", "gtk"):
    raise SystemExit("DISPLAY must be none or gtk")
resize_timeout = float(sys.argv[7]) if len(sys.argv) > 7 else 90.0
if not 1.0 <= resize_timeout <= 90.0 or len(sys.argv) > 8:
    raise SystemExit("RESIZE_TIMEOUT must be between 1 and 90 seconds")
out = Path(evidence).resolve()
out.mkdir(parents=True, exist_ok=True)
serial = out / f"launch-{accel}-serial.log"
serial.unlink(missing_ok=True)
listener = socket.socket()
listener.bind(("127.0.0.1", 0))
port = listener.getsockname()[1]
listener.close()
args = [
    qemu, "-machine", "q35,i8042=off", "-accel", accel, "-m", "128", "-smp", str(vcpus),
    "-cdrom", str(Path(iso).resolve()), "-boot", "order=d",
    "-display", "gtk,zoom-to-fit=on,keep-aspect-ratio=on" if display == "gtk" else "none",
    "-serial", f"file:{serial}", "-no-reboot", "-no-shutdown",
    "-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,id=keys,bus=xhci.0,port=1",
    "-device", "usb-mouse,id=mouse,bus=xhci.0,port=2",
    "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off",
]
qemu_log = open(out / f"launch-{accel}-qemu.log", "w", encoding="utf-8")
proc = subprocess.Popen(args, stdout=qemu_log, stderr=qemu_log)
sock = None
stream = None
result = {
    "status": "RUNNING", "accelerator": accel, "vcpus": vcpus, "ramMiB": 128,
    "bootMode": "BIOS", "display": display, "physicalDisksAttached": False,
    "resizeTimeoutSeconds": resize_timeout,
    "qemuArguments": args,
    "clock": "host time.monotonic_ns; monotonic clock, sampled at QMP/serial observation",
    "clockResolutionNs": round(time.get_clock_info("monotonic").resolution * 1_000_000_000),
    "clockImplementation": time.get_clock_info("monotonic").implementation,
    "serialObserverPollIntervalMs": 1,
    "screenshotPollDelayMs": 10,
    "screenshots": [],
}
observed_markers = {}
observed_load_markers = {}
observed_process_pid = {}
marker_names = {
    "AERO_APP_ACTIVATING id=3": "launcherActivation",
    "AERO_APP_LAUNCH id=3": "shellLaunchReturn",
    "AERO_TRACE stage=cpp_runtime_init_begin": "cppRuntimeInitBegin",
    "AERO_TRACE stage=cpp_runtime_init": "cppRuntimeInit",
    "AERO_TRACE stage=framework_init_begin": "frameworkInitBegin",
    "AERO_TRACE stage=framework_init": "frameworkInit",
    "AERO_TRACE stage=window_registered": "windowRegistered",
    "AERO_TRACE stage=first_pixel_submission": "firstPixelSubmission",
    "AERO_TRACE stage=client_initial_render_complete": "clientRenderComplete",
    "AERO_APP_READY id=3": "clientReady",
    "AERO_INITIAL_COMPOSE_BEGIN id=3": "initialComposeBegin",
    "AERO_INITIAL_COMPOSE_COMPLETE id=3": "initialComposeComplete",
    "AERO_INITIAL_PRESENT_BEGIN id=3": "initialPresentBegin",
    "AERO_INITIAL_PRESENT_COMPLETE id=3": "initialPresentComplete",
    "AERO_FRAME_PRESENTED id=3": "framePresented",
}
monitor_stop = threading.Event()


def monitor_serial():
    while not monitor_stop.is_set():
        content = serial_text()
        observed_at = time.monotonic_ns()
        for marker, name in marker_names.items():
            if marker in content and name not in observed_markers:
                observed_markers[name] = observed_at
        for line in content.splitlines():
            load_match = re.search(r"AERO_(ELF_LOAD_BEGIN|ELF_LOAD_END|PROCESS_CREATED) pid=0x([0-9a-fA-F]+)", line)
            if load_match:
                stage = load_match.group(1)
                pid = int(load_match.group(2), 16)
                observed_load_markers.setdefault(pid, {}).setdefault(stage, observed_at)
            launch_match = re.search(r"AERO_APP_LAUNCH id=3 pid=(\d+)", line)
            if launch_match:
                observed_process_pid.setdefault("demo", int(launch_match.group(1)))
        time.sleep(0.001)


def serial_text():
    return serial.read_text(errors="replace") if serial.exists() else ""


def wait_serial(marker, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = serial_text()
        if marker in content:
            return time.monotonic_ns()
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited {proc.returncode}: {content[-3000:]}")
        time.sleep(0.002)
    raise TimeoutError(f"serial marker {marker!r} missing: {serial_text()[-3000:]}")


def wait_shell_prompt_count(count, timeout=15):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        content = serial_text()
        if content.count("$ ") >= count:
            return time.monotonic_ns()
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited before shell prompt: {content[-3000:]}")
        time.sleep(0.002)
    raise TimeoutError(f"shell prompt {count} missing: {serial_text()[-3000:]}")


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


def send_key(key, delay=0.08):
    command("human-monitor-command", {"command-line": f"sendkey {key} 35"})
    if delay:
        time.sleep(delay)


def type_line(value):
    for char in value + "\n":
        key = {" ": "spc", "\n": "ret", "/": "slash", "-": "minus"}.get(char, char)
        send_key(key)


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


screen_number = 0


def take(label, keep=False):
    global screen_number
    screen_number += 1
    path = out / f"launch-{accel}-{screen_number:03d}-{label}.ppm"
    command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
    image = read_ppm(path)
    if keep:
        result["screenshots"].append(path.name)
    else:
        path.unlink(missing_ok=True)
    return image, time.monotonic_ns()


def crop(image, x, y, width, height):
    image_width, image_height, pixels = image
    if x < 0 or y < 0 or x + width > image_width or y + height > image_height:
        raise RuntimeError("window crop outside screenshot")
    stride = image_width * 3
    return b"".join(
        pixels[(row * image_width + x) * 3:(row * image_width + x + width) * 3]
        for row in range(y, y + height)
    )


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


def move_pointer_to(x, y):
    while mouse_x != x or mouse_y != y:
        dx = max(-4, min(4, x - mouse_x))
        dy = max(-4, min(4, y - mouse_y))
        send_relative(dx, dy)
        time.sleep(0.01)
    time.sleep(0.15)


def parse_marker_fields(line):
    fields = {}
    for field in line.split()[2:]:
        if "=" in field:
            key, value = field.split("=", 1)
            fields[key] = int(value)
    return fields


def wait_resize_commit(width, height, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for line in reversed(serial_text().splitlines()):
            if line.startswith("AERO_RESIZE_FRAME_COMMITTED id=3 "):
                fields = parse_marker_fields(line)
                if fields.get("width") == width and fields.get("height") == height:
                    return line, fields
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited before resize commit: {serial_text()[-3000:]}")
        time.sleep(0.01)
    raise TimeoutError(f"resize commit {width}x{height} missing: {serial_text()[-3000:]}")


def resize_drag(label, start_x, start_y, dx, dy, width, height, keyboard_text="", timeout=resize_timeout):
    move_pointer_to(start_x, start_y)
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]})
    time.sleep(0.1)
    steps = max(1, (max(abs(dx), abs(dy)) + 2) // 3)
    sent_x = sent_y = 0
    keyboard_index = 0
    for step in range(1, steps + 1):
        next_x = round(dx * step / steps)
        next_y = round(dy * step / steps)
        send_relative(next_x - sent_x, next_y - sent_y)
        sent_x, sent_y = next_x, next_y
        if keyboard_index < len(keyboard_text) and step % 3 == 0:
            send_key(keyboard_text[keyboard_index], 0.0)
            keyboard_index += 1
        time.sleep(0.02)
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]})
    time.sleep(0.1)
    commit_line, commit_fields = wait_resize_commit(width, height, timeout)
    if commit_fields.get("pixels") != width * height or commit_fields.get("messages", 0) <= 0:
        raise AssertionError(f"resize commit was incomplete: {commit_line}")
    generation = commit_fields["generation"]
    marker = f"AERO_RESIZE_FRAME_PRESENTED id=3 generation={generation} "
    wait_serial(marker, timeout)
    presentation_line = next(
        line for line in reversed(serial_text().splitlines()) if line.startswith(marker)
    )
    presentation_fields = parse_marker_fields(presentation_line)
    if presentation_fields.get("presentations") != 1 or presentation_fields.get("surface_pixels", 0) <= 0:
        raise AssertionError(f"resize frame was not presented atomically: {presentation_line}")
    image, _ = take(f"{label}-complete", keep=True)
    return {"label": label, "generation": generation, "width": width, "height": height,
            "commitMetrics": commit_fields, "presentationMetrics": presentation_fields,
            "screenshot": f"launch-{accel}-{screen_number:03d}-{label}-complete.ppm",
            "screenshotSize": list(image[:2])}


try:
    sock = connect_qmp()
    stream = sock.makefile("rwb", buffering=0)
    stream.readline()
    command("qmp_capabilities")
    wait_serial("$ ")
    initial_prompt_count = serial_text().count("$ ")
    for key in ("h", "e", "l", "p", "x", "backspace"):
        send_key(key, 0.05)
    shell_submit_ns = time.monotonic_ns()
    send_key("ret", 0.0)
    shell_prompt_ns = wait_shell_prompt_count(initial_prompt_count + 1)
    result["preAeroShellKeyboard"] = {
        "scenario": "type help with an extra x, correct with Backspace, submit while Aero is stopped",
        "submitToPromptObservedMs": round((shell_prompt_ns - shell_submit_ns) / 1_000_000, 3),
        "observation": "host monotonic time from QMP Enter request to next serial-observed shell prompt",
    }
    type_line("aerocomp --perf")
    wait_serial("AERO_SHELL_READY")
    desktop, _ = take("desktop", keep=True)
    if desktop[:2] != (1280, 800):
        raise RuntimeError(f"unexpected desktop size {desktop[:2]}")

    mouse_x, mouse_y = 640, 400
    for dx, dy in ((72, 90), (0, 90), (0, 90), (0, 90)):
        events = []
        if dx:
            events.append({"type": "rel", "data": {"axis": "x", "value": dx}})
        if dy:
            events.append({"type": "rel", "data": {"axis": "y", "value": dy}})
        command("input-send-event", {"events": events})
        mouse_x += dx
        mouse_y += dy
        time.sleep(0.01)
    time.sleep(0.1)
    prelaunch, _ = take("prelaunch")

    monitor = threading.Thread(target=monitor_serial, daemon=True)
    monitor.start()
    activation_cpu_start = process_cpu_seconds(proc.pid)
    activation_ns = time.monotonic_ns()
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]})
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]})
    cursor_injection_start_ns = time.monotonic_ns()
    cursor_input_events = 0
    presented_at_during_input = None
    while cursor_input_events < 800:
        if cursor_input_events < 20:
            events = [{"type": "rel", "data": {"axis": "y", "value": 2}}]
            mouse_y = min(799, mouse_y + 2)
        else:
            events = [{"type": "rel", "data": {"axis": "x", "value": 2}}]
            mouse_x = min(1279, mouse_x + 2)
        command("input-send-event", {"events": events})
        cursor_input_events += 1
        if presented_at_during_input is None and "framePresented" in observed_markers:
            presented_at_during_input = observed_markers["framePresented"]
        if presented_at_during_input is not None and cursor_input_events >= 32:
            break
        time.sleep(0.002)
    cursor_injection_end_ns = time.monotonic_ns()
    launch_marker_ns = wait_serial("AERO_APP_LAUNCH id=3", 90)
    launch_match = re.search(r"AERO_APP_LAUNCH id=3 pid=(\d+)", serial_text())
    if not launch_match:
        raise RuntimeError("Aero UI Demo spawn return did not include a PID")
    target_pid = int(launch_match.group(1))
    observed_markers.setdefault("shellLaunchReturn", launch_marker_ns)
    load_deadline = time.monotonic() + 5
    while time.monotonic() < load_deadline:
        if target_pid in observed_load_markers and "PROCESS_CREATED" in observed_load_markers[target_pid]:
            break
        time.sleep(0.001)
    target_load_markers = observed_load_markers.get(target_pid, {})
    if not all(stage in target_load_markers for stage in ("ELF_LOAD_BEGIN", "ELF_LOAD_END", "PROCESS_CREATED")):
        raise RuntimeError(f"kernel launch-stage markers missing for PID {target_pid}: {target_load_markers}")
    ready_marker_ns = None
    deadline = time.monotonic() + 90
    baseline_crop = crop(prelaunch, 390, 180, 670, 470)
    first_visible_ns = None
    first_visible_screenshot = None
    first_visible_crop = None
    previous_crop = None
    stable_count = 0
    complete_ns = None
    final_screenshot = None
    while time.monotonic() < deadline:
        image, observed_ns = take("sample")
        current = crop(image, 390, 180, 670, 470)
        if first_visible_ns is None and current != baseline_crop:
            first_visible_ns = observed_ns
            first_visible_crop = current
            path = out / f"launch-{accel}-first-visible.ppm"
            command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
            first_visible_screenshot = path.name
            result["screenshots"].append(path.name)
        if "clientReady" in observed_markers and ready_marker_ns is None:
            ready_marker_ns = observed_markers["clientReady"]
        if ready_marker_ns is not None and "framePresented" in observed_markers:
            if current == previous_crop:
                stable_count += 1
            else:
                stable_count = 0
            if stable_count >= 2:
                complete_ns = observed_ns
                path = out / f"launch-{accel}-complete.ppm"
                command("human-monitor-command", {"command-line": f"screendump {path.as_posix()}"})
                final_screenshot = path.name
                result["screenshots"].append(path.name)
                break
        previous_crop = current
        time.sleep(0.01)
    if first_visible_ns is None or complete_ns is None or ready_marker_ns is None:
        raise TimeoutError("did not observe first and stable complete window presentation")
    activation_cpu_seconds = process_cpu_seconds(proc.pid) - activation_cpu_start
    activation_wall_seconds = (complete_ns - activation_ns) / 1_000_000_000
    initial_frame_atomic = first_visible_crop == current
    stage_times = dict(observed_markers)
    stage_times.update({
        "elfLoadBegin": target_load_markers["ELF_LOAD_BEGIN"],
        "elfLoadComplete": target_load_markers["ELF_LOAD_END"],
        "processCreated": target_load_markers["PROCESS_CREATED"],
    })

    result.update({
        "status": "PASS",
        "pid": target_pid,
        "activationToElfLoadBeginMs": round((target_load_markers["ELF_LOAD_BEGIN"] - activation_ns) / 1_000_000, 3),
        "elfLoadAndMappingObservedMs": round((target_load_markers["ELF_LOAD_END"] - target_load_markers["ELF_LOAD_BEGIN"]) / 1_000_000, 3),
        "activationToProcessCreatedMs": round((target_load_markers["PROCESS_CREATED"] - activation_ns) / 1_000_000, 3),
        "activationToSpawnReturnObservedMs": round((observed_markers["shellLaunchReturn"] - activation_ns) / 1_000_000, 3),
        "activationToReadyMs": round((ready_marker_ns - activation_ns) / 1_000_000, 3),
        "activationToFirstVisibleMs": round((first_visible_ns - activation_ns) / 1_000_000, 3),
        "activationToCompleteWindowMs": round((complete_ns - activation_ns) / 1_000_000, 3),
        "qemuCpuSecondsActivationToComplete": round(activation_cpu_seconds, 4),
        "qemuCpuPercentOfOneLogicalCpuActivationToComplete": round(
            100 * activation_cpu_seconds / activation_wall_seconds, 2
        ) if activation_wall_seconds > 0 else None,
        "cursorInputEventsDuringInitialOpen": cursor_input_events,
        "cursorInjectionOverlappedInitialPresentation": bool(
            presented_at_during_input is not None and
            cursor_injection_start_ns <= presented_at_during_input <= cursor_injection_end_ns
        ),
        "cursorInjectionStartMs": round((cursor_injection_start_ns - activation_ns) / 1_000_000, 3),
        "cursorInjectionEndMs": round((cursor_injection_end_ns - activation_ns) / 1_000_000, 3),
        "firstVisibleScreenshot": first_visible_screenshot,
        "completeScreenshot": final_screenshot,
        "initialFrameAtomic": initial_frame_atomic,
        "firstVisibleToCompleteChangedPixels": sum(
            first_visible_crop[index:index + 3] != current[index:index + 3]
            for index in range(0, len(current), 3)
        ),
        "sampling": "QMP screendump polling; first-visible and stable-complete times are host observation bounds, not panel scanout timestamps",
        "timingLimitations": "Host timestamps observe serial-log polling and QMP screenshot completion. Loader and presentation intervals include marker/serial overhead; these are not guest timestamps or panel scanout times.",
        "stageObservationMs": {
            name: round((timestamp - activation_ns) / 1_000_000, 3)
            for name, timestamp in stage_times.items()
        },
        "elfLoadMarkerStages": {stage: round((timestamp - activation_ns) / 1_000_000, 3)
            for stage, timestamp in target_load_markers.items()},
    })
    if not result["cursorInjectionOverlappedInitialPresentation"]:
        raise AssertionError("mouse input injection did not overlap the initial compositor presentation")
    move_pointer_to(450, 320)
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": True}}]})
    time.sleep(0.05)
    command("input-send-event", {"events": [{"type": "btn", "data": {"button": "left", "down": False}}]})
    time.sleep(0.1)
    field_focused, _ = take("field-focused", keep=True)
    field_before_resize = crop(field_focused, 422, 310, 100, 18)
    fields = {}
    for line in serial_text().splitlines():
        if line.startswith("AERO_FRAME_READY id=3 ") or line.startswith("AERO_FRAME_PRESENTED id=3 "):
            for field in line.split()[2:]:
                if "=" in field:
                    key, value = field.split("=", 1)
                    fields[key] = int(value)
        if "AERO_TRACE metric=initial_pixel_ipc_messages=" in line:
            fields["sendMessages"] = int(line.rsplit("=", 1)[1])
        if "AERO_TRACE metric=initial_pixel_ipc_batches=" in line:
            fields["sendBatches"] = int(line.rsplit("=", 1)[1])
        if "AERO_TRACE metric=initial_pixel_buffer_bytes=" in line:
            fields["pixelBufferBytes"] = int(line.rsplit("=", 1)[1])
        if "AERO_TRACE metric=resize_peak_dynamic_bytes=" in line:
            fields["resizePeakDynamicBytes"] = int(line.rsplit("=", 1)[1])
    result["initialFrameMetrics"] = fields
    result["resizeTransactions"] = [
        resize_drag("resize-diagonal",1044,574,-48,-40,592,320,"abc"),
        resize_drag("resize-horizontal",997,376,32,0,624,320),
        resize_drag("resize-vertical",716,535,0,24,624,344),
    ]
    resized_demo = read_ppm(out / result["resizeTransactions"][0]["screenshot"])
    field_after_resize = crop(resized_demo, 422, 310, 100, 18)
    if field_before_resize == field_after_resize:
        raise AssertionError("keyboard characters sent during resize did not change the focused text field")
    result["keyboardDuringResize"] = {
        "characters": "abc", "fieldRegionChanged": True,
        "scenario": "QMP keyboard input interleaved with pointer movement during an active resize",
    }
    summary = out / f"launch-{accel}-timing.json"
    summary.write_text(json.dumps(result, indent=2))
    print(f"PASS: Aero UI Demo startup timing under {accel}: {json.dumps(result, separators=(',', ':'))}")
except BaseException as error:
    result.update(status="FAIL", error=str(error), serialTail=serial_text()[-3000:])
    raise
finally:
    monitor_stop.set()
    if "monitor" in locals():
        monitor.join(timeout=1)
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
    if result["status"] != "PASS":
        (out / f"launch-{accel}-timing.json").write_text(json.dumps(result, indent=2))
