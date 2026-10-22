"""Boot isolated Phase 9G.1 mock profile and verify its serial pass marker."""

import json
import shutil
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path


if len(sys.argv) not in (6, 8):
    raise SystemExit(
        "usage: phase9g1_qemu.py QEMU ISO bios|uefi RAM_MiB EVIDENCE_DIR [UEFI_CODE UEFI_VARS]"
    )

qemu, iso, mode, ram_text, evidence = sys.argv[1:6]
if mode not in ("bios", "uefi"):
    raise SystemExit("boot mode must be bios or uefi")
if (mode == "uefi") != (len(sys.argv) == 8):
    raise SystemExit("UEFI mode requires UEFI_CODE and UEFI_VARS")
ram = int(ram_text)
out = Path(evidence).resolve()
out.mkdir(parents=True, exist_ok=True)
stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
stem = f"display-test-{mode}-{ram}MiB-{stamp}"
serial = out / f"{stem}-serial.log"
qemu_log = out / f"{stem}-qemu.log"
result_path = out / f"{stem}-result.json"

args = [
    qemu,
    "-machine",
    "q35,i8042=off",
    "-accel",
    "tcg",
    "-m",
    str(ram),
    "-smp",
    "1",
    "-cdrom",
    str(Path(iso).resolve()),
    "-boot",
    "order=d",
    "-display",
    "none",
    "-serial",
    f"file:{serial}",
    "-no-reboot",
    "-no-shutdown",
]
if mode == "uefi":
    code, variables = sys.argv[6:8]
    variables_copy = out / f"{stem}-vars.fd"
    shutil.copyfile(variables, variables_copy)
    args += [
        "-drive",
        f"if=pflash,format=raw,unit=0,readonly=on,file={code}",
        "-drive",
        f"if=pflash,format=raw,unit=1,file={variables_copy}",
    ]

marker = (
    "PASS: Phase9G1 isolated mock backend registration, two-output inventory, "
    "capability denial, teardown and PMM recovery."
)
result = {
    "status": "RUNNING",
    "bootMode": mode,
    "ramMiB": ram,
    "accelerator": "tcg",
    "command": args,
    "physicalDisksAttached": False,
    "physicalGpusModified": False,
}
process = None
try:
    with qemu_log.open("w", encoding="utf-8") as log:
        process = subprocess.Popen(args, stdout=log, stderr=log)
        deadline = time.monotonic() + 90
        while time.monotonic() < deadline:
            serial_text = serial.read_text(errors="replace") if serial.exists() else ""
            if any(
                failure in serial_text
                for failure in ("Kernel panic", "Unhandled kernel exception")
            ):
                raise RuntimeError("kernel panic before display test pass marker")
            if marker in serial_text:
                result["status"] = "PASS"
                result["serialLog"] = str(serial)
                result["qemuLog"] = str(qemu_log)
                break
            if process.poll() is not None:
                raise RuntimeError(
                    f"QEMU exited {process.returncode} before display test pass marker"
                )
            time.sleep(0.1)
        else:
            raise TimeoutError("display test pass marker timeout")
except BaseException as error:
    result["status"] = "FAIL"
    result["error"] = str(error)
    result["serialTail"] = serial.read_text(errors="replace")[-4000:] if serial.exists() else ""
    result["qemuLog"] = str(qemu_log)
    raise
finally:
    if process is not None and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
    result_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

print(f"PASS: Phase 9G.1 isolated display mock boot ({mode}, {ram} MiB, TCG).")
