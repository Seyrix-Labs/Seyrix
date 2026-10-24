#!/usr/bin/env python3
"""Run-bound BIOS production VirtIO-GPU ownership-gate evidence."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import uuid
from pathlib import Path
from typing import Any

import phase9g5b_ownership as phase9g5b


SCHEMA = 1
PROFILE_ID = "bios-pc-q35-9.2-tcg-single-v1"
RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
QEMU_VENDOR = 0x1AF4
QEMU_GPU = 0x1050
VGA_VENDOR = 0x1234
VGA_DEVICE = 0x1111
VGA_BASE = 0xFD000000
VGA_SIZE = 0x01000000
GPU_BAR1 = (0xFEBF1000, 0x1000)
GPU_BAR4 = (0xFE000000, 0x4000)
FB = (0xFD000000, 4096000, 1280, 800, 5120, 32)
EXPECTED_FIRMWARE_GPU_WRITES = (
    (0x10, 0xFFFFFFFF), (0x10, 0), (0x14, 0xFFFFFFFF), (0x14, 0),
    (0x18, 0xFFFFFFFF), (0x18, 0), (0x1C, 0xFFFFFFFF), (0x1C, 0),
    (0x20, 0xFFFFFFFF), (0x20, 0xC), (0x24, 0xFFFFFFFF), (0x24, 0),
    (0x30, 0xFFFFF800), (0x30, 0), (0x14, GPU_BAR1[0]),
    (0x20, GPU_BAR4[0] & 0xFFFFFFFF), (0x24, 0), (0x3C, 0xB), (0x04, 0x0103),
)
EXPECTED_FIRMWARE_VGA_WRITES = (
    (0x10, 0xFFFFFFFF), (0x10, 0x8), (0x14, 0xFFFFFFFF), (0x14, 0),
    (0x18, 0xFFFFFFFF), (0x18, 0), (0x1C, 0xFFFFFFFF), (0x1C, 0),
    (0x20, 0xFFFFFFFF), (0x20, 0), (0x24, 0xFFFFFFFF), (0x24, 0),
    (0x30, 0xFFFFF800), (0x30, 0), (0x30, 0xFEBE0000),
    (0x18, 0xFEBF0000), (0x10, VGA_BASE), (0x04, 0x0103),
    (0x30, 0xFFFFFFFE), (0x30, 0xFEBE0001), (0x30, 0xFEBE0000),
)
EXPECTED_FIRMWARE_VGA_MAPPINGS = (
    ("add", "VGA", "00:02.0", 0, VGA_BASE, VGA_SIZE),
    ("add", "VGA", "00:02.0", 2, 0xFEBF0000, 0x1000),
    ("add", "VGA", "00:02.0", 6, 0xFEBE0000, 0x10000),
    ("del", "VGA", "00:02.0", 6, 0xFEBE0000, 0x10000),
)
VIRTIO_PATH = "/machine/peripheral/seyrix-virtio-gpu/virtio-backend"
REQUIRED_EVIDENCE = {
    "launch.json", "qmp-initial.json", "qmp-gate.json", "qmp-live.json",
    "qmp-final.json", "qmp-normalized.json", "guest-serial.log",
    "guest-observations.json", "qemu.log", "qemu-trace-prelaunch.log",
    "qemu-trace-gate.log", "qemu-trace.log", "virtio-gpu-trace-events.txt",
    "build-marker.json", "kernel.map", "ownership-proof.json",
}
NO_POST_INIT_GPU_EVENTS = re.compile(
    r"(?:virtio_gpu_(?!features\b)|virtio_queue_notify\b|"
    r"virtio_pci_notify(?:_write(?:_pio)?)?\b)"
)


class VerificationError(RuntimeError):
    pass


def sha256_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_bytes((json.dumps(value, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def _require(condition: bool, message: str, errors: list[str]) -> None:
    if not condition:
        errors.append(message)


def _marker_records(serial: str, prefix: str) -> list[dict[str, str]]:
    records = []
    for line in serial.replace("\r", "").splitlines():
        if prefix not in line:
            continue
        tail = line[line.find(prefix) + len(prefix):].strip()
        values: dict[str, str] = {}
        for token in tail.split():
            if "=" in token:
                key, value = token.split("=", 1)
                values[key] = value
        records.append(values)
    return records


def parse_guest_observations(serial: str) -> dict[str, Any]:
    ready = _marker_records(serial, "SEYRIX_GPU_GATE_READY")
    accepted = _marker_records(serial, "SEYRIX_GPU_GATE_PERMIT_ACCEPTED")
    results = _marker_records(serial, "SEYRIX_GPU_GATE_RESULT")
    disabled = _marker_records(serial, "SEYRIX_GPU_GATE_DISABLED")
    blocked = _marker_records(serial, "SEYRIX_GPU_GATE_BLOCKED")
    released = _marker_records(serial, "SEYRIX_GPU_GATE_RELEASED")
    return {
        "ready": ready,
        "permit_accepted": accepted,
        "result": results,
        "disabled": disabled,
        "blocked": blocked,
        "released": released,
        "idle_loop_reached": "Entering kernel idle loop." in serial,
        "normal_shell_reached": "Welcome to Seyrix" in serial and "$ " in serial,
        "kernel_started": "Seyrix Kernel" in serial,
        "panic": "SEYRIX PANIC:" in serial,
    }


def _marker_int(record: dict[str, str], name: str) -> int:
    value = record.get(name)
    if value is None:
        raise VerificationError(f"guest gate marker is missing {name}")
    try:
        return int(value, 0)
    except ValueError as error:
        raise VerificationError(f"guest gate marker has invalid {name}={value!r}") from error


def _field(records: list[dict[str, str]], key: str, name: str) -> str:
    if len(records) != 1 or key not in records[0]:
        raise VerificationError(f"guest must emit exactly one {name} record containing {key}")
    return records[0][key]


def _qmp_devices(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    return phase9g5b.normalize_qmp_pci(snapshot.get("query-pci"))["devices"]


def _find_one(items: list[dict[str, Any]], predicate, description: str) -> dict[str, Any]:
    found = [item for item in items if predicate(item)]
    if len(found) != 1:
        raise VerificationError(f"expected exactly one {description}, found {len(found)}")
    return found[0]


def _guest_completed(guest: dict[str, Any]) -> bool:
    return guest.get("idle_loop_reached") is True or guest.get("normal_shell_reached") is True


def _check_serial_channel(launch: dict[str, Any], errors: list[str]) -> None:
    endpoint = launch.get("serial_endpoint", {})
    port = endpoint.get("port")
    _require(endpoint.get("host") == "127.0.0.1" and isinstance(port, int) and
             1 <= port <= 65535 and endpoint.get("server") == "qemu" and
             endpoint.get("client") == "verifier",
             "guest serial evidence channel is not bound to the runner's loopback endpoint", errors)
    args = launch.get("argv", [])
    chardevs = [args[index + 1] for index, value in enumerate(args[:-1]) if value == "-chardev"]
    _require(any(value.startswith("socket,id=seyrix-serial,host=127.0.0.1,port=") and
                 value.endswith(",server=on,wait=off") and
                 isinstance(port, int) and f"port={port}," in value for value in chardevs),
             "QEMU serial chardev does not match the recorded private loopback endpoint", errors)
    serials = [args[index + 1] for index, value in enumerate(args[:-1]) if value == "-serial"]
    _require(serials == ["chardev:seyrix-serial"],
             "QEMU serial is not routed through the captured verifier-owned channel", errors)


def _check_profile_resources(snapshot: dict[str, Any], *, gpu_present: bool,
                             require_fb: bool, guest_ready: dict[str, str] | None,
                             errors: list[str], exact_resources: bool = True) -> dict[str, Any]:
    devices = _qmp_devices(snapshot)
    try:
        phase9g5b._check_qmp_resources(devices, errors)
    except Exception as error:
        errors.append(f"malformed QMP resources: {error}")
    displays = [item for item in devices if item["class_base"] == 3]
    _require(len(displays) == (2 if gpu_present else 1),
             f"display device count is {len(displays)}, expected {2 if gpu_present else 1}", errors)
    vga = [item for item in devices if item["vendor"] == VGA_VENDOR and item["device"] == VGA_DEVICE]
    if len(vga) != 1:
        errors.append(f"expected exactly one Standard VGA device, found {len(vga)}")
        return {}
    vga_device = vga[0]
    _require(vga_device["bdf"] == "0000:00:02.0" and vga_device["qdev_id"] == "seyrix-standard-vga",
             "Standard VGA identity or BDF differs from the validated profile", errors)
    vga0 = [region for region in vga_device["regions"] if region["bar"] == 0]
    _require(len(vga0) == 1, "Standard VGA BAR0 is missing or ambiguous", errors)
    if len(vga0) == 1 and exact_resources:
        _require((vga0[0]["type"], vga0[0]["address"], vga0[0]["size"]) ==
                 ("memory", VGA_BASE, VGA_SIZE), "Standard VGA BAR0 differs from the pinned extent", errors)

    gpu_devices = [item for item in devices if item["qdev_id"] == "seyrix-virtio-gpu"]
    _require(len(gpu_devices) == (1 if gpu_present else 0),
             f"VirtIO-GPU count is {len(gpu_devices)}, expected {1 if gpu_present else 0}", errors)
    gpu_device: dict[str, Any] = {}
    if gpu_present and len(gpu_devices) == 1:
        gpu_device = gpu_devices[0]
        _require(gpu_device["bdf"] == "0000:00:03.0" and gpu_device["vendor"] == QEMU_VENDOR and
                 gpu_device["device"] == QEMU_GPU and gpu_device["class_base"] == 3,
                 "VirtIO-GPU identity or BDF differs from the pinned profile", errors)
        observed = {}
        for region in gpu_device["regions"]:
            observed[region["bar"]] = (region["type"], region["address"], region["size"])
        if exact_resources:
            _require(observed.get(1) == ("memory", *GPU_BAR1), "VirtIO-GPU BAR1 extent differs from the pinned profile", errors)
            _require(observed.get(4) == ("memory", *GPU_BAR4), "VirtIO-GPU BAR4 extent differs from the pinned profile", errors)
            for index in range(6):
                if index not in {1, 4}:
                    _require(index not in observed, f"unexpected assigned VirtIO-GPU BAR{index}", errors)
        if len(vga0) == 1 and exact_resources:
            fb_start, fb_bytes = FB[0], FB[1]
            fb_end = fb_start + fb_bytes
            for bar, (kind, base, size) in observed.items():
                if kind == "memory" and base > 0 and size > 0:
                    _require(not (fb_start < base + size and base < fb_end),
                             f"VirtIO-GPU BAR{bar} overlaps the Standard VGA framebuffer", errors)

    if gpu_present:
        try:
            phase9g5b._check_virtio_state(snapshot, "ownership-gate", errors)
        except Exception as error:
            errors.append(f"malformed QMP VirtIO state: {error}")
        virtio = snapshot.get("query-virtio")
        _require(isinstance(virtio, list) and len(virtio) == 1 and
                 virtio[0].get("name") == "virtio-gpu" and virtio[0].get("path") == VIRTIO_PATH,
                 "QMP does not identify exactly the pinned modern VirtIO-GPU", errors)

    if require_fb:
        if guest_ready is None:
            errors.append("production opt-in run lacks its pre-initialization guest observation")
        else:
            try:
                observed_fb = tuple(_marker_int(guest_ready, key) for key in
                                    ("fb_base", "fb_bytes", "fb_width", "fb_height", "fb_pitch", "fb_bpp"))
                _require(observed_fb == FB, "guest framebuffer observation differs from the validated Standard VGA mode", errors)
                _require(guest_ready.get("fb_selected") == "0" and guest_ready.get("fb_count") == "1" and
                         guest_ready.get("fb_mapping_stable") == "1",
                         "guest did not prove a unique, stable Standard VGA framebuffer mapping", errors)
            except VerificationError as error:
                errors.append(str(error))
    return {"devices": devices, "vga": vga_device, "gpu": gpu_device}


def _check_qmp_stage(snapshots: list[tuple[str, dict[str, Any]]], run_id: str,
                     gpu_present: bool, errors: list[str]) -> dict[str, Any]:
    normalized = {}
    for label, snapshot in snapshots:
        _require(snapshot.get("run_id") == run_id, f"{label} QMP snapshot is not bound to this run id", errors)
        normalized[label] = phase9g5b.normalize_qmp_pci(snapshot.get("query-pci"))
    initial = snapshots[0][1]
    _require(initial.get("query-status", {}).get("status") in {"prelaunch", "paused"} and
             initial.get("query-status", {}).get("running") is False,
             "initial QMP topology was not captured before vCPU execution", errors)
    for label, snapshot in snapshots[1:-1]:
        _require(snapshot.get("query-status", {}).get("running") is True,
                 f"{label} QMP snapshot was not captured while the guest was running", errors)
    final = snapshots[-1][1]
    _require(final.get("query-status", {}).get("running") is False and
             final.get("query-status", {}).get("status") in {"paused", "prelaunch"},
             "final QMP snapshot was not captured after a successful stop", errors)
    for previous, current in zip(snapshots[1:-1], snapshots[2:-1]):
        _require(normalized[previous[0]]["devices"] == normalized[current[0]]["devices"],
                 f"PCI topology or resources changed between {previous[0]} and {current[0]}", errors)
    if gpu_present:
        for label, snapshot in snapshots[1:]:
            try:
                phase9g5b._check_virtio_state(snapshot, label, errors)
            except Exception as error:
                errors.append(f"{label} QMP VirtIO state is malformed: {error}")
    return normalized


def _trace_qmp_devices(snapshot: dict[str, Any]) -> list[dict[str, Any]]:
    return _qmp_devices(snapshot)


def _assert_prelaunch_signature(prelaunch: list[str], errors: list[str]) -> None:
    expected = phase9g5b.PRELAUNCH_TRACE_LINES
    _require(len(prelaunch) >= expected, "pre-vCPU trace is shorter than the validated reset signature", errors)
    if len(prelaunch) < expected:
        return
    signature = prelaunch[-expected:]
    _require(bool(re.fullmatch(r"virtio_set_status vdev [0-9a-fA-F]+ val 0", signature[0])) and
             signature[1] == "virtio_gpu_features virgl 0",
             "pre-vCPU trace does not match the independently validated QEMU reset signature", errors)
    auxiliary = prelaunch[:-expected]
    _require(len(auxiliary) <= 1 and all(re.fullmatch(
        r"memory_region_ops_write cpu -1 mr [0-9a-fA-F]+ addr 0xfee00000 value 0x0 size 4 name 'apic-msi'",
        line) for line in auxiliary), "pre-vCPU trace contains an unaccounted event", errors)


def _status_events(lines: list[str], errors: list[str]) -> list[tuple[int, str, str]]:
    pattern = re.compile(r"^virtio_set_status vdev ([0-9a-fA-F]+) val (\d+)$")
    result = []
    for index, line in enumerate(lines):
        if not line.startswith("virtio_set_status"):
            continue
        match = pattern.fullmatch(line)
        if match is None:
            errors.append(f"malformed generic VirtIO status callback at trace line {index + 1}")
        else:
            result.append((index, match.group(1), match.group(2)))
    return result


def _check_firmware_gpu_config_writes(lines: list[str], errors: list[str]) -> None:
    pattern = re.compile(
        r"^pci_cfg_write virtio-gpu-pci 00:03\.0 @0x([0-9a-fA-F]+) <- 0x([0-9a-fA-F]+)$"
    )
    writes = []
    for line in lines:
        if not line.startswith("pci_cfg_write virtio-gpu-pci 00:03.0 "):
            continue
        match = pattern.fullmatch(line)
        if match is None:
            errors.append("malformed VirtIO-GPU PCI configuration write: " + line)
        else:
            writes.append((int(match.group(1), 16), int(match.group(2), 16)))
    _require(tuple(writes) == EXPECTED_FIRMWARE_GPU_WRITES,
             "firmware VirtIO-GPU PCI writes differ from the independently validated BIOS sequence", errors)


def _check_firmware_vga_config_writes(lines: list[str], errors: list[str]) -> None:
    pattern = re.compile(r"^pci_cfg_write VGA 00:02\.0 @0x([0-9a-fA-F]+) <- 0x([0-9a-fA-F]+)$")
    writes = []
    for line in lines:
        if not line.startswith("pci_cfg_write VGA 00:02.0 "):
            continue
        match = pattern.fullmatch(line)
        if match is None:
            errors.append("malformed Standard VGA PCI configuration write: " + line)
        else:
            writes.append((int(match.group(1), 16), int(match.group(2), 16)))
    _require(tuple(writes) == EXPECTED_FIRMWARE_VGA_WRITES,
             "Standard VGA PCI writes differ from the pinned BIOS/ROM setup sequence", errors)


def _check_vga_mapping_events(full_lines: list[str], gate_lines: list[str],
                              errors: list[str]) -> None:
    pattern = re.compile(
        r"^pci_update_mappings_(add|del) (\S+) ([0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-7]) "
        r"(\d+),0x([0-9a-fA-F]+)\+0x([0-9a-fA-F]+)$"
    )
    vga_events = []
    post_gate_vga_events = []
    for index, line in enumerate(full_lines):
        if "pci_update_mappings_" not in line:
            continue
        match = pattern.fullmatch(line)
        if match is None:
            errors.append("malformed PCI resource mapping trace: " + line)
            continue
        action, name, bdf, bar, base, size = match.groups()
        if bdf.lower() == "00:02.0":
            event = (action, name, bdf.lower(), int(bar), int(base, 16), int(size, 16))
            vga_events.append(event)
            if index >= len(gate_lines):
                post_gate_vga_events.append(event)
    _require(tuple(vga_events) == EXPECTED_FIRMWARE_VGA_MAPPINGS,
             "Standard VGA BAR mapping sequence differs from the pinned BIOS/ROM setup", errors)
    _require(not post_gate_vga_events,
             "Standard VGA BAR mapping changed after the ownership gate", errors)


def _check_callback_attribution(launch: dict[str, Any], prelaunch: list[str],
                                gate_lines: list[str], full_lines: list[str],
                                gate: dict[str, Any], final: dict[str, Any],
                                guest: dict[str, Any], opted_in: bool,
                                errors: list[str]) -> list[dict[str, Any]]:
    _require(launch.get("callback_attribution_proof") == phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
             "generic callback evidence is not tied to the independently validated Phase 9G.5B.4 proof", errors)
    _require(full_lines[:len(prelaunch)] == prelaunch,
             "full trace does not preserve the pre-vCPU trace prefix", errors)
    _require(full_lines[:len(gate_lines)] == gate_lines,
             "full trace does not preserve the pre-permit gate trace prefix", errors)
    callbacks = _status_events(full_lines, errors)
    expected_count = 4 if gate.get("query-virtio") else 0
    _require(len(callbacks) == expected_count,
             f"generic status callback count is {len(callbacks)}, expected {expected_count}", errors)
    if not expected_count or len(callbacks) != expected_count:
        return []
    _require(len({item[1] for item in callbacks}) == 1,
             "generic status callbacks do not belong to one stable QEMU device instance", errors)
    _require(all(item[2] == "0" for item in callbacks),
             "generic status callback changed the VirtIO status register", errors)
    indices = [item[0] for item in callbacks]
    _check_firmware_gpu_config_writes(gate_lines, errors)
    prelaunch_status = [i for i, line in enumerate(prelaunch) if line.startswith("virtio_set_status ")]
    _require(len(prelaunch_status) == 1 and indices[0] == prelaunch_status[0],
             "callback ordinal 1 is not the pre-vCPU qdev reset", errors)
    _require(indices[1] == len(prelaunch),
             "callback ordinal 2 is not immediately after QMP cont and before vCPU work", errors)
    _require(indices[2] < len(gate_lines) and indices[3] >= len(gate_lines),
             "firmware or diagnostic QMP-stop callback crossed the pre-permit boundary", errors)
    _require(indices[3] == len(full_lines) - 1,
             "callback ordinal 4 is not the final trace event after QMP stop", errors)
    _require(final.get("stop-result") == {},
             "callback ordinal 4 is not bound to the runner's successful QMP stop", errors)
    if opted_in:
        _require(len(guest.get("blocked", [])) == 1 and
                 guest["blocked"][0].get("reason") == "secure-host-attestation-unavailable" and
                 len(guest.get("released", [])) == 1 and
                 guest["released"][0].get("reason") == "normal-boot-only" and
                 not guest.get("result") and not guest.get("permit_accepted") and
                 _guest_completed(guest),
                 "QMP-stop callback is not after the fail-closed opt-in block and normal kernel completion", errors)
    else:
        _require(_guest_completed(guest),
                 "QMP-stop callback is not after the normal guest completion observation", errors)

    command_re = re.compile(r"^pci_cfg_(read|write) virtio-gpu-pci 00:03\.0 @0x4 (?:->|<-) 0x([0-9a-fA-F]+)$")
    accesses = []
    for index, line in enumerate(gate_lines):
        if re.match(r"^pci_cfg_(?:read|write) virtio-gpu-pci 00:03\.0 @0x4(?:\s|$)", line):
            match = command_re.fullmatch(line)
            if match is None:
                errors.append("malformed GPU PCI Command-register transaction: " + line)
            else:
                accesses.append((index, match.group(1), int(match.group(2), 16)))
    writes = [item for item in accesses if item[1] == "write"]
    _require(len(writes) == 1 and writes[0][2] == 0x0103,
             "firmware Command-register write is not exactly 0x0000 to 0x0103", errors)
    if writes:
        write_index = writes[0][0]
        prior = [item for item in accesses if item[1] == "read" and item[0] < write_index]
        later = [item for item in accesses if item[1] == "read" and write_index < item[0] < len(gate_lines)]
        _require(bool(prior) and prior[-1][2] == 0,
                 "firmware Command-register write was not preceded by the BME-clear zero state", errors)
        _require(bool(later) and later[-1][2] & 0xFFFF == 0x0103 and not (later[-1][2] & 4),
                 "final no-op callback is not bound to Command=0x0103 with BME clear", errors)
        first_after_start = [item for item in accesses if item[0] > indices[1]]
        _require(bool(first_after_start) and first_after_start[0][1:] == ("read", 0),
                 "startup callback is not followed by the expected unassigned Command state", errors)

        gpu_devices = _trace_qmp_devices(gate)
        gpu = [device for device in gpu_devices if device.get("qdev_id") == "seyrix-virtio-gpu"]
        mapping_lines = []
        if len(gpu) == 1:
            for region in sorted(gpu[0]["regions"], key=lambda item: item["bar"]):
                if region["type"] == "memory" and region["address"] > 0 and region["size"] > 0:
                    mapping_lines.append(
                        f"pci_update_mappings_add virtio-gpu-pci 00:03.0 {region['bar']},"
                        f"0x{region['address']:x}+0x{region['size']:x}"
                    )
        _require(full_lines[write_index:indices[2] + 1] ==
                 [full_lines[write_index], *mapping_lines, full_lines[indices[2]]],
                 "callback ordinal 3 does not follow the exact firmware Command write and BAR mappings", errors)

    return [
        {"ordinal": proof["ordinal"], "source": proof["source"], "stage": proof["stage"],
         "trace_line": callbacks[index][0] + 1, "status": int(callbacks[index][2])}
        for index, proof in enumerate(phase9g5b.CALLBACK_ATTRIBUTION_PROOF["status_callbacks"])
    ]


def _check_after_gate_trace(full_lines: list[str], gate_lines: list[str], qmp_gate: dict[str, Any],
                            qmp_live: dict[str, Any], errors: list[str]) -> tuple[int, int]:
    _require(full_lines[:len(gate_lines)] == gate_lines,
             "trace prefix changed after the guest fail-closed gate", errors)
    suffix = full_lines[len(gate_lines):]
    for line in suffix:
        if NO_POST_INIT_GPU_EVENTS.search(line):
            errors.append("blocked VirtIO-GPU emitted command, feature, queue, or scanout activity: " + line)
        if "virtio_gpu_features" in line:
            errors.append("VirtIO-GPU feature negotiation occurred without a guest-verifiable ownership grant: " + line)

    qmp_devices = _trace_qmp_devices(qmp_gate)
    gpu = [device for device in qmp_devices if device.get("qdev_id") == "seyrix-virtio-gpu"]
    ranges = []
    if len(gpu) == 1:
        for region in gpu[0]["regions"]:
            if region["address"] > 0 and region["size"] > 0:
                ranges.append((region["address"], region["address"] + region["size"], region["bar"]))
    for line in full_lines:
        if "memory_region_ops_write" not in line:
            continue
        match = re.search(r"\baddr 0x([0-9a-fA-F]+)\b", line)
        if match is None:
            errors.append("malformed QEMU MMIO-write trace: " + line)
            continue
        address = int(match.group(1), 16)
        for start, end, bar in ranges:
            if start <= address < end:
                errors.append(f"VirtIO-GPU BAR{bar} MMIO write occurred before an authorized submit: {line}")

    command_re = re.compile(r"^pci_cfg_(?:read|write) virtio-gpu-pci 00:03\.0 @0x4 (?:->|<-) 0x([0-9a-fA-F]+)$")
    command_reads = []
    for line in full_lines:
        if not re.match(r"^pci_cfg_(?:read|write) virtio-gpu-pci 00:03\.0 @0x4(?:\s|$)", line):
            continue
        match = command_re.fullmatch(line)
        if match is None:
            errors.append("malformed GPU PCI Command transaction: " + line)
        else:
            command_reads.append(int(match.group(1), 16))
    _require(bool(command_reads) and all(not (value & 4) for value in command_reads),
             "GPU Bus Master Enable was observed in a traced Command-register transaction", errors)

    firmware_trace = [line for line in full_lines[:len(gate_lines)] if line.startswith("pci_cfg_write ")]
    guest_trace = [line for line in suffix if line.startswith("pci_cfg_write ")]
    # The gate boundary is after BIOS enumeration and guest passive discovery. Count all
    # configuration writes on each side separately, then require zero GPU writes after it.
    _require(bool(firmware_trace), "run-bound trace contains no attributable firmware PCI writes", errors)
    _require(not any("virtio-gpu-pci 00:03.0" in line for line in guest_trace),
             "production guest performed active VirtIO-GPU PCI configuration without authorization", errors)
    _require(not any("VGA 00:02.0" in line for line in guest_trace),
             "production guest changed Standard VGA PCI configuration after the ownership gate", errors)

    mapping_pattern = re.compile(
        r"^pci_update_mappings_(add|del) (\S+) ([0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-7]) "
        r"(\d+),0x([0-9a-fA-F]+)\+0x([0-9a-fA-F]+)$"
    )
    mapping_events = []
    post_gate_mapping_events = []
    for line_index, line in enumerate(full_lines):
        if "pci_update_mappings_" not in line:
            continue
        match = mapping_pattern.fullmatch(line)
        if match is None:
            errors.append("malformed PCI resource mapping trace: " + line)
            continue
        action, name, address, index, base, size = match.groups()
        event = (action, name, address.lower(), int(index), int(base, 16), int(size, 16))
        mapping_events.append(event)
        if line_index >= len(gate_lines):
            post_gate_mapping_events.append(event)
    if len(gpu) == 1:
        allowed_gpu_extents = {
            (1, GPU_BAR1[0], GPU_BAR1[1]), (4, GPU_BAR4[0], GPU_BAR4[1]),
        }
        for event in mapping_events:
            if event[2] != "00:03.0":
                continue
            _require(event[5] == 0 or (event[3], event[4], event[5]) in allowed_gpu_extents,
                     "VirtIO-GPU mapping crossed a validated BAR extent", errors)
    _require(not any(item[2] == "00:03.0" for item in post_gate_mapping_events),
             "VirtIO-GPU mapped a resource after the gate", errors)

    return len(firmware_trace), len(guest_trace)


def verify_prepermit_gate(*, launch: dict[str, Any], qmp_initial: dict[str, Any],
                          qmp_gate: dict[str, Any], prelaunch_trace_text: str,
                          gate_trace_text: str, guest: dict[str, Any],
                          expected_run_id: str, profile_id: str = PROFILE_ID,
                          waiting_for_grant: bool = False) -> dict[str, Any]:
    errors: list[str] = []
    _require(RUN_ID_RE.fullmatch(expected_run_id) is not None, "run id is malformed", errors)
    _require(launch.get("run_id") == expected_run_id and qmp_initial.get("run_id") == expected_run_id and
             qmp_gate.get("run_id") == expected_run_id, "pre-permit inputs do not share the fresh run id", errors)
    _require(launch.get("firmware_mode") == "BIOS" and launch.get("profile") == profile_id,
             "pre-permit launch is outside the BIOS-only validated profile", errors)
    _require(launch.get("machine") == phase9g5b.PINNED_MACHINE and
             launch.get("acceleration") == "tcg,thread=single" and
             launch.get("automatic_devices_disabled") is True and
             launch.get("passthrough") is False and launch.get("host_gpu_acceleration") is False,
             "pre-permit launch is outside the isolated single-thread TCG profile", errors)
    _require(launch.get("qemu_binary", {}).get("sha256") == phase9g5b.PINNED_QEMU_SHA256,
             "pre-permit QEMU binary hash differs from the pinned original binary", errors)
    _require(launch.get("qemu_version", {}).get("version") == phase9g5b.PINNED_QEMU_VERSION and
             launch.get("qemu_version", {}).get("package") == phase9g5b.PINNED_QEMU_PACKAGE,
             "pre-permit QEMU version/package differs from the pinned original build", errors)
    _require(launch.get("callback_attribution_proof") == phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
             "pre-permit callback attribution differs from Phase 9G.5B.4 evidence", errors)
    shared = phase9g5b.CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]
    _require(launch.get("firmware", {}).get("bios", {}).get("sha256") == shared["bios_sha256"] and
             launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256") ==
             shared["standard_vga_option_rom_sha256"],
             "pre-permit firmware identity differs from independently validated callback evidence", errors)
    pre_vcpu = launch.get("pre_vcpu_evidence", {})
    _require(pre_vcpu.get("run_id") == expected_run_id and
             pre_vcpu.get("stage") == "pre-vcpu-before-cont" and
             pre_vcpu.get("qmp_initial_sha256") == sha256_bytes(
                 (json.dumps(qmp_initial, sort_keys=True, separators=(",", ":")) + "\n").encode()) and
             pre_vcpu.get("trace_sha256") == sha256_bytes(prelaunch_trace_text.encode("utf-8")),
             "pre-vCPU QMP/trace hashes are not bound to this run and launch boundary", errors)
    _require(qmp_initial.get("query-version", {}).get("package") == phase9g5b.PINNED_QEMU_PACKAGE and
             qmp_gate.get("query-version") == qmp_initial.get("query-version"),
             "same-run QMP version differs across the ownership gate", errors)
    ready_records = guest.get("ready", [])
    _require(len(ready_records) == 1, "guest did not emit exactly one pre-initialization gate record", errors)
    if len(ready_records) == 1:
        ready = ready_records[0]
        _require(ready.get("run_id") == expected_run_id and ready.get("firmware") == "BIOS" and
                 ready.get("profile") == profile_id, "guest gate identity differs from the fresh BIOS run", errors)
        if waiting_for_grant:
            challenge_text = ready.get("challenge", "")
            _require(re.fullmatch(r"[0-9a-f]{64}", challenge_text) is not None and
                     challenge_text != "0" * 64,
                     "guest RDRAND challenge is malformed or zero", errors)
            _require(ready.get("entropy") == "RDRAND",
                     "guest did not identify the pinned RDRAND challenge source", errors)
            if re.fullmatch(r"[0-9a-f]{64}", challenge_text):
                words = [challenge_text[i:i + 16] for i in range(0, 64, 16)]
                _require(len(set(words)) == 4 and
                         all(word not in {"0" * 16, "f" * 16} for word in words),
                         "guest challenge does not contain four distinct RDRAND words", errors)
        else:
            _require(re.fullmatch(r"0x[0-9a-f]{16}", ready.get("nonce", "")) is not None,
                     "guest gate challenge is malformed", errors)
    _require(qmp_gate.get("query-status", {}).get("running") is True,
             "QMP did not confirm the same VM remained running at the gate", errors)
    gate_topology = _check_profile_resources(qmp_gate, gpu_present=True, require_fb=True,
                                             guest_ready=ready_records[0] if len(ready_records) == 1 else None,
                                             errors=errors)
    _check_profile_resources(qmp_initial, gpu_present=True, require_fb=False,
                              guest_ready=None, errors=errors, exact_resources=False)
    prelaunch = prelaunch_trace_text.splitlines()
    gate_lines = gate_trace_text.splitlines()
    _assert_prelaunch_signature(prelaunch, errors)
    callbacks = _status_events(gate_lines, errors)
    _check_firmware_gpu_config_writes(gate_lines, errors)
    _require(gate_lines[:len(prelaunch)] == prelaunch,
             "pre-permit trace does not preserve the captured QMP-prelaunch prefix", errors)
    _require(len(callbacks) == 3 and all(item[2] == "0" for item in callbacks),
             "pre-permit trace must contain exactly the three attributed status-zero callbacks", errors)
    if len(callbacks) == 3:
        indices = [item[0] for item in callbacks]
        _require(indices[0] == next((i for i, line in enumerate(prelaunch) if line.startswith("virtio_set_status ")), -1),
                 "pre-permit callback 1 is not the pinned pre-vCPU reset", errors)
        _require(indices[1] == len(prelaunch),
                 "pre-permit callback 2 is not the immediate QMP-cont VM-state callback", errors)
        _require(indices[2] > indices[1], "pre-permit callback order is invalid", errors)
        _require(len({item[1] for item in callbacks}) == 1,
                 "pre-permit callbacks do not belong to one stable VirtIO device instance", errors)
    if waiting_for_grant:
        _require(not guest.get("permit_accepted") and not guest.get("result") and
                 not guest.get("blocked"),
                 "guest crossed the gate before the host completed authorization", errors)
    else:
        _require(not guest.get("permit_accepted") and not guest.get("result") and
                 len(guest.get("blocked", [])) == 1 and
                 guest["blocked"][0].get("reason") == "secure-host-attestation-unavailable",
                 "guest did not fail closed because it cannot authenticate host evidence", errors)
    authorization = launch.get("ownership_authorization", {})
    if waiting_for_grant:
        _require(authorization.get("status") == "AWAITING_HOST_VERIFICATION" and
                 authorization.get("permit_sent") is False and
                 authorization.get("guest_signature_verification") == "Ed25519-implemented",
                 "runner must validate the complete evidence before sending a signed grant", errors)
    else:
        _require(authorization.get("status") == "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER" and
                 authorization.get("permit_sent") is False and
                 authorization.get("guest_signature_verification") is False,
                 "runner must retain evidence without sending an unauthenticated guest permit", errors)
    _check_serial_channel(launch, errors)
    command_re = re.compile(
        r"^pci_cfg_(read|write) virtio-gpu-pci 00:03\.0 @0x4 (?:->|<-) 0x([0-9a-fA-F]+)$"
    )
    command_events = []
    for index, line in enumerate(gate_lines):
        if not re.match(r"^pci_cfg_(?:read|write) virtio-gpu-pci 00:03\.0 @0x4(?:\s|$)", line):
            continue
        match = command_re.fullmatch(line)
        if match is None:
            errors.append("malformed pre-permit GPU Command-register transaction: " + line)
        else:
            command_events.append((index, match.group(1), int(match.group(2), 16)))
    command_writes = [item for item in command_events if item[1] == "write"]
    gpu_devices = _qmp_devices(qmp_gate)
    gpu = [item for item in gpu_devices if item.get("qdev_id") == "seyrix-virtio-gpu"]
    _require(len(command_writes) == 1 and command_writes[0][2] == 0x0103,
             "pre-permit trace must contain exactly the attributed firmware Command write 0x0000 to 0x0103", errors)
    if command_writes:
        write_index = command_writes[0][0]
        preceding_reads = [item for item in command_events if item[1] == "read" and item[0] < write_index]
        following_reads = [item for item in command_events if item[1] == "read" and item[0] > write_index]
        _require(bool(preceding_reads) and preceding_reads[-1][2] == 0,
                 "attributed firmware Command write lacks the preceding Command=0 read", errors)
        _require(bool(following_reads) and (following_reads[-1][2] & 0xFFFF) == 0x0103 and
                 not (following_reads[-1][2] & 4),
                 "pre-permit Command state is not 0x0103 with Bus Master Enable clear", errors)
        mapping_lines = []
        if len(gpu) == 1:
            for region in sorted(gpu[0]["regions"], key=lambda item: item["bar"]):
                if region["type"] == "memory" and region["address"] > 0 and region["size"] > 0:
                    mapping_lines.append(
                        f"pci_update_mappings_add virtio-gpu-pci 00:03.0 {region['bar']},"
                        f"0x{region['address']:x}+0x{region['size']:x}"
                    )
        callback3 = callbacks[2][0] if len(callbacks) == 3 else -1
        _require(gate_lines[write_index:callback3 + 1] ==
                 [gate_lines[write_index], *mapping_lines, gate_lines[callback3]],
                 "Command callback does not immediately follow the exact QMP BAR mappings", errors)
    gpu_forbidden = re.compile(
        r"^(?:virtio_gpu_(?!features\b)|virtio_queue_notify\b|virtio_pci_notify|"
        r"virtio_gpu_cmd_)"
    )
    _require(not any(gpu_forbidden.search(line) for line in gate_lines[len(prelaunch):]),
             "pre-permit stage contains GPU command, queue, scanout, or MMIO-write activity", errors)
    _require(sum(line.startswith("virtio_gpu_features ") for line in prelaunch) == 1 and
             not any(line.startswith("virtio_gpu_features ") for line in gate_lines[len(prelaunch):]),
             "pre-permit trace contains unexpected feature negotiation", errors)
    gpu_ranges = []
    if len(gpu) == 1:
        for region in gpu[0]["regions"]:
            if region["type"] == "memory" and region["address"] > 0 and region["size"] > 0:
                gpu_ranges.append((region["address"], region["address"] + region["size"], region["bar"]))
    for line in gate_lines[len(prelaunch):]:
        if not line.startswith("memory_region_ops_write "):
            continue
        match = re.search(r"\baddr 0x([0-9a-fA-F]+)\b", line)
        if match is None:
            errors.append("malformed pre-permit MMIO write trace: " + line)
            continue
        address = int(match.group(1), 16)
        for start, end, bar in gpu_ranges:
            if start <= address < end:
                errors.append(f"pre-permit VirtIO-GPU BAR{bar} MMIO write occurred: {line}")
    if errors:
        raise VerificationError("; ".join(errors))
    evidence = {
        "schema": 1,
        "run_id": expected_run_id,
        "firmware_mode": "BIOS",
        "profile": profile_id,
        "qemu_binary_sha256": launch["qemu_binary"]["sha256"],
        "bios_sha256": launch["firmware"]["bios"]["sha256"],
        "vga_option_rom_sha256": launch["firmware"]["standard_vga_option_rom"]["sha256"],
        "production_iso_sha256": launch["production_iso"]["sha256"],
        "build_marker_sha256": launch["build_marker"]["sha256"],
        "kernel_map_sha256": launch["kernel_map"]["sha256"],
        "qmp_initial_sha256": sha256_bytes((json.dumps(qmp_initial, sort_keys=True, separators=(",", ":")) + "\n").encode()),
        "qmp_gate_sha256": sha256_bytes((json.dumps(qmp_gate, sort_keys=True, separators=(",", ":")) + "\n").encode()),
        "prelaunch_trace_sha256": sha256_bytes(prelaunch_trace_text.encode("utf-8")),
        "gate_trace_sha256": sha256_bytes(gate_trace_text.encode("utf-8")),
        "guest_gate_record": ready_records[0],
        "callback_attribution_proof": phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
        "channel": ("The verifier validates this run's QMP/trace/guest evidence before the grant is issued."
                    if waiting_for_grant else
                    "The verifier validates this run's QMP/trace/guest evidence and stores the digest locally. It sends no permit because the production kernel has no pinned verifier key or signature verifier with which to authenticate the evidence."),
        "host_trust_boundary": ("The local OS, pinned QEMU process, and trusted verifier/signing-key custody are inside the authorization boundary; guest serial bytes remain untrusted until signature and claim checks pass."
                                if waiting_for_grant else
                                "The local OS, this verifier process, and the pinned QEMU process are trusted for evidence collection only. This proof is not guest-verifiable authorization and does not enable active GPU initialization."),
    }
    digest = sha256_bytes((json.dumps(evidence, sort_keys=True, separators=(",", ":")) + "\n").encode())
    return {"status": "PASS_EVIDENCE_ONLY", "run_id": expected_run_id,
            "evidence": evidence, "proof_sha256": digest,
            "callback_ordinals_before_permit": [item[1] for item in callbacks]}


def verify_observations(*, launch: dict[str, Any], qmp_initial: dict[str, Any],
                        qmp_gate: dict[str, Any], qmp_live: dict[str, Any],
                        qmp_final: dict[str, Any], prelaunch_trace_text: str,
                        gate_trace_text: str, full_trace_text: str,
                        trace_event_names: list[str], guest: dict[str, Any],
                        build_marker: dict[str, Any], kernel_map_text: str,
                        proof: dict[str, Any], expected_run_id: str) -> dict[str, Any]:
    errors: list[str] = []
    scenario = launch.get("scenario")
    opted_in = scenario == "present-opt-in"
    gpu_present = scenario != "gpu-absent"
    _require(scenario in {"gpu-absent", "present-disabled", "present-opt-in"},
             "unknown production QEMU scenario", errors)
    _require(launch.get("run_id") == expected_run_id and proof.get("run_id") == expected_run_id,
             "run-bound launch or ownership proof has a mismatched id", errors)
    _require(RUN_ID_RE.fullmatch(expected_run_id) is not None, "run id is malformed", errors)
    _require(launch.get("firmware_mode") == "BIOS" and launch.get("profile") == PROFILE_ID,
             "run is not the exact supported BIOS profile", errors)
    _require(launch.get("machine") == phase9g5b.PINNED_MACHINE and
             launch.get("acceleration") == "tcg,thread=single" and
             launch.get("automatic_devices_disabled") is True and
             launch.get("passthrough") is False and launch.get("host_gpu_acceleration") is False,
             "QEMU launch differs from the validated single-thread TCG profile", errors)
    _require(launch.get("qemu_binary", {}).get("sha256") == phase9g5b.PINNED_QEMU_SHA256 and
             launch.get("qemu_version", {}).get("version") == phase9g5b.PINNED_QEMU_VERSION and
             launch.get("qemu_version", {}).get("package") == phase9g5b.PINNED_QEMU_PACKAGE,
             "QEMU binary/version/package differs from the original pinned B4 executable", errors)
    _require(launch.get("callback_attribution_proof") == phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
             "run does not carry the independently validated callback-attribution proof", errors)
    input_hashes = phase9g5b.CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]
    _require(launch.get("firmware", {}).get("bios", {}).get("sha256") == input_hashes["bios_sha256"],
             "BIOS hash differs from the callback-attribution evidence", errors)
    _require(launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256") ==
             input_hashes["standard_vga_option_rom_sha256"],
             "Standard VGA option ROM differs from the callback-attribution evidence", errors)
    _require(launch.get("production_iso", {}).get("sha256") and launch.get("build_marker", {}).get("sha256") and
             launch.get("kernel_map", {}).get("sha256"), "run evidence omits a production build identity", errors)
    authorization = launch.get("ownership_authorization", {})
    _require(authorization.get("status") == "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER" and
             authorization.get("permit_sent") is False and
             authorization.get("guest_signature_verification") is False,
             "run must preserve host evidence without sending a guest permit", errors)
    _check_serial_channel(launch, errors)
    if opted_in:
        _require(authorization.get("normal_boot_release_sent") is True,
                 "opt-in run did not release the blocked guest into normal boot after evidence capture", errors)
    _require(set(phase9g5b.REQUIRED_TRACE_EVENTS) | {"virtio_gpu_features"} <= set(trace_event_names),
             "QEMU trace-event coverage is incomplete", errors)

    args = launch.get("argv", [])
    _require(isinstance(args, list), "QEMU argv is malformed", errors)
    if isinstance(args, list):
        _require("-no-user-config" in args and "-nodefaults" in args and "-display" in args and
                 args[args.index("-display") + 1] == "none" and "-vga" in args and
                 args[args.index("-vga") + 1] == "none" and "-S" in args,
                 "QEMU launch omitted explicit isolation or prelaunch pause", errors)
        _require("-machine" in args and args[args.index("-machine") + 1] == phase9g5b.PINNED_MACHINE and
                 "-accel" in args and args[args.index("-accel") + 1] == "tcg,thread=single",
                 "QEMU launch did not select the exact machine and TCG profile", errors)
        device_args = [args[index + 1] for index, value in enumerate(args[:-1]) if value == "-device"]
        _require(sum(value.startswith("VGA,") for value in device_args) == 1,
                 "QEMU launch must contain exactly one Standard VGA device", errors)
        _require(sum(value.startswith("virtio-gpu-pci,") for value in device_args) == int(gpu_present),
                 "QEMU GPU device presence differs from the selected case", errors)
        _require(not any("virtio-vga" in value.lower() or "vfio" in value.lower() or
                         "vhost-user" in value.lower() or "virgl=on" in value.lower() or "gl=on" in value.lower()
                         for value in device_args), "QEMU launch includes unsupported GPU mode or passthrough", errors)
        fw_cfg = [args[index + 1] for index, value in enumerate(args[:-1]) if value == "-fw_cfg"]
        optin_values = [value for value in fw_cfg if value.startswith("name=opt/org.seyrix/virtio-gpu/")]
        _require(len(optin_values) == (3 if opted_in else 0),
                 "boot option, run id, and profile are not exactly present for the opt-in case", errors)
        if opted_in:
            _require(any(value == "name=opt/org.seyrix/virtio-gpu/enable,string=1" for value in optin_values) and
                     any(value == f"name=opt/org.seyrix/virtio-gpu/run-id,string={expected_run_id}" for value in optin_values) and
                     any(value == f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}" for value in optin_values),
                     "opt-in QEMU fw_cfg options do not match this run and supported profile", errors)
        else:
            _require(not optin_values, "default-off scenario contains a VirtIO-GPU boot option", errors)

    common_marker_invariants = (
        build_marker.get("production_virtio_gpu_linked") is True and
        build_marker.get("activation_default_off") is True and
        build_marker.get("explicit_opt_in_fails_closed") is True and
        build_marker.get("standard_vga_and_aero_path_changed") is False and
        build_marker.get("automatic_display_ownership_transfer") is False and
        build_marker.get("test_only_instrumentation_included") is False and
        build_marker.get("test_only_symbols_absent") ==
        ["virtio_gpu_test_boot", "display_virtio_gpu_test_run", "virtio_gpu_driver_host_begin",
         "virtio_gpu_driver_host_start"]
    )
    legacy_default_off_marker = (
        build_marker.get("secure_host_attestation_supported") is False and
        build_marker.get("active_gpu_initialization_enabled") is False and
        build_marker.get("ownership_gate_blocker") ==
        "guest cannot authenticate and validate same-run host evidence"
    )
    authenticated_default_off_marker = (
        build_marker.get("secure_host_attestation_supported") is True and
        build_marker.get("active_gpu_initialization_enabled") is True and
        build_marker.get("active_gpu_initialization_requires_authenticated_grant") is True and
        build_marker.get("authorization_protocol_version") == 1 and
        build_marker.get("authorization_protocol_versions") in ([1, 2], [1, 2, 3]) and
        build_marker.get("authorization_protocol_v1_scope") == "virtio-gpu-initialization-only" and
        build_marker.get("authorization_protocol_v2_scopes") ==
        ["virtio-gpu-resource-2d", "virtio-gpu-scanout"] and
        (build_marker.get("authorization_protocol_versions") == [1, 2] or
         (build_marker.get("authorization_protocol_v3_scopes") ==
          ["virtio-gpu-two-output-discovery", "virtio-gpu-two-output"] and
          build_marker.get("authorization_protocol_v3_max_age_ms") == 30000 and
          build_marker.get("authorization_protocol_v3_max_outputs") == 2 and
          build_marker.get("authorization_protocol_v3_per_output_bytes") == 16384 and
          build_marker.get("authorization_protocol_v3_aggregate_bytes") == 32768))
    )
    _require(common_marker_invariants and
             (legacy_default_off_marker or authenticated_default_off_marker),
             "production build marker does not prove the audited default-off driver profile", errors)
    for symbol in ("virtio_gpu_test_boot", "display_virtio_gpu_test_run",
                   "virtio_gpu_driver_host_begin", "virtio_gpu_driver_host_start"):
        _require(re.search(rf"(?i)(?:^|[^\w]){re.escape(symbol)}(?:$|[^\w])", kernel_map_text) is None,
                 f"production kernel map contains test-only symbol {symbol}", errors)
    _require(re.search(r"(?i)(?:^|[^\w])virtio_gpu_init(?:$|[^\w])", kernel_map_text) is not None,
             "production kernel map omits virtio_gpu_init", errors)

    normalized = _check_qmp_stage(
        [("initial", qmp_initial), ("gate", qmp_gate), ("live", qmp_live), ("final", qmp_final)],
        expected_run_id, gpu_present, errors)
    qmp_info = _check_profile_resources(qmp_gate, gpu_present=gpu_present,
                                        require_fb=opted_in,
                                        guest_ready=guest["ready"][0] if len(guest.get("ready", [])) == 1 else None,
                                        errors=errors)
    _check_profile_resources(qmp_live, gpu_present=gpu_present, require_fb=opted_in,
                              guest_ready=guest["ready"][0] if len(guest.get("ready", [])) == 1 else None,
                              errors=errors)
    _check_profile_resources(qmp_final, gpu_present=gpu_present, require_fb=opted_in,
                              guest_ready=guest["ready"][0] if len(guest.get("ready", [])) == 1 else None,
                              errors=errors)

    serial = guest
    if opted_in:
        _require(len(guest.get("ready", [])) == 1 and not guest.get("permit_accepted") and
                 not guest.get("result") and len(guest.get("blocked", [])) == 1 and
                 len(guest.get("released", [])) == 1 and
                 proof.get("status") == "PASS_EVIDENCE_ONLY" and
                 launch.get("ownership_authorization", {}).get("permit_sent") is False,
                 "opt-in did not remain blocked without guest-verifiable signed evidence", errors)
        if guest.get("ready") and guest.get("blocked"):
            ready, blocked = guest["ready"][0], guest["blocked"][0]
            _require(ready.get("run_id") == expected_run_id and blocked.get("run_id") == expected_run_id and
                     guest["released"][0].get("run_id") == expected_run_id and
                     guest["released"][0].get("reason") == "normal-boot-only" and
                     blocked.get("reason") == "secure-host-attestation-unavailable" and
                     ready.get("nonce", "").startswith("0x"),
                     "guest fail-closed result is not bound to the current run and runtime challenge", errors)
            _require(ready.get("firmware") == "BIOS" and ready.get("profile") == PROFILE_ID and
                     ready.get("gpu_bdf") == "0000:00:03.0" and ready.get("gpu_vendor") == "0x1af4" and
                     ready.get("gpu_device") == "0x1050" and ready.get("gpu_class") == "0x03" and
                     ready.get("vga_bdf") == "0000:00:02.0" and ready.get("vga_vendor") == "0x1234" and
                     ready.get("vga_device") == "0x1111" and ready.get("gpu_command") == "0x0103",
                     "guest passive identity or PCI Command state differs from QMP", errors)
        _require(_guest_completed(guest), "production kernel did not reach its normal shell or idle path", errors)
    else:
        _require(not guest.get("ready") and not guest.get("permit_accepted") and not guest.get("result"),
                 "default-off guest emitted an opt-in gate or registration record", errors)
        _require(len(guest.get("disabled", [])) == 1 and _guest_completed(guest),
                 "default-off boot did not record disabled activation and reach the normal shell or idle path", errors)

    prelaunch_lines = prelaunch_trace_text.splitlines()
    gate_lines = gate_trace_text.splitlines()
    full_lines = full_trace_text.splitlines()
    _check_vga_mapping_events(full_lines, gate_lines, errors)
    if gpu_present:
        _assert_prelaunch_signature(prelaunch_lines, errors)
    else:
        _require(not any("virtio_" in line for line in prelaunch_lines),
                 "GPU-absent prelaunch trace contains VirtIO device activity", errors)
        _require(len(prelaunch_lines) <= 1 and all("apic-msi" in line for line in prelaunch_lines),
                 "GPU-absent prelaunch trace contains an unaccounted initialization event", errors)
    firmware_writes: int | None = None
    guest_writes: int | None = None
    callback_records = []
    if gpu_present:
        callback_records = _check_callback_attribution(
            launch, prelaunch_lines, gate_lines, full_lines, qmp_gate, qmp_final,
            guest, opted_in, errors)
        if opted_in:
            # Recompute same-run evidence. The proof is retained for review but never sent as authorization.
            try:
                recomputed = verify_prepermit_gate(
                    launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
                    prelaunch_trace_text=prelaunch_trace_text, gate_trace_text=gate_trace_text,
                    guest=guest,
                    expected_run_id=expected_run_id)
                _require(recomputed == proof,
                         "saved evidence-only proof differs from independent same-run recomputation", errors)
            except VerificationError as error:
                errors.append(f"pre-permit ownership evidence failed recomputation: {error}")
            firmware_writes, guest_writes = _check_after_gate_trace(
                full_lines, gate_lines, qmp_gate, qmp_live, errors)
        else:
            _require(full_lines[:len(gate_lines)] == gate_lines,
                     "default-off full trace does not preserve the gate-stage trace", errors)
            _require(not guest.get("ready") and not guest.get("permit_accepted"),
                     "default-off path unexpectedly waited on or accepted the gate", errors)
    else:
        callbacks = _status_events(full_lines, errors)
        _require(not callbacks, "GPU-absent run emitted VirtIO-GPU status callbacks", errors)
        _require(not any("virtio_gpu_" in line or "virtio_queue_notify" in line for line in full_lines),
                 "GPU-absent run emitted VirtIO-GPU trace activity", errors)

    # Validate the complete pinned BIOS VGA setup sequence on every profile.
    _check_firmware_vga_config_writes(full_lines, errors)

    # Pre-gate BIOS writes and post-gate production-kernel writes are reported independently.
    if not _guest_completed(guest):
        errors.append("guest completion marker is missing")
    if guest.get("panic"):
        errors.append("guest panicked")
    if errors:
        raise VerificationError("; ".join(errors))

    return {
        "schema": SCHEMA,
        "status": "BLOCKED" if opted_in else "PASS",
        "reason": "Guest cannot authenticate and validate host evidence; explicit opt-in remained inactive." if opted_in else None,
        "run_id": expected_run_id,
        "scenario": scenario,
        "ownership_gate": "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER" if opted_in else "NOT_REQUESTED_DEFAULT_OFF",
        "qemu_gpu_present": gpu_present,
        "gpu_backend_registered": False,
        "gpu_backend_dormant": False,
        "secure_host_attestation_supported": False,
        "evidence_only_proof_sha256": proof.get("proof_sha256") if opted_in else None,
        "aero_migration": False,
        "standard_vga_mapping_preserved": True,
        "firmware_pci_config_write_transactions": firmware_writes,
        "post_gate_kernel_pci_config_write_transactions": guest_writes,
        "firmware_gpu_pci_config_write_transactions":
            len(EXPECTED_FIRMWARE_GPU_WRITES) if gpu_present else 0,
        "firmware_vga_pci_config_write_transactions": len(EXPECTED_FIRMWARE_VGA_WRITES),
        "pci_config_write_accounting_scope": (
            "pre-gate BIOS/firmware writes versus post-gate production-kernel writes; "
            "guest PCI discovery before gate is passive"
            if opted_in else
            "all-device transaction split unavailable because the default-off path has no preinitialization gate"
        ),
        "postrelease_status_callbacks_attributed": callback_records[1:],
        "callback_attribution_proof": {
            "baseline_run_id": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["original_binary_run"]["run_id"],
            "baseline_trace_sha256": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["original_binary_run"]["trace_sha256"],
            "independent_attribution_run_id": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["independent_attribution_run"]["run_id"],
            "independent_attribution_trace_sha256": phase9g5b.CALLBACK_ATTRIBUTION_PROOF["independent_attribution_run"]["trace_sha256"],
        },
        "qmp_devices": len(qmp_info.get("devices", [])),
        "qmp_gpu_bdf": qmp_info.get("gpu", {}).get("bdf"),
        "guest_observations": serial,
        "firmware_mode": "BIOS",
        "uefi_status": "BLOCKED",
    }


def _qmp_snapshot(qmp: phase9g5b.Qmp, run_id: str, *, gpu_present: bool) -> dict[str, Any]:
    snapshot = {
        "run_id": run_id,
        "query-version": qmp.command("query-version"),
        "query-status": qmp.command("query-status"),
        "query-pci": qmp.command("query-pci"),
    }
    try:
        snapshot["query-virtio"] = qmp.command("x-query-virtio")
    except RuntimeError as error:
        if gpu_present or "No virtio devices found" not in str(error):
            raise
        snapshot["query-virtio"] = []
    gpu = [item for item in snapshot["query-virtio"] if item.get("name") == "virtio-gpu"]
    if gpu:
        if len(gpu) != 1 or gpu[0].get("path") != VIRTIO_PATH:
            raise RuntimeError("QMP did not expose one VirtIO-GPU at the validated device path")
        snapshot.update(phase9g5b.qmp_virtio_snapshot(qmp, run_id, VIRTIO_PATH))
        snapshot["query-virtio"] = qmp.command("x-query-virtio")
    return snapshot


def _wait_for_serial(process: subprocess.Popen[bytes], serial_path: Path, marker: str,
                     timeout: float, *, allow_blocked_record: bool = False) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        serial = phase9g5b.read_text(serial_path).replace("\r", "")
        if marker in serial:
            return serial
        awaiting_blocked_record = marker.startswith("SEYRIX_GPU_GATE_BLOCKED ")
        if "SEYRIX PANIC:" in serial or (
            "SEYRIX_GPU_GATE_BLOCKED" in serial and
            not awaiting_blocked_record and not allow_blocked_record
        ):
            raise RuntimeError("production guest rejected the gate or panicked before the expected marker:\n" + serial)
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited before {marker!r} (status {process.returncode})\n{serial}")
        time.sleep(0.05)
    raise TimeoutError(f"timed out waiting for {marker!r}; guest serial:\n{phase9g5b.read_text(serial_path)}")


def _stable_trace(path: Path, timeout: float = 5) -> str:
    deadline = time.monotonic() + timeout
    previous = None
    stable = 0
    while time.monotonic() < deadline:
        current = phase9g5b.read_text(path)
        if current and current == previous:
            stable += 1
            if stable >= 2:
                return current
        else:
            stable = 0
        previous = current
        time.sleep(0.05)
    if previous is None:
        raise TimeoutError(f"trace file remained unavailable: {path}")
    return previous


def _wait_for_owned_guest(process: subprocess.Popen[bytes], serial_path: Path,
                          timeout: float, *, allow_blocked_record: bool = False) -> str:
    serial = _wait_for_serial(process, serial_path, "Welcome to Seyrix", timeout,
                              allow_blocked_record=allow_blocked_record)
    if "Entering kernel idle loop." not in serial:
        serial = _wait_for_serial(process, serial_path, "$ ", timeout,
                                  allow_blocked_record=allow_blocked_record)
    return serial


def _write_run_result(bundle: Path, launch: dict[str, Any], qmp_initial: dict[str, Any] | None,
                      qmp_gate: dict[str, Any] | None, qmp_live: dict[str, Any] | None,
                      qmp_final: dict[str, Any] | None, prelaunch: str, gate_trace: str,
                      full_trace: str, trace_events: list[str], guest_serial: str,
                      proof: dict[str, Any] | None, expected_run_id: str,
                      run_error: str | None) -> int:
    write_json(bundle / "launch.json", launch)
    write_json(bundle / "qmp-initial.json", qmp_initial or {})
    write_json(bundle / "qmp-gate.json", qmp_gate or {})
    write_json(bundle / "qmp-live.json", qmp_live or {})
    write_json(bundle / "qmp-final.json", qmp_final or {})
    (bundle / "qemu-trace-prelaunch.log").write_text(prelaunch, encoding="utf-8")
    (bundle / "qemu-trace-gate.log").write_text(gate_trace, encoding="utf-8")
    (bundle / "qemu-trace.log").write_text(full_trace, encoding="utf-8")
    (bundle / "virtio-gpu-trace-events.txt").write_text("\n".join(trace_events) + "\n", encoding="ascii")
    (bundle / "guest-serial.log").write_text(guest_serial, encoding="utf-8")
    (bundle / "qemu.log").touch(exist_ok=True)
    write_json(bundle / "ownership-proof.json", proof or {"status": "NOT_ISSUED", "run_id": expected_run_id})
    qmp_snapshots = [
        ("initial", qmp_initial), ("gate", qmp_gate), ("live", qmp_live), ("final", qmp_final),
    ]
    if all(snapshot for _, snapshot in qmp_snapshots):
        write_json(bundle / "qmp-normalized.json", {
            label: phase9g5b.normalize_qmp_pci(snapshot["query-pci"])
            for label, snapshot in qmp_snapshots
        })
    else:
        write_json(bundle / "qmp-normalized.json", {})
    guest = parse_guest_observations(guest_serial)
    write_json(bundle / "guest-observations.json", guest)

    status = "REJECTED"
    verification: dict[str, Any]
    try:
        if run_error:
            raise VerificationError("QEMU run incomplete: " + run_error)
        if not all(snapshot for _, snapshot in qmp_snapshots):
            raise VerificationError("one or more same-run QMP snapshots are missing")
        if proof is None and launch.get("scenario") == "present-opt-in":
            raise VerificationError("ownership proof was not issued after a successful pre-permit verification")
        result = verify_observations(
            launch=launch,
            qmp_initial=qmp_initial or {},
            qmp_gate=qmp_gate or {},
            qmp_live=qmp_live or {},
            qmp_final=qmp_final or {},
            prelaunch_trace_text=prelaunch,
            gate_trace_text=gate_trace,
            full_trace_text=full_trace,
            trace_event_names=trace_events,
            guest=guest,
            build_marker=read_json(bundle / "build-marker.json"),
            kernel_map_text=(bundle / "kernel.map").read_text(encoding="utf-8", errors="replace"),
            proof=proof,
            expected_run_id=expected_run_id,
        )
        verification = result
        status = result["status"]
    except Exception as error:
        verification = {"schema": SCHEMA, "status": "REJECTED", "run_id": expected_run_id,
                        "reason": f"{type(error).__name__}: {error}"}
    write_json(bundle / "verification.json", verification)
    evidence_hashes = {name: sha256_file(bundle / name) for name in sorted(REQUIRED_EVIDENCE)}
    manifest = {
        "schema": SCHEMA,
        "run_id": expected_run_id,
        "status": status,
        "created_utc": launch["created_utc"],
        "completed_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z"),
        "evidence_files": evidence_hashes,
        "verification_sha256": sha256_file(bundle / "verification.json"),
        "qemu_binary_sha256": launch["qemu_binary"]["sha256"],
        "bios_sha256": launch["firmware"]["bios"]["sha256"],
        "vga_option_rom_sha256": launch["firmware"]["standard_vga_option_rom"]["sha256"],
        "production_iso_sha256": launch["production_iso"]["sha256"],
    }
    write_json(bundle / "manifest.json", manifest)
    reason = verification.get("reason", "production BIOS ownership workflow verified")
    print(f"{status}: {reason}")
    print(f"RUN_ID={expected_run_id}")
    print(f"BUNDLE={bundle.resolve()}")
    return 0 if status in {"PASS", "BLOCKED"} else 1


def run_case(args: argparse.Namespace, scenario: str) -> int:
    qemu = phase9g5b._require_file(Path(args.qemu), "pinned QEMU executable")
    iso = phase9g5b._require_file(Path(args.iso), "production Seyrix ISO")
    marker_src = phase9g5b._require_file(Path(args.build_marker), "production VirtIO-GPU build marker")
    map_src = phase9g5b._require_file(Path(args.kernel_map), "production kernel link map")
    share = Path(args.share).resolve(strict=True)
    bios = phase9g5b._require_file(share / "bios-256k.bin", "SeaBIOS image")
    vga_rom = phase9g5b._require_file(share / "vgabios-stdvga.bin", "Standard VGA option ROM")
    qemu_record = phase9g5b.file_record(qemu)
    if qemu_record["sha256"] != phase9g5b.PINNED_QEMU_SHA256:
        raise RuntimeError("QEMU binary hash is not the original pinned Phase 9G.5B.4 executable")
    version_text, version_record = phase9g5b.qemu_version(qemu)
    package_match = re.search(r"\(([^)]+)\)", version_text)
    version_record["package"] = package_match.group(1) if package_match else ""
    if version_record["version"] != phase9g5b.PINNED_QEMU_VERSION or \
       version_record["package"] != phase9g5b.PINNED_QEMU_PACKAGE:
        raise RuntimeError("QEMU version/package is not the exact independently validated pinned build")
    expected_firmware = phase9g5b.CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]
    bios_record, vga_record = phase9g5b.file_record(bios), phase9g5b.file_record(vga_rom)
    if bios_record["sha256"] != expected_firmware["bios_sha256"] or \
       vga_record["sha256"] != expected_firmware["standard_vga_option_rom_sha256"]:
        raise RuntimeError("BIOS or Standard VGA option ROM differs from the validated callback-attribution run")
    run_id = uuid.uuid4().hex
    output_root = Path(args.output_root).resolve()
    output_root.mkdir(parents=True, exist_ok=True)
    bundle = output_root / f"run-{scenario}-{run_id}"
    bundle.mkdir()
    shutil.copy2(marker_src, bundle / "build-marker.json")
    shutil.copy2(map_src, bundle / "kernel.map")
    trace_events = phase9g5b.qemu_trace_event_names(qemu)
    event_file = bundle / "virtio-gpu-trace-events.txt"
    event_file.write_text("\n".join(trace_events) + "\n", encoding="ascii")
    qmp_port = phase9g5b.reserve_port()
    serial_port = phase9g5b.reserve_port()
    gpu_present = scenario != "gpu-absent"
    opted_in = scenario == "present-opt-in"
    argv = [
        str(qemu), "-machine", phase9g5b.PINNED_MACHINE,
        "-accel", "tcg,thread=single", "-cpu", "qemu64", "-m", "512M", "-smp", "1",
        "-no-user-config", "-nodefaults", "-display", "none", "-monitor", "none",
        "-vga", "none", "-no-reboot", "-no-shutdown", "-S",
        "-chardev", f"socket,id=seyrix-serial,host=127.0.0.1,port={serial_port},server=on,wait=off",
        "-serial", "chardev:seyrix-serial",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off", "-L", str(share),
        "-bios", str(bios), "-cdrom", str(iso), "-boot", "order=d,strict=on",
        "-device", f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile={vga_rom}",
    ]
    if gpu_present:
        argv += ["-device", "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on"]
    if opted_in:
        argv += [
            "-fw_cfg", "name=opt/org.seyrix/virtio-gpu/enable,string=1",
            "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/run-id,string={run_id}",
            "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}",
        ]
    argv += ["-trace", f"events={event_file}", "-trace", f"file={bundle / 'qemu-trace.log'}"]
    launch = {
        "schema": SCHEMA,
        "run_id": run_id,
        "created_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z"),
        "scenario": scenario,
        "firmware_mode": "BIOS",
        "profile": PROFILE_ID,
        "qemu_binary": qemu_record,
        "qemu_version": version_record,
        "qemu_version_command_output": version_text,
        "machine": phase9g5b.PINNED_MACHINE,
        "acceleration": "tcg,thread=single",
        "automatic_devices_disabled": True,
        "passthrough": False,
        "host_gpu_acceleration": False,
        "firmware": {"bios": bios_record, "standard_vga_option_rom": vga_record},
        "production_iso": phase9g5b.file_record(iso),
        "build_marker": phase9g5b.file_record(marker_src),
        "kernel_map": phase9g5b.file_record(map_src),
        "callback_attribution_proof": phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
        "qmp_endpoint": {"host": "127.0.0.1", "port": qmp_port},
        "serial_endpoint": {"host": "127.0.0.1", "port": serial_port, "server": "qemu", "client": "verifier"},
        "qmp_capture_commands": ["query-version", "query-status", "query-pci", "x-query-virtio",
                                 "x-query-virtio-status", "x-query-virtio-queue-status"],
        "ownership_authorization": {
            "status": "BLOCKED_NO_AUTHENTICATED_GUEST_VERIFIER",
            "permit_sent": False,
            "guest_signature_verification": False,
            "normal_boot_release_sent": False,
            "channel": "QEMU loopback COM1 is capture-only until host evidence has been verified; its continue token only resumes normal boot and cannot authorize GPU configuration.",
        },
        "trace_events": trace_events,
        "trace_event_count": len(trace_events),
        "uefi_assessment": {"status": "BLOCKED", "boot_attempted": False,
                            "reason": "Phase 9G.5C is restricted to the validated BIOS profile; firmware and GOP provenance remain separate."},
        "argv": argv,
    }
    serial_path = bundle / "guest-serial.log"
    qemu_log_path = bundle / "qemu.log"
    qemu_log_path.write_bytes(b"")
    process: subprocess.Popen[bytes] | None = None
    qmp: phase9g5b.Qmp | None = None
    serial_socket: socket.socket | None = None
    reader: threading.Thread | None = None
    reader_errors: list[str] = []
    serial_close_requested = threading.Event()
    qmp_initial = qmp_gate = qmp_live = qmp_final = None
    prelaunch = gate_trace = full_trace = ""
    proof: dict[str, Any] | None = None
    run_error: str | None = None

    def serial_reader(stream):
        try:
            with serial_path.open("wb") as output:
                while True:
                    chunk = stream.recv(4096)
                    if not chunk:
                        break
                    output.write(chunk)
                    output.flush()
        except Exception as error:
            if not serial_close_requested.is_set():
                reader_errors.append(f"{type(error).__name__}: {error}")

    try:
        with qemu_log_path.open("ab") as qemu_log:
            process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                       stderr=qemu_log, bufsize=0)
            serial_deadline = time.monotonic() + 15
            serial_error = None
            while time.monotonic() < serial_deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before its serial socket connected (status {process.returncode})")
                try:
                    serial_socket = socket.create_connection(("127.0.0.1", serial_port), timeout=0.5)
                    serial_socket.settimeout(None)
                    break
                except OSError as error:
                    serial_error = error
                    time.sleep(0.05)
            if serial_socket is None:
                raise RuntimeError(f"QEMU serial socket did not accept the verifier: {serial_error}")
            reader = threading.Thread(target=serial_reader, args=(serial_socket,), daemon=True)
            reader.start()
            qmp = phase9g5b.Qmp(qmp_port, process)
            qmp_initial = _qmp_snapshot(qmp, run_id, gpu_present=gpu_present)
            launch["qmp_version"] = qmp_initial["query-version"]
            if qmp_initial["query-version"].get("package") != phase9g5b.PINNED_QEMU_PACKAGE:
                raise RuntimeError("same-run QMP version package does not match the pinned binary")
            prelaunch = _stable_trace(bundle / "qemu-trace.log")
            launch["pre_vcpu_evidence"] = {
                "run_id": run_id, "stage": "pre-vcpu-before-cont",
                "qmp_initial_sha256": sha256_bytes((json.dumps(qmp_initial, sort_keys=True, separators=(",", ":")) + "\n").encode()),
                "trace_sha256": sha256_bytes(prelaunch.encode("utf-8")),
            }
            qmp.command("cont")

            if opted_in:
                blocked_marker = (
                    f"SEYRIX_GPU_GATE_BLOCKED run_id={run_id} "
                    "reason=secure-host-attestation-unavailable"
                )
                # Wait for the complete, run-bound record. Matching only the
                # prefix can race the serial reader and parse an incomplete
                # marker before its reason field arrives.
                serial = _wait_for_serial(process, serial_path, blocked_marker, args.timeout)
                guest = parse_guest_observations(serial)
                qmp_gate = _qmp_snapshot(qmp, run_id, gpu_present=gpu_present)
                gate_trace = _stable_trace(bundle / "qemu-trace.log")
                proof = verify_prepermit_gate(
                    launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
                    prelaunch_trace_text=prelaunch, gate_trace_text=gate_trace,
                    guest=guest, expected_run_id=run_id)
                write_json(bundle / "ownership-proof.json", proof)
                ready = guest["ready"][0]
                nonce = ready["nonce"][2:]
                if serial_socket is None:
                    raise RuntimeError("QEMU serial socket is unavailable after evidence-only verification")
                release = f"SEYRIX_GPU_GATE_CONTINUE|1|{run_id}|{nonce}\r"
                serial_socket.sendall(release.encode("ascii"))
                launch["ownership_authorization"]["normal_boot_release_sent"] = True
                launch["ownership_authorization"]["normal_boot_release_written_utc"] = dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")
                serial = _wait_for_owned_guest(process, serial_path, args.timeout,
                                               allow_blocked_record=True)
            else:
                proof = {"status": "NOT_REQUESTED_DEFAULT_OFF", "run_id": run_id}
                serial = _wait_for_owned_guest(process, serial_path, args.timeout)
                qmp_gate = _qmp_snapshot(qmp, run_id, gpu_present=gpu_present)
                gate_trace = _stable_trace(bundle / "qemu-trace.log")
            qmp_live = _qmp_snapshot(qmp, run_id, gpu_present=gpu_present)
            stop_result = qmp.command("stop")
            qmp_final = _qmp_snapshot(qmp, run_id, gpu_present=gpu_present)
            qmp_final["stop-result"] = stop_result
            time.sleep(0.15)
            full_trace = phase9g5b.read_text(bundle / "qemu-trace.log")
            if not gate_trace:
                gate_trace = full_trace
            if not prelaunch:
                raise RuntimeError("same-run prelaunch trace was not captured")
            launch["pre_vcpu_evidence"]["trace_sha256"] = sha256_bytes(prelaunch.encode("utf-8"))
    except Exception as error:
        run_error = f"{type(error).__name__}: {error}"
    finally:
        if qmp is not None:
            if process is not None and process.poll() is None:
                try:
                    if qmp.command("query-status").get("running"):
                        qmp.command("stop")
                except Exception:
                    pass
            try:
                qmp.command("quit")
            except Exception:
                pass
            qmp.close()
        if serial_socket is not None:
            serial_close_requested.set()
            try:
                serial_socket.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                serial_socket.close()
            except OSError:
                pass
        if process is not None and process.poll() is None:
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=10)
        if reader is not None:
            reader.join(timeout=10)
        if reader_errors:
            run_error = run_error or "serial capture failed: " + reader_errors[0]
        full_trace = phase9g5b.read_text(bundle / "qemu-trace.log") or full_trace
        guest_serial = phase9g5b.read_text(serial_path)

    return _write_run_result(bundle, launch, qmp_initial, qmp_gate, qmp_live,
                             qmp_final, prelaunch, gate_trace, full_trace,
                             trace_events, guest_serial, proof, run_id, run_error)


def verify_bundle(bundle: Path, expected_run_id: str) -> dict[str, Any]:
    bundle = bundle.resolve(strict=True)
    manifest = read_json(bundle / "manifest.json")
    verification = read_json(bundle / "verification.json")
    if manifest.get("schema") != SCHEMA or manifest.get("run_id") != expected_run_id:
        raise VerificationError("bundle schema or run id is wrong")
    if manifest.get("status") not in {"PASS", "BLOCKED", "REJECTED"}:
        raise VerificationError("bundle does not contain a completed verdict")
    files = manifest.get("evidence_files")
    if not isinstance(files, dict) or set(files) != REQUIRED_EVIDENCE:
        raise VerificationError("bundle evidence file set is incomplete or ambiguous")
    expected_names = REQUIRED_EVIDENCE | {"manifest.json", "verification.json"}
    if {path.name for path in bundle.iterdir() if path.is_file()} != expected_names:
        raise VerificationError("bundle contains a missing or unaccounted file")
    for name, digest in files.items():
        if sha256_file(bundle / name) != digest:
            raise VerificationError(f"run-bound evidence hash mismatch: {name}")
    if sha256_file(bundle / "verification.json") != manifest.get("verification_sha256"):
        raise VerificationError("verification record hash mismatch")
    launch = read_json(bundle / "launch.json")
    if launch.get("run_id") != expected_run_id:
        raise VerificationError("launch record run id mismatch")
    guest = parse_guest_observations(phase9g5b.read_text(bundle / "guest-serial.log"))
    if guest != read_json(bundle / "guest-observations.json"):
        raise VerificationError("guest observation record differs from serial evidence")
    qmp_initial = read_json(bundle / "qmp-initial.json")
    qmp_gate = read_json(bundle / "qmp-gate.json")
    qmp_live = read_json(bundle / "qmp-live.json")
    qmp_final = read_json(bundle / "qmp-final.json")
    normalized_saved = read_json(bundle / "qmp-normalized.json")
    normalized_expected = {
        "initial": phase9g5b.normalize_qmp_pci(qmp_initial["query-pci"]),
        "gate": phase9g5b.normalize_qmp_pci(qmp_gate["query-pci"]),
        "live": phase9g5b.normalize_qmp_pci(qmp_live["query-pci"]),
        "final": phase9g5b.normalize_qmp_pci(qmp_final["query-pci"]),
    }
    if normalized_saved != normalized_expected:
        raise VerificationError("normalized QMP topology differs from the raw same-run snapshots")
    prelaunch = phase9g5b.read_text(bundle / "qemu-trace-prelaunch.log")
    gate_trace = phase9g5b.read_text(bundle / "qemu-trace-gate.log")
    full_trace = phase9g5b.read_text(bundle / "qemu-trace.log")
    events = [line for line in phase9g5b.read_text(bundle / "virtio-gpu-trace-events.txt").splitlines() if line]
    proof = read_json(bundle / "ownership-proof.json")
    if manifest.get("qemu_binary_sha256") != launch.get("qemu_binary", {}).get("sha256") or \
       manifest.get("bios_sha256") != launch.get("firmware", {}).get("bios", {}).get("sha256") or \
       manifest.get("vga_option_rom_sha256") != launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256") or \
       manifest.get("production_iso_sha256") != launch.get("production_iso", {}).get("sha256"):
        raise VerificationError("manifest binary or firmware hashes disagree with launch evidence")
    if launch.get("pre_vcpu_evidence", {}).get("trace_sha256") != sha256_bytes(prelaunch.encode("utf-8")):
        raise VerificationError("pre-vCPU trace hash is not tied to the captured trace prefix")
    result = verify_observations(
        launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
        qmp_live=qmp_live, qmp_final=qmp_final,
        prelaunch_trace_text=prelaunch, gate_trace_text=gate_trace,
        full_trace_text=full_trace, trace_event_names=events, guest=guest,
        build_marker=read_json(bundle / "build-marker.json"),
        kernel_map_text=(bundle / "kernel.map").read_text(encoding="utf-8", errors="replace"),
        proof=proof, expected_run_id=expected_run_id)
    if verification != result or manifest.get("status") != result.get("status"):
        raise VerificationError("saved verification differs from independent evidence recomputation")
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    run = subparsers.add_parser("run", help="run the three production BIOS ownership profiles")
    run.add_argument("--qemu", required=True)
    run.add_argument("--share", required=True)
    run.add_argument("--iso", required=True)
    run.add_argument("--build-marker", required=True)
    run.add_argument("--kernel-map", required=True)
    run.add_argument("--output-root", required=True)
    run.add_argument("--timeout", type=float, default=180)
    run.add_argument("--scenario", choices=("all", "gpu-absent", "present-disabled", "present-opt-in"), default="all")
    verify = subparsers.add_parser("verify", help="independently recompute one run bundle")
    verify.add_argument("--bundle", required=True)
    verify.add_argument("--expected-run-id", required=True)
    args = parser.parse_args()
    try:
        if args.command == "verify":
            result = verify_bundle(Path(args.bundle), args.expected_run_id)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
        scenarios = ["gpu-absent", "present-disabled", "present-opt-in"] if args.scenario == "all" else [args.scenario]
        failures = 0
        for scenario in scenarios:
            print(f"Running production BIOS QEMU case: {scenario}")
            result = run_case(args, scenario)
            failures += result != 0
            if result == 0:
                latest = sorted(Path(args.output_root).glob(f"run-{scenario}-*"), key=lambda item: item.stat().st_mtime)[-1]
                manifest = read_json(latest / "manifest.json")
                verified = verify_bundle(latest, manifest["run_id"])
                print(f"INDEPENDENT_VERIFY=PASS BUNDLE={latest.resolve()}")
                print(f"SCENARIO={scenario} STATUS={verified['status']}")
        return 1 if failures else 0
    except Exception as error:
        print(f"FAIL: {type(error).__name__}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
