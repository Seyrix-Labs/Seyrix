#!/usr/bin/env python3
"""Read-only, same-run preflight for the bounded 9G.6A two-output grant.

This module never talks to QEMU. The runner supplies immutable QMP snapshots,
the guest's staged discovery transcript, the trace captured while the guest is
waiting for the second grant, and the PNG bytes returned by QMP screendump.
"""

from __future__ import annotations

import hashlib
import json
import re
from typing import Any

import phase9g5b_ownership as phase9g5b
import phase9g5c_ownership as phase9g5c
from virtio_gpu_auth_protocol import (
    BIOS_SHA256,
    PROFILE_ID,
    QEMU_SHA256,
    VGA_ROM_SHA256,
)


class PreflightError(RuntimeError):
    """Raised when any required same-run observation is missing or ambiguous."""


RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
CHALLENGE_RE = re.compile(r"^[0-9a-f]{64}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
GPU_DEVICE_ID = "seyrix-virtio-gpu"
VGA_DEVICE_ID = "seyrix-standard-vga"
GPU_BDF = "0000:00:03.0"
VGA_BDF = "0000:00:02.0"
GPU_DEVICE_ARG = "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on,max_outputs=2"
VGA_VENDOR, VGA_DEVICE = 0x1234, 0x1111
GPU_VENDOR, GPU_PCI_DEVICE = 0x1AF4, 0x1050
VGA_WIDTH, VGA_HEIGHT = 1280, 800
VGA_BAR0_BASE, VGA_BAR0_SIZE = 0xFD000000, 0x01000000
GPU_BAR_SIZES = {1: 0x1000, 4: 0x4000}
GPU_BAR_BASES = {1: 0xFEBF1000, 4: 0xFE000000}
MAX_OUTPUT_WIDTH, MAX_OUTPUT_HEIGHT = 3840, 2160
MIN_OUTPUT_WIDTH, MIN_OUTPUT_HEIGHT = 64, 64
MAX_OUTPUT_POSITION = 8191
MAX_OUTPUT_BYTES = 16 * 1024 * 1024


def canonical_json(value: Any) -> bytes:
    return (json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True) + "\n").encode("ascii")


def digest_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def _fail(message: str) -> None:
    raise PreflightError(message)


def _marker_records(serial: str, marker: str) -> list[dict[str, str]]:
    records: list[dict[str, str]] = []
    for line in serial.replace("\r", "").splitlines():
        if marker not in line:
            continue
        if not line.startswith(marker):
            _fail(f"guest {marker} record is not at the beginning of a serial line")
        tail = line[len(marker):].strip()
        fields: dict[str, str] = {}
        for token in tail.split():
            if "=" not in token:
                _fail(f"guest {marker} record contains a malformed field")
            key, value = token.split("=", 1)
            if not key or not value or key in fields:
                _fail(f"guest {marker} record contains a duplicate or empty field")
            fields[key] = value
        records.append(fields)
    return records


def _int_field(fields: dict[str, str], name: str, *, minimum: int = 0,
               maximum: int = 0xFFFFFFFF, hex_digits: int | None = None) -> int:
    value = fields.get(name)
    if value is None:
        _fail(f"guest discovery record has missing or malformed {name}")
    if hex_digits is None:
        if not re.fullmatch(r"(?:0|[1-9][0-9]*)", value):
            _fail(f"guest discovery record has missing or malformed {name}")
        number = int(value, 10)
    else:
        if not re.fullmatch(r"0x[0-9a-f]{" + str(hex_digits) + r"}", value):
            _fail(f"guest discovery record has missing or malformed {name}")
        number = int(value[2:], 16)
    if number < minimum or number > maximum:
        _fail(f"guest discovery field {name} is outside its allowed range")
    return number


def _parse_discovery(serial: str, expected_run_id: str) -> tuple[str, list[dict[str, int | str]]]:
    ready_records = _marker_records(serial, "SEYRIX_GPU_GATE_READY")
    if len(ready_records) != 1:
        _fail("guest must provide exactly one original challenge record")
    ready = ready_records[0]
    if ready.get("run_id") != expected_run_id:
        _fail("guest challenge record is not bound to the launch run id")
    if ready.get("profile") != PROFILE_ID or ready.get("firmware") != "BIOS" or \
       ready.get("gpu_bdf") != GPU_BDF:
        _fail("guest challenge record does not identify the pinned BIOS profile and VirtIO-GPU BDF")
    challenge = ready.get("challenge", "")
    if not CHALLENGE_RE.fullmatch(challenge):
        _fail("guest challenge is malformed")

    records = _marker_records(serial, "SEYRIX_GPU_OUTPUTS_READY")
    if len(records) != 1:
        _fail("guest must provide exactly one staged two-output discovery record")
    fields = records[0]
    if fields.get("run_id") != expected_run_id or fields.get("challenge") != challenge:
        _fail("output discovery record is not bound to the same run and guest challenge")
    if _int_field(fields, "output_count", minimum=0, maximum=2) != 2:
        _fail("guest discovery did not report exactly two enabled outputs")
    allowed_fields = {"run_id", "challenge", "output_count", "edid_valid_mask"}
    if fields.get("edid_valid_mask") != "0x3":
        _fail("guest discovery did not validate EDID for both enabled heads")
    outputs: list[dict[str, int | str]] = []
    for index in range(2):
        prefix = f"scanout{index}_"
        required = {
            prefix + "id", prefix + "enabled", prefix + "x", prefix + "y",
            prefix + "width", prefix + "height", prefix + "edid_valid",
        }
        allowed_fields |= required
        values = {key: fields.get(key) for key in required}
        if any(value is None for value in values.values()):
            _fail(f"guest discovery is missing required fields for scanout {index}")
        if _int_field(fields, prefix + "id", maximum=1, hex_digits=2) != index or \
           _int_field(fields, prefix + "enabled", maximum=1, hex_digits=1) != 1:
            _fail(f"scanout {index} is not the expected enabled VirtIO-GPU head")
        x = _int_field(fields, prefix + "x", maximum=MAX_OUTPUT_POSITION, hex_digits=8)
        y = _int_field(fields, prefix + "y", maximum=MAX_OUTPUT_POSITION, hex_digits=8)
        width = _int_field(fields, prefix + "width", minimum=MIN_OUTPUT_WIDTH,
                            maximum=MAX_OUTPUT_WIDTH, hex_digits=8)
        height = _int_field(fields, prefix + "height", minimum=MIN_OUTPUT_HEIGHT,
                             maximum=MAX_OUTPUT_HEIGHT, hex_digits=8)
        if x + width > 0xFFFFFFFF or y + height > 0xFFFFFFFF or width * height * 4 > MAX_OUTPUT_BYTES:
            _fail(f"scanout {index} reported geometry exceeds the bounded XRGB8888 size")
        if _int_field(fields, prefix + "edid_valid", maximum=1, hex_digits=1) != 1:
            _fail(f"scanout {index} did not report a validated EDID response")
        outputs.append({
            "scanout_id": index, "enabled": 1, "x": x, "y": y,
            "width": width, "height": height,
            "edid_valid": 1,
        })
    if set(fields) != allowed_fields:
        _fail("guest discovery record contains missing or unrecognized fields")
    return challenge, outputs


def _argv_values(argv: list[str], option: str) -> list[str]:
    result: list[str] = []
    for index, token in enumerate(argv):
        if token == option:
            if index + 1 >= len(argv):
                _fail(f"QEMU argv has no value for {option}")
            result.append(argv[index + 1])
    return result


def _verify_profile(launch: dict[str, Any], expected_run_id: str) -> None:
    if launch.get("profile") != PROFILE_ID or launch.get("firmware_mode") != "BIOS":
        _fail("launch is outside the pinned BIOS/QEMU TCG profile")
    if launch.get("run_id") != expected_run_id or not RUN_ID_RE.fullmatch(expected_run_id):
        _fail("launch run id is malformed or inconsistent")
    if launch.get("machine") != phase9g5b.PINNED_MACHINE or \
       launch.get("acceleration") != "tcg,thread=single":
        _fail("launch machine or accelerator differs from the pinned profile")
    qemu_record = launch.get("qemu_binary")
    if not isinstance(qemu_record, dict) or \
       qemu_record.get("sha256") != phase9g5b.PINNED_QEMU_SHA256 or \
       qemu_record.get("sha256") != QEMU_SHA256.hex():
        _fail("launch QEMU identity differs from the pinned executable")
    firmware = launch.get("firmware")
    if not isinstance(firmware, dict) or \
       not isinstance(firmware.get("bios"), dict) or \
       not isinstance(firmware.get("standard_vga_option_rom"), dict) or \
       firmware["bios"].get("sha256") != BIOS_SHA256.hex() or \
       firmware["standard_vga_option_rom"].get("sha256") != VGA_ROM_SHA256.hex():
        _fail("launch BIOS or Standard VGA ROM differs from the pinned firmware")
    production_iso = launch.get("production_iso")
    if not isinstance(production_iso, dict) or not SHA256_RE.fullmatch(str(production_iso.get("sha256", ""))):
        _fail("launch does not identify the exact production ISO artifact")
    if launch.get("authorization_scope") != "two-output-v3":
        _fail("launch does not use the separate two-output v3 scope")

    argv = launch.get("argv")
    if not isinstance(argv, list) or not all(isinstance(item, str) for item in argv):
        _fail("launch QEMU argv is malformed")
    if not argv or argv[0] != qemu_record.get("path"):
        _fail("QEMU argv executable differs from the recorded pinned executable")
    if _argv_values(argv, "-machine") != [phase9g5b.PINNED_MACHINE] or \
       _argv_values(argv, "-accel") != ["tcg,thread=single"]:
        _fail("QEMU argv does not select the exact pinned machine and TCG profile")
    devices = _argv_values(argv, "-device")
    expected_vga_prefix = "VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile="
    vga_rom_path = launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("path")
    if len(devices) != 2 or devices[0] != expected_vga_prefix + str(vga_rom_path) or devices[1] != GPU_DEVICE_ARG:
        _fail("QEMU argv does not configure exactly the pinned Standard VGA and two-output VirtIO-GPU")
    try:
        # Reuse the existing full 9G.5E argument allowlist, updated by the grant
        # implementation to recognize the new exact two-output profile.
        from phase9g5d_ownership import verify_supported_argv

        verify_supported_argv(launch)
    except Exception as error:
        raise PreflightError(f"QEMU launch failed the pinned-profile verifier: {error}") from error


def _verify_pci_topology(snapshot: dict[str, Any], expected_run_id: str) -> list[dict[str, Any]]:
    if snapshot.get("run_id") != expected_run_id:
        _fail("QMP snapshot belongs to a different run")
    status = snapshot.get("query-status")
    if not isinstance(status, dict) or status.get("running") is not True:
        _fail("QMP preflight snapshot was not captured while the guest was running and staged")
    version = snapshot.get("query-version")
    if not isinstance(version, dict) or version.get("package") != phase9g5b.PINNED_QEMU_PACKAGE:
        _fail("same-run QMP version does not match the pinned QEMU package")
    try:
        devices = phase9g5c._qmp_devices(snapshot)
    except Exception as error:
        raise PreflightError(f"QMP PCI topology is malformed: {error}") from error
    display_devices = [device for device in devices if device.get("class_base") == 3]
    if len(display_devices) != 2:
        _fail("QMP does not show exactly one Standard VGA and one VirtIO-GPU PCI function")
    vga = [device for device in display_devices if device.get("qdev_id") == VGA_DEVICE_ID]
    gpu = [device for device in display_devices if device.get("qdev_id") == GPU_DEVICE_ID]
    if len(vga) != 1 or len(gpu) != 1:
        _fail("QMP contains an unexpected or duplicate display device")
    vga_device, gpu_device = vga[0], gpu[0]
    if (vga_device.get("bdf"), vga_device.get("vendor"), vga_device.get("device"),
        vga_device.get("class"), vga_device.get("bridge_path")) != (
            VGA_BDF, VGA_VENDOR, VGA_DEVICE, 0x0300, []):
        _fail("Standard VGA PCI identity or topology differs from the pinned root-bus function")
    if (gpu_device.get("bdf"), gpu_device.get("vendor"), gpu_device.get("device"),
        gpu_device.get("class"), gpu_device.get("bridge_path")) != (
            GPU_BDF, GPU_VENDOR, GPU_PCI_DEVICE, 0x0380, []):
        _fail("VirtIO-GPU PCI identity or topology differs from the pinned root-bus function")

    vga_regions = {region["bar"]: (region["type"], region["address"], region["size"])
                   for region in vga_device.get("regions", [])}
    gpu_regions = {region["bar"]: (region["type"], region["address"], region["size"])
                   for region in gpu_device.get("regions", [])}
    if vga_regions.get(0) != ("memory", VGA_BAR0_BASE, VGA_BAR0_SIZE):
        _fail("Standard VGA BAR0 differs from the pinned framebuffer aperture")
    if set(gpu_regions) != {1, 4} or any(
        gpu_regions.get(bar, (None, None, None))[0] != "memory" or
        gpu_regions[bar][1] != GPU_BAR_BASES[bar] or gpu_regions[bar][2] != size
        for bar, size in GPU_BAR_SIZES.items()
    ):
        _fail("VirtIO-GPU BAR1/BAR4 bases or extents differ from the pinned modern PCI profile")
    return devices


def _png_facts(capture: dict[str, Any], *, expected_run_id: str,
               expected_device: str, expected_head: int | None) -> dict[str, Any]:
    if not isinstance(capture, dict) or capture.get("run_id") != expected_run_id or \
       capture.get("device") != expected_device or capture.get("format") != "png" or \
       capture.get("head") != expected_head:
        _fail(f"QMP screenshot target for {expected_device} is not bound to the staged run/head")
    raw = capture.get("png")
    if not isinstance(raw, bytes) or len(raw) < 32 or raw[:8] != b"\x89PNG\r\n\x1a\n":
        _fail(f"QMP did not produce a usable PNG screenshot for {expected_device}")
    try:
        from PIL import Image
        import io

        with Image.open(io.BytesIO(raw)) as image:
            image.load()
            width, height = image.size
            pixels = image.convert("RGB").tobytes()
    except Exception as error:
        raise PreflightError(f"cannot decode QMP screenshot for {expected_device}: {error}") from error
    if width <= 0 or height <= 0:
        _fail(f"QMP screenshot for {expected_device} has invalid dimensions")
    return {"device": expected_device, "head": expected_head, "format": "png",
            "png_sha256": digest_bytes(raw), "pixels_sha256": digest_bytes(pixels),
            "width": width, "height": height}


def _verify_read_only_trace(trace_text: str) -> list[str]:
    lines = [line.strip() for line in trace_text.replace("\r", "").splitlines()]
    commands = [line for line in lines if line.startswith("virtio_gpu_cmd_")]
    expected_pass = ["virtio_gpu_cmd_get_display_info",
                     "virtio_gpu_cmd_get_edid scanout 0",
                     "virtio_gpu_cmd_get_edid scanout 1"]
    if commands != expected_pass:
        _fail("preflight trace is not exactly one permitted display-info/EDID read-only pass")
    return commands


def verify_two_output_preflight(*, launch: dict[str, Any],
                                qmp_before: dict[str, Any],
                                qmp_after: dict[str, Any],
                                guest_serial: str,
                                trace_text: str,
                                standard_vga_before: dict[str, Any],
                                standard_vga_after: dict[str, Any],
                                virtio_head_pngs: dict[int, dict[str, Any]],
                                expected_stage1_evidence_sha256: str | None = None) -> dict[str, Any]:
    """Validate two-output observations while the guest awaits a stage-2 grant.

    ``standard_vga_*`` and ``virtio_head_pngs`` capture records each have
    ``run_id``, ``device``, ``head``, ``format='png'``, and raw PNG bytes under
    ``png``. QMP itself is never controlled by this function.
    """
    if not isinstance(launch, dict) or not isinstance(qmp_before, dict) or \
       not isinstance(qmp_after, dict) or not isinstance(guest_serial, str) or \
       not isinstance(trace_text, str) or not isinstance(virtio_head_pngs, dict):
        _fail("preflight inputs have an invalid type")
    if "SEYRIX_GPU_GATE_BLOCKED" in guest_serial or "SEYRIX PANIC:" in guest_serial:
        _fail("guest reported a blocked authorization or panic before preflight")
    run_id = launch.get("run_id", "")
    _verify_profile(launch, run_id)
    challenge, outputs = _parse_discovery(guest_serial, run_id)
    discovery_at = guest_serial.find("SEYRIX_GPU_OUTPUTS_READY")
    if discovery_at < 0:
        _fail("guest is not staged at the read-only discovery boundary")
    accepted_records = _marker_records(guest_serial, "SEYRIX_GPU_GATE_PERMIT_ACCEPTED")
    if len(accepted_records) != 1:
        _fail("guest must show exactly one accepted discovery grant before host preflight")
    accepted = accepted_records[0]
    if accepted.get("run_id") != run_id or accepted.get("challenge") != challenge or \
       accepted.get("operation") != "virtio-gpu-two-output-discovery" or \
       accepted.get("protocol_version") != "0x0003" or \
       not SHA256_RE.fullmatch(accepted.get("evidence_sha256", "")) or \
       set(accepted) != {"run_id", "challenge", "evidence_sha256", "protocol_version", "operation"}:
        _fail("accepted guest grant is not the same-run read-only discovery scope")
    if expected_stage1_evidence_sha256 is not None and (
        not SHA256_RE.fullmatch(expected_stage1_evidence_sha256) or
        accepted.get("evidence_sha256") != expected_stage1_evidence_sha256
    ):
        _fail("accepted discovery grant evidence digest differs from the independently verified stage-1 bundle")
    if guest_serial.find("SEYRIX_GPU_GATE_PERMIT_ACCEPTED") > discovery_at:
        _fail("guest output discovery record preceded acceptance of the read-only grant")
    if guest_serial.find("SEYRIX_GPU_GATE_PERMIT_ACCEPTED", discovery_at) >= 0:
        _fail("stage-2 mutation grant was already accepted before host preflight")
    wait_records = _marker_records(guest_serial, "SEYRIX_GPU_STAGE2_WAIT")
    if len(wait_records) != 1 or wait_records[0].get("run_id") != run_id or \
       wait_records[0].get("challenge") != challenge or \
       wait_records[0].get("max_age_ms") != "30000" or \
       set(wait_records[0]) != {"run_id", "challenge", "max_age_ms"}:
        _fail("guest did not enter the same-run stage-2 wait after output discovery")
    wait_at = guest_serial.find("SEYRIX_GPU_STAGE2_WAIT")
    if wait_at < discovery_at:
        _fail("guest stage-2 wait marker preceded the output discovery record")
    if guest_serial.find("SEYRIX_GPU_GATE_PERMIT_ACCEPTED", wait_at) >= 0:
        _fail("stage-2 grant was already accepted before host preflight")
    if "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED" in guest_serial:
        _fail("stage-2 mutation grant was already accepted before host preflight")

    devices_before = _verify_pci_topology(qmp_before, run_id)
    devices_after = _verify_pci_topology(qmp_after, run_id)
    if devices_before != devices_after:
        _fail("QMP PCI topology or BAR resources changed during read-only preflight")

    commands = _verify_read_only_trace(trace_text)
    if set(virtio_head_pngs) != {0, 1}:
        _fail("QMP preflight must capture exactly VirtIO-GPU head 0 and head 1")
    head_screens: list[dict[str, Any]] = []
    for output in outputs:
        scanout_id = int(output["scanout_id"])
        screen = _png_facts(virtio_head_pngs[scanout_id], expected_run_id=run_id,
                            expected_device=GPU_DEVICE_ID, expected_head=scanout_id)
        if (screen["width"], screen["height"]) != (output["width"], output["height"]):
            _fail(f"QMP surface geometry differs from guest mode for scanout {scanout_id}")
        head_screens.append(screen)

    vga_before = _png_facts(standard_vga_before, expected_run_id=run_id,
                            expected_device=VGA_DEVICE_ID, expected_head=0)
    vga_after = _png_facts(standard_vga_after, expected_run_id=run_id,
                           expected_device=VGA_DEVICE_ID, expected_head=0)
    if (vga_before["width"], vga_before["height"]) != (VGA_WIDTH, VGA_HEIGHT) or \
       (vga_before["width"], vga_before["height"], vga_before["pixels_sha256"]) != \
       (vga_after["width"], vga_after["height"], vga_after["pixels_sha256"]):
        _fail("Standard VGA baseline geometry or pixels changed during the read-only preflight")

    evidence = {
        "schema": 1,
        "status": "PASS_TWO_OUTPUT_PREFLIGHT",
        "profile_id": PROFILE_ID,
        "authorization_scope": "two-output-v3",
        "qemu_package": phase9g5b.PINNED_QEMU_PACKAGE,
        "qemu_sha256": launch["qemu_binary"]["sha256"],
        "bios_sha256": launch["firmware"]["bios"]["sha256"],
        "standard_vga_rom_sha256": launch["firmware"]["standard_vga_option_rom"]["sha256"],
        "production_iso_sha256": launch["production_iso"]["sha256"],
        "run_id": run_id,
        "challenge": challenge,
        "stage1_evidence_sha256": accepted["evidence_sha256"],
        "guest_serial_sha256": digest_bytes(guest_serial.replace("\r", "").encode("utf-8")),
        "read_only_trace_sha256": digest_bytes(trace_text.replace("\r", "").encode("utf-8")),
        "gpu_bdf": GPU_BDF,
        "standard_vga_bdf": VGA_BDF,
        "max_outputs": 2,
        "scanout_ids": [0, 1],
        "outputs": outputs,
        "edid_valid_mask": 0x3,
        "read_only_commands": commands,
        "pci_topology_sha256": digest_bytes(canonical_json(devices_before)),
        "qmp_before_sha256": digest_bytes(canonical_json(qmp_before)),
        "qmp_after_sha256": digest_bytes(canonical_json(qmp_after)),
        "virtio_surfaces": head_screens,
        "standard_vga_baseline": vga_before,
        "standard_vga_after_preflight": vga_after,
        "standard_vga_pixels_unchanged": True,
        "resource_or_scanout_mutations_before_grant": 0,
    }
    encoded = canonical_json(evidence)
    evidence["preflight_evidence_sha256"] = digest_bytes(encoded)
    return evidence

