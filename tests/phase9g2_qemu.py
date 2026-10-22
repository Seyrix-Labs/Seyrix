import argparse
import json
import os
import socket
import subprocess
import time
from pathlib import Path


def reserve_port():
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        return listener.getsockname()[1]


class Qmp:
    def __init__(self, port, process):
        self.process = process
        self.sock = None
        self.stream = None
        deadline = time.monotonic() + 30
        last_error = None
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"QEMU exited before QMP connected with status {process.returncode}")
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                self.sock.settimeout(5)
                self.stream = self.sock.makefile("rwb", buffering=0)
                greeting = json.loads(self.stream.readline())
                if "QMP" not in greeting:
                    raise RuntimeError(f"unexpected QMP greeting: {greeting}")
                self.command("qmp_capabilities")
                return
            except (OSError, json.JSONDecodeError, RuntimeError) as error:
                last_error = error
                if self.sock:
                    self.sock.close()
                self.sock = None
                self.stream = None
                time.sleep(0.1)
        raise RuntimeError(f"QMP did not become available: {last_error}")

    def command(self, execute, arguments=None):
        request_id = f"phase9g2-{time.monotonic_ns()}"
        request = {"execute": execute, "id": request_id}
        if arguments is not None:
            request["arguments"] = arguments
        self.stream.write(json.dumps(request).encode("utf-8") + b"\n")
        while True:
            line = self.stream.readline()
            if not line:
                raise RuntimeError(f"QEMU QMP disconnected during {execute}")
            response = json.loads(line)
            if response.get("id") != request_id:
                continue
            if "error" in response:
                raise RuntimeError(f"QMP {execute} failed: {response['error']}")
            return response.get("return")

    def close(self):
        if self.stream:
            self.stream.close()
        if self.sock:
            self.sock.close()


def read_serial(path):
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except FileNotFoundError:
        return ""


def wait_marker(marker, serial_path, process, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        text = read_serial(serial_path)
        if marker in text:
            return text
        if "SEYRIX PANIC:" in text or "VirtIO-GPU test profile failed" in text:
            raise RuntimeError(f"guest reported failure before {marker}; serial follows:\n{text}")
        if process.poll() is not None:
            raise RuntimeError(f"QEMU stopped before {marker} (status {process.returncode})")
        time.sleep(0.05)
    raise TimeoutError(f"timed out waiting for {marker}; serial follows:\n{read_serial(serial_path)}")


def ppm_tokens(data):
    index = 0
    tokens = []
    while len(tokens) < 4:
        while index < len(data):
            if data[index] in b" \t\r\n":
                index += 1
                continue
            if data[index] == ord("#"):
                while index < len(data) and data[index] not in b"\r\n":
                    index += 1
                continue
            break
        start = index
        while index < len(data) and data[index] not in b" \t\r\n#":
            index += 1
        if start == index:
            raise RuntimeError("truncated PPM header")
        tokens.append(data[start:index].decode("ascii"))
    if index >= len(data) or data[index] not in b" \t\r\n":
        raise RuntimeError("PPM header has no pixel separator")
    if data[index:index + 2] == b"\r\n":
        index += 2
    else:
        index += 1
    return tokens, index


def verify_checkerboard(path, expected):
    data = path.read_bytes()
    tokens, pixel_offset = ppm_tokens(data)
    if tokens != ["P6", "640", "480", "255"]:
        raise RuntimeError(f"unexpected screendump PPM header for {path}: {tokens}")
    pixels = data[pixel_offset:]
    if len(pixels) != 640 * 480 * 3:
        raise RuntimeError(f"truncated or unexpected PPM data in {path}: {len(pixels)} bytes")
    observed = []
    for x, y in ((16, 16), (48, 16), (16, 48), (48, 48)):
        at = (y * 640 + x) * 3
        observed.append(tuple(pixels[at:at + 3]))
    if set(observed) != set(expected):
        raise RuntimeError(f"{path.name} colors differ: observed {observed}, expected {expected}")
    return observed


def capture(qmp, path):
    normalized = path.resolve().as_posix()
    result = qmp.command("human-monitor-command", {"command-line": f"screendump {normalized}"})
    if not path.exists() or path.stat().st_size == 0:
        raise RuntimeError(f"QEMU screendump did not create {path}: {result}")


def launch_case(args, output, case, uefi):
    serial_path = output / f"{case}-serial.log"
    qemu_log_path = output / f"{case}-qemu.log"
    image_a = output / f"{case}-checkerboard-a.ppm"
    image_b = output / f"{case}-checkerboard-b.ppm"
    port = reserve_port()
    command = [
        args.qemu,
        "-machine", "q35,i8042=off",
        "-accel", "tcg",
        "-cpu", "max",
        "-m", "512M",
        "-smp", "1",
        "-nodefaults",
        "-display", "none",
        "-monitor", "none",
        "-vga", "none",
        "-no-reboot",
        "-no-shutdown",
        "-serial", f"file:{serial_path}",
        "-qmp", f"tcp:127.0.0.1:{port},server=on,wait=off",
        "-cdrom", args.iso,
        "-boot", "d",
        "-device", "virtio-gpu-pci,disable-legacy=on,edid=on,max_outputs=1,xres=640,yres=480",
    ]
    variables_path = None
    if uefi:
        variables_path = output / "uefi-vars.fd"
        variables_path.write_bytes(Path(args.uefi_vars).read_bytes())
        command += [
            "-drive", f"if=pflash,format=raw,readonly=on,file={args.uefi_code}",
            "-drive", f"if=pflash,format=raw,file={variables_path}",
        ]
    with qemu_log_path.open("wb") as qemu_log:
        process = subprocess.Popen(command, stdout=qemu_log, stderr=subprocess.STDOUT)
        qmp = None
        try:
            qmp = Qmp(port, process)
            wait_marker("VIRTIO_GPU_SCREENSHOT_A", serial_path, process, 90)
            capture(qmp, image_a)
            colors_a = verify_checkerboard(image_a, {(0, 0, 255), (255, 0, 0)})
            wait_marker("VIRTIO_GPU_SCREENSHOT_B", serial_path, process, 30)
            capture(qmp, image_b)
            colors_b = verify_checkerboard(image_b, {(255, 255, 0), (0, 255, 0)})
            serial = wait_marker("PASS: VirtIO-GPU two-buffer replacement", serial_path, process, 30)
            if "VirtIO-GPU test completed; entering idle loop." not in serial:
                raise RuntimeError(f"missing profile completion marker; serial follows:\n{serial}")
            if "PANIC" in serial or "failed" in serial.lower():
                raise RuntimeError(f"failure text appeared in {case} serial output:\n{serial}")
            return {
                "case": case,
                "firmware": "UEFI" if uefi else "BIOS",
                "qemu_arguments": command,
                "serial_log": serial_path.name,
                "qemu_log": qemu_log_path.name,
                "screenshots": [image_a.name, image_b.name],
                "checkerboard_a_samples": [list(pixel) for pixel in colors_a],
                "checkerboard_b_samples": [list(pixel) for pixel in colors_b],
                "status": "PASS",
            }
        finally:
            if qmp:
                try:
                    qmp.command("quit")
                except Exception:
                    pass
                qmp.close()
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=10)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--iso", required=True)
    parser.add_argument("--uefi-code", required=True)
    parser.add_argument("--uefi-vars", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)

    reports = [launch_case(args, output, "bios", False), launch_case(args, output, "uefi", True)]
    result_path = output / "qemu-results.json"
    result_path.write_text(json.dumps({"status": "PASS", "runs": reports}, indent=2) + "\n", encoding="utf-8")
    print("PASS: Phase 9G.2 VirtIO-GPU 2D QEMU BIOS and UEFI boot, two-buffer replacement, resource teardown, and checkerboard screenshots")
    print(result_path)


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"FAIL: {error}")
        raise
