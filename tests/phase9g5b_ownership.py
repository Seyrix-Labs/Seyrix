#!/usr/bin/env python3
"""Run-bound, read-only Phase 9G.5B framebuffer ownership evidence."""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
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


SCHEMA = 3
MAX_AGE = dt.timedelta(hours=24)
RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
PINNED_QEMU_SHA256 = "b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7"
PINNED_QEMU_VERSION = "11.0.50"
PINNED_QEMU_PACKAGE = "v11.0.0-12631-g54e84cdc7a"
PINNED_MACHINE = "pc-q35-9.2"
PRELAUNCH_TRACE_LINES = 2
CALLBACK_ATTRIBUTION_PROOF = {
    "schema": 1,
    "correlation": "ordered callback ordinals plus unique same-run event anchors",
    "shared_inputs": {
        "diagnostic_iso_sha256": "0a25e78827ad37679b95ef5452d9a4362f0026ae346572cd01fce82b778716a8",
        "bios_sha256": "ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650",
        "standard_vga_option_rom_sha256": "e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472",
    },
    "original_binary_run": {
        "run_id": "eecbd902ab9843048769efa2e7ee9c52",
        "qemu_sha256": PINNED_QEMU_SHA256,
        "qemu_package": PINNED_QEMU_PACKAGE,
        "trace_sha256": "20867255f6d74f468d2807dde52fab297640074a83864b02a75d5707e311ef90",
    },
    "independent_attribution_run": {
        "run_id": "dd79744fe19443de95f5be91cb87885a",
        "source_commit": "54e84cdc7af22e1b6f3f309fea25404fac17beec",
        "source_patch_sha256": "49d8b5478cc1cdaa570c37d1f29909510fdf1a04493592507b25b6fef6e1167a",
        "instrumented_qemu_sha256": "2a2ddd6a9976811137e42e8c395061cce2fd6aa0d56839a6a180803eca376b36",
        "trace_sha256": "8f7f83be4cdc865a217750eb7dae0229c159d06c52c5da75594aac8a8e748105",
    },
    "device": {
        "qdev_id": "seyrix-virtio-gpu",
        "trace_name": "virtio-gpu-pci",
        "bdf": "0000:00:03.0",
        "qmp_path": "/machine/peripheral/seyrix-virtio-gpu/virtio-backend",
        "features_zero": True,
        "status_zero": True,
        "queue_count": 2,
        "queue_rings_zero": True,
        "queues_inuse_zero": True,
        "started": False,
        "vhost_started": False,
    },
    "status_callbacks": [
        {
            "ordinal": 1, "source": "virtio-pci-qdev-reset", "stage": "pre-vcpu-before-cont",
            "cpu": -1, "runstate": 6, "status_before": 0, "status_after": 0,
            "pci_command": 0, "bus_master": False, "disabled": False,
        },
        {
            "ordinal": 2, "source": "virtio-vmstate-change-stopped", "stage": "qmp-cont-to-running-before-vcpu",
            "cpu": -1, "runstate": 9, "running": True, "backend_run": False,
            "status_before": 0, "status_after": 0, "pci_command": 0,
            "bus_master": False, "disabled": False,
        },
        {
            "ordinal": 3, "source": "virtio-pci-command-master-clear-driver-ok", "stage": "firmware-pci-command-write",
            "cpu": 0, "runstate": 9, "command_before": 0x0000, "command_after": 0x0103,
            "status_before": 0, "status_after": 0, "bus_master": False, "disabled": True,
        },
        {
            "ordinal": 4, "source": "virtio-vmstate-change-stopped", "stage": "diagnostic-qmp-stop-after-guest-completion",
            "cpu": -1, "runstate": 4, "running": False, "backend_run": False,
            "status_before": 0, "status_after": 0, "pci_command": 0x0103,
            "bus_master": False, "disabled": True,
        },
    ],
}
REQUIRED_EVIDENCE = {
    "launch.json",
    "qmp-initial.json",
    "qmp-live.json",
    "qmp-final.json",
    "qmp-normalized.json",
    "guest-serial.log",
    "guest-observations.json",
    "qemu.log",
    "qemu-trace.log",
    "qemu-trace-diagnostic.log",
    "qemu-trace-prelaunch.log",
    "virtio-gpu-trace-events.txt",
    "build-marker.json",
    "kernel.map",
}
REQUIRED_TRACE_EVENTS = {
    "memory_region_ops_write",
    "pci_cfg_read",
    "pci_cfg_write",
    "pci_update_mappings_add",
    "pci_update_mappings_del",
    "virtio_pci_notify",
    "virtio_pci_notify_write",
    "virtio_queue_notify",
    "virtio_set_status",
}
FORBIDDEN_MAP_SYMBOLS = (
    "virtio_gpu_test_boot",
    "virtio_gpu_init",
    "virtio_block_init",
    "dma_alloc",
    "dma_allocate",
    "nvme_init",
    "ahci_init",
    "display_init",
    "framebuffer_map",
    "framebuffer_owned",
    "pci_probe_bar_size",
    "pci_probe_mmio_bar_size",
)


class VerificationError(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_bytes((json.dumps(value, indent=2, sort_keys=True) + "\n").encode("utf-8"))


def utc_now() -> dt.datetime:
    return dt.datetime.now(dt.timezone.utc)


def timestamp(value: dt.datetime | None = None) -> str:
    return (value or utc_now()).isoformat(timespec="seconds").replace("+00:00", "Z")


def parse_timestamp(value: str) -> dt.datetime:
    parsed = dt.datetime.fromisoformat(value.replace("Z", "+00:00"))
    if parsed.tzinfo is None:
        raise VerificationError("timestamp lacks a timezone")
    return parsed.astimezone(dt.timezone.utc)


def int_value(value: Any, field: str) -> int:
    if isinstance(value, bool):
        return int(value)
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        try:
            return int(value, 0)
        except ValueError as error:
            raise VerificationError(f"invalid integer for {field}: {value!r}") from error
    raise VerificationError(f"missing or invalid integer for {field}")


def bdf(segment: int, bus: int, slot: int, function: int) -> str:
    return f"{segment:04x}:{bus:02x}:{slot:02x}.{function:x}"


def normalize_qmp_pci(raw: Any) -> dict[str, Any]:
    if not isinstance(raw, list):
        raise VerificationError("QMP query-pci result is not a bus list")
    devices: list[dict[str, Any]] = []

    def visit_bus(bus_info: dict[str, Any], bridge_path: list[str]) -> None:
        bus_number = int_value(bus_info.get("bus", bus_info.get("number")), "QMP bus number")
        for device in bus_info.get("devices", []):
            if not isinstance(device, dict):
                raise VerificationError("QMP contains a malformed PCI device")
            slot = int_value(device.get("slot"), "QMP device slot")
            function = int_value(device.get("function", 0), "QMP device function")
            address = bdf(0, bus_number, slot, function)
            identity = device.get("id") or {}
            class_info = device.get("class_info") or {}
            raw_class = class_info.get("class", device.get("class"))
            qclass = int_value(raw_class, "QMP PCI class") if raw_class is not None else -1
            class_base = qclass if 0 <= qclass <= 0xFF else (qclass >> 8 if qclass >= 0 else -1)
            regions: list[dict[str, Any]] = []
            for region in device.get("regions", []) or []:
                if not isinstance(region, dict):
                    raise VerificationError(f"QMP {address} has a malformed resource region")
                bar_index = int_value(region.get("bar"), f"QMP {address} region BAR")
                size = int_value(region.get("size"), f"QMP {address} BAR{bar_index} size")
                region_address = int_value(region.get("address", 0), f"QMP {address} BAR{bar_index} base")
                kind = str(region.get("type", "")).lower()
                if kind not in {"memory", "io"}:
                    raise VerificationError(f"QMP {address} BAR{bar_index} has unknown resource type {kind!r}")
                regions.append(
                    {
                        "bar": bar_index,
                        "type": kind,
                        "address": region_address,
                        "size": size,
                        "prefetch": bool(region.get("prefetch", False)),
                        "mem_type_64": bool(region.get("mem_type_64", False)),
                    }
                )
            devices.append(
                {
                    "bdf": address,
                    "segment": 0,
                    "bus": bus_number,
                    "slot": slot,
                    "function": function,
                    "vendor": int_value(identity.get("vendor"), f"QMP {address} vendor"),
                    "device": int_value(identity.get("device"), f"QMP {address} device"),
                    "class": qclass,
                    "class_base": class_base,
                    "class_description": str(class_info.get("desc", "")),
                    "qdev_id": str(device.get("qdev_id", "")),
                    "bridge_path": list(bridge_path),
                    "regions": sorted(regions, key=lambda item: (item["bar"], item["type"])),
                }
            )
            bridge = device.get("pci_bridge")
            nested_bus = bridge.get("bus") if isinstance(bridge, dict) else None
            if isinstance(nested_bus, dict):
                visit_bus(nested_bus, bridge_path + [address])

    for root_bus in raw:
        if not isinstance(root_bus, dict):
            raise VerificationError("QMP contains a malformed root bus")
        visit_bus(root_bus, [])
    return {"devices": sorted(devices, key=lambda item: item["bdf"])}


def _parse_fields(line: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    for item in line.split()[1:]:
        if "=" in item:
            key, value = item.split("=", 1)
            fields[key] = value
    return fields


def _number(fields: dict[str, str], key: str) -> int:
    if key not in fields:
        raise VerificationError(f"guest observation is missing {key}")
    try:
        return int(fields[key], 0)
    except ValueError as error:
        raise VerificationError(f"invalid guest {key}: {fields[key]!r}") from error


def parse_guest_serial(serial: str) -> dict[str, Any]:
    begins: list[dict[str, str]] = []
    framebuffers: list[dict[str, str]] = []
    pci_records: list[dict[str, str]] = []
    bar_records: list[dict[str, str]] = []
    ends: list[dict[str, str]] = []
    failures: list[str] = []
    for line in serial.splitlines():
        if "SEYRIX_OWNERSHIP_FAIL" in line:
            failures.append(line)
        if "SEYRIX_OWNERSHIP_BEGIN" in line:
            begins.append(_parse_fields(line))
        elif "SEYRIX_OWNERSHIP_FB" in line:
            framebuffers.append(_parse_fields(line))
        elif "SEYRIX_OWNERSHIP_PCI" in line:
            pci_records.append(_parse_fields(line))
        elif "SEYRIX_OWNERSHIP_BAR" in line:
            bar_records.append(_parse_fields(line))
        elif "SEYRIX_OWNERSHIP_END" in line:
            ends.append(_parse_fields(line))
    if failures:
        raise VerificationError("guest reported diagnostic failure: " + "; ".join(failures))
    if len(begins) != 1 or len(framebuffers) != 1 or len(ends) != 1:
        raise VerificationError("guest serial must contain exactly one BEGIN, FB, and END record")
    begin, fb, end = begins[0], framebuffers[0], ends[0]
    run_ids = [begin.get("run_id"), fb.get("run_id"), end.get("run_id")]
    if any(not value for value in run_ids) or len(set(run_ids)) != 1:
        raise VerificationError("guest records do not share one run id")
    devices: list[dict[str, Any]] = []
    for record in pci_records:
        record_bdf = record.get("bdf")
        if not record_bdf:
            raise VerificationError("guest PCI identity record lacks a BDF")
        devices.append(
            {
                "bdf": record_bdf,
                "vendor": _number(record, "vendor"),
                "device": _number(record, "device"),
                "class": _number(record, "class"),
                "subclass": _number(record, "subclass"),
                "prog_if": _number(record, "prog_if"),
                "header_type": _number(record, "header_type"),
                "bar_count": _number(record, "bar_count"),
            }
        )
    bars: list[dict[str, Any]] = []
    for record in bar_records:
        if not record.get("bdf"):
            raise VerificationError("guest BAR record lacks a BDF")
        bars.append(
            {
                "bdf": record["bdf"],
                "index": _number(record, "index"),
                "base": _number(record, "base"),
                "assigned": bool(_number(record, "assigned")),
                "io": bool(_number(record, "io")),
                "wide": bool(_number(record, "wide")),
                "prefetchable": bool(_number(record, "prefetchable")),
                "upper_half": bool(_number(record, "upper_half")),
                "size_known": bool(_number(record, "size_known")),
                "size": _number(record, "size"),
            }
        )
    return {
        "run_id": run_ids[0],
        "firmware": begin.get("firmware", ""),
        "framebuffer": {
            "physical": _number(fb, "physical"),
            "bytes": _number(fb, "bytes"),
            "width": _number(fb, "width"),
            "height": _number(fb, "height"),
            "pitch": _number(fb, "pitch"),
            "bpp": _number(fb, "bpp"),
            "selected_index": _number(fb, "selected_index"),
            "framebuffer_count": _number(fb, "framebuffer_count"),
        },
        "devices": sorted(devices, key=lambda item: item["bdf"]),
        "bars": sorted(bars, key=lambda item: (item["bdf"], item["index"])),
        "end": {
            "guest_device_count": _number(end, "guest_device_count"),
            "pci_config_write_attempts": _number(end, "pci_config_write_attempts"),
            "active_bar_probe_attempts": _number(end, "active_bar_probe_attempts"),
            "result": end.get("result", ""),
        },
    }


def _identity(device: dict[str, Any]) -> tuple[Any, ...]:
    return (
        device["bdf"],
        device["vendor"],
        device["device"],
        device["class_base"],
        device["qdev_id"],
        tuple(device["bridge_path"]),
    )


def _assert(condition: bool, message: str, errors: list[str]) -> None:
    if not condition:
        errors.append(message)


def _virtio_gpu_path(snapshot: dict[str, Any], label: str, errors: list[str]) -> str | None:
    devices = snapshot.get("query-virtio")
    if not isinstance(devices, list):
        errors.append(f"{label} QMP snapshot is missing x-query-virtio evidence")
        return None
    if len(devices) != 1:
        errors.append(f"{label} QMP snapshot contains unexpected VirtIO devices")
        return None
    matches = [device for device in devices if isinstance(device, dict) and device.get("name") == "virtio-gpu"]
    if len(matches) != 1 or matches[0].get("path") != "/machine/peripheral/seyrix-virtio-gpu/virtio-backend":
        errors.append(f"{label} QMP snapshot does not identify exactly the pinned VirtIO-GPU")
        return None
    return str(matches[0]["path"])


def _check_virtio_state(snapshot: dict[str, Any], label: str, errors: list[str]) -> None:
    path = _virtio_gpu_path(snapshot, label, errors)
    status = snapshot.get("query-virtio-status")
    if not isinstance(status, dict):
        errors.append(f"{label} QMP snapshot is missing x-query-virtio-status evidence")
        return
    features = status.get("guest-features")
    _assert(isinstance(features, dict), f"{label} QMP guest features are missing", errors)
    if isinstance(features, dict):
        _assert(features.get("dev-features") == [] and features.get("transports") == [],
                f"{label} QMP guest features are non-empty", errors)
    device_status = status.get("status")
    _assert(isinstance(device_status, dict) and device_status.get("statuses") == [],
            f"{label} QMP VirtIO device status is non-empty or missing", errors)
    _assert(status.get("started") is False and status.get("vhost-started") is False,
            f"{label} QMP reports an active VirtIO device or vhost backend", errors)
    queue_responses = snapshot.get("query-virtio-queues")
    expected_count = status.get("num-vqs")
    _assert(isinstance(expected_count, int) and expected_count == 2,
            f"{label} QMP VirtIO-GPU queue count differs from the pinned profile", errors)
    _assert(isinstance(queue_responses, list) and len(queue_responses) == expected_count,
            f"{label} QMP queue status evidence is incomplete", errors)
    if not isinstance(queue_responses, list):
        return
    if path is None:
        return
    for index, response in enumerate(queue_responses):
        queue = response.get("return", response) if isinstance(response, dict) else None
        _assert(isinstance(queue, dict), f"{label} QMP queue {index} response is malformed", errors)
        if not isinstance(queue, dict):
            continue
        _assert(queue.get("queue-index") == index, f"{label} QMP queue index {index} is inconsistent", errors)
        for field in ("vring-desc", "vring-avail", "vring-used"):
            _assert(queue.get(field) == 0, f"{label} QMP queue {index} has configured {field}", errors)
        _assert(queue.get("inuse") == 0, f"{label} QMP queue {index} has in-flight elements", errors)


def _attribute_status_callbacks(
    *,
    prelaunch_lines: list[str],
    diagnostic_lines: list[str],
    full_lines: list[str],
    virtio_devices: list[dict[str, Any]],
    qmp_final: dict[str, Any],
    guest: dict[str, Any],
    errors: list[str],
) -> list[dict[str, Any]]:
    callback_pattern = re.compile(r"^virtio_set_status vdev (\S+) val (\d+)$")
    callbacks: list[tuple[int, re.Match[str]]] = []
    for line_number, line in enumerate(full_lines, start=1):
        if line.startswith("virtio_set_status"):
            match = callback_pattern.fullmatch(line)
            if match is None:
                errors.append(f"malformed generic VirtIO status callback at trace line {line_number}")
            else:
                callbacks.append((line_number, match))

    expected_count = len(CALLBACK_ATTRIBUTION_PROOF["status_callbacks"])
    _assert(len(callbacks) == expected_count,
            f"generic VirtIO status callback count is {len(callbacks)}, expected exactly {expected_count}", errors)
    _assert(all(int(match.group(2)) == 0 for _, match in callbacks),
            "a generic VirtIO status callback changed status from the attributed zero state", errors)
    _assert(len({match.group(1) for _, match in callbacks}) == 1,
            "generic VirtIO status callbacks do not belong to one stable device instance", errors)
    _assert(full_lines[:len(prelaunch_lines)] == prelaunch_lines,
            "same-run full trace does not begin with the captured pre-vCPU trace", errors)
    _assert(full_lines[:len(diagnostic_lines)] == diagnostic_lines,
            "full QEMU trace does not preserve the diagnostic trace as its prefix", errors)

    if len(callbacks) != expected_count:
        return []

    callback_lines = [line_number - 1 for line_number, _ in callbacks]
    prelaunch_status = [i for i, line in enumerate(prelaunch_lines) if line.startswith("virtio_set_status ")]
    _assert(len(prelaunch_status) == 1 and callback_lines[0] == prelaunch_status[0],
            "the only pre-vCPU status callback is not the attributed initialization reset", errors)
    _assert(callback_lines[1] == len(prelaunch_lines),
            "the startup no-op callback is not immediately after the captured prelaunch signature", errors)
    if len(diagnostic_lines) > 0:
        _assert(diagnostic_lines[-1] == full_lines[callback_lines[3]],
                "the final no-op callback is not present at the post-stop diagnostic trace boundary", errors)
    _assert(callback_lines[3] == len(full_lines) - 1,
            "an unexplained trace event follows the diagnostic QMP-stop callback", errors)
    _assert(qmp_final.get("stop-result") == {},
            "the final callback is not bound to the runner's successful QMP stop command", errors)
    _assert(guest.get("end", {}).get("result") == "OK",
            "the QMP-stop callback is not after a successful guest completion marker", errors)

    command_access_pattern = re.compile(
        r"^pci_cfg_(read|write) virtio-gpu-pci 00:03\.0 @0x4 (?:->|<-) 0x([0-9a-fA-F]+)$"
    )
    command_accesses: list[tuple[int, str, int]] = []
    for index, line in enumerate(full_lines):
        if re.match(r"^pci_cfg_(?:read|write) virtio-gpu-pci 00:03\.0 @0x4(?:\s|$)", line):
            match = command_access_pattern.fullmatch(line)
            if match is None:
                errors.append("malformed VirtIO-GPU PCI Command-register trace: " + line)
                continue
            operation, value = match.groups()
            command_accesses.append((index, operation, int(value, 16)))

    command_writes = [entry for entry in command_accesses if entry[1] == "write"]
    _assert(len(command_writes) == 1,
            "the attributed callback requires exactly one VirtIO-GPU PCI Command-register write", errors)
    command_write_index: int | None = None
    if len(command_writes) == 1:
        command_write_index, _, command_value = command_writes[0]
        _assert(command_value == 0x0103,
                "the attributed PCI Command write is not exactly 0x0103 with Bus Master Enable clear", errors)
        _assert(command_value & 0x4 == 0,
                "the attributed PCI Command write unexpectedly enables Bus Master", errors)
        prior_reads = [entry for entry in command_accesses if entry[1] == "read" and entry[0] < command_write_index]
        _assert(bool(prior_reads) and prior_reads[-1][2] == 0,
                "the attributed PCI Command write was not preceded by the expected 0x0000 state", errors)
        later_reads = [
            entry for entry in command_accesses
            if entry[1] == "read" and command_write_index < entry[0] < callback_lines[3]
        ]
        _assert(bool(later_reads) and later_reads[-1][2] & 0xFFFF == 0x0103,
                "the final no-op callback is not preceded by the expected PCI Command state 0x0103", errors)
        _assert(bool(later_reads) and later_reads[-1][2] & 0x4 == 0,
                "Bus Master Enable is not clear at the final no-op callback", errors)
        first_after_start = [entry for entry in command_accesses if entry[0] > callback_lines[1]]
        _assert(bool(first_after_start) and first_after_start[0][1:] == ("read", 0),
                "the startup callback is not followed by the expected unassigned PCI Command state", errors)

    expected_mapping_lines: list[str] = []
    for device in virtio_devices:
        for region in sorted(device["regions"], key=lambda item: item["bar"]):
            if region["type"] == "memory" and region["address"] > 0 and region["size"] > 0:
                expected_mapping_lines.append(
                    f"pci_update_mappings_add virtio-gpu-pci 00:03.0 {region['bar']},"
                    f"0x{region['address']:x}+0x{region['size']:x}"
                )
    if command_write_index is not None:
        callback_slice = full_lines[command_write_index:callback_lines[2] + 1]
        expected_slice = [full_lines[command_write_index], *expected_mapping_lines, full_lines[callback_lines[2]]]
        _assert(callback_slice == expected_slice,
                "the command-clear callback does not follow the exact assigned VirtIO-GPU BAR mappings", errors)
        _assert(command_write_index < callback_lines[2] < callback_lines[3],
                "attributed PCI Command callback ordering is invalid", errors)

    return [
        {
            "ordinal": proof["ordinal"],
            "source": proof["source"],
            "stage": proof["stage"],
            "trace_line": callbacks[index][0],
            "status": 0,
        }
        for index, proof in enumerate(CALLBACK_ATTRIBUTION_PROOF["status_callbacks"])
    ]


def _check_trace_invariants(
    *,
    prelaunch_trace_text: str,
    trace_text: str,
    full_trace_text: str,
    trace_event_names: list[str],
    virtio_devices: list[dict[str, Any]],
    standard_device: dict[str, Any] | None,
    live_devices: list[dict[str, Any]],
    qmp_final: dict[str, Any],
    guest: dict[str, Any],
    errors: list[str],
) -> tuple[int, int, list[dict[str, Any]]]:
    required_events = REQUIRED_TRACE_EVENTS | {"virtio_gpu_features"}
    available = set(trace_event_names)
    _assert(required_events <= available, "QEMU trace event coverage is incomplete", errors)
    gpu_events = {event for event in available if event.startswith("virtio_gpu_")}
    _assert("virtio_gpu_features" in gpu_events and bool(gpu_events),
            "QEMU VirtIO-GPU trace coverage is missing", errors)

    prelaunch_lines = prelaunch_trace_text.splitlines()
    _assert(len(prelaunch_lines) >= PRELAUNCH_TRACE_LINES,
            "pre-vCPU trace evidence does not contain the exact pinned initialization signature", errors)
    if len(prelaunch_lines) >= PRELAUNCH_TRACE_LINES:
        virtio_signature = prelaunch_lines[-PRELAUNCH_TRACE_LINES:]
        _assert(bool(re.fullmatch(r"virtio_set_status vdev [0-9a-fA-F]+ val 0", virtio_signature[0]))
                and virtio_signature[1] == "virtio_gpu_features virgl 0",
                "pre-vCPU trace does not match the independently captured QEMU reset signature", errors)
        auxiliary = prelaunch_lines[:-PRELAUNCH_TRACE_LINES]
        _assert(len(auxiliary) <= 1 and all(re.fullmatch(
            r"memory_region_ops_write cpu -1 mr [0-9a-fA-F]+ addr 0xfee00000 value 0x0 size 4 name 'apic-msi'",
            line,
        ) for line in auxiliary),
            "pre-vCPU trace contains an unaccounted initialization event", errors)
    full_lines = full_trace_text.splitlines()
    diagnostic_lines = trace_text.splitlines()
    callback_records = _attribute_status_callbacks(
        prelaunch_lines=prelaunch_lines,
        diagnostic_lines=diagnostic_lines,
        full_lines=full_lines,
        virtio_devices=virtio_devices,
        qmp_final=qmp_final,
        guest=guest,
        errors=errors,
    )
    postrelease_lines = full_lines[len(prelaunch_lines):]
    for line in postrelease_lines:
        if "virtio_gpu_" in line:
            errors.append("post-release VirtIO-GPU trace activity is forbidden: " + line)
        if re.search(r"(?:^|\s)(?:virtio_queue_notify|virtio_pci_notify(?:_write(?:_pio)?)?)\s", line):
            errors.append("post-release VirtIO queue notification is forbidden: " + line)

    gpu_ranges: list[tuple[int, int, str]] = []
    for device in virtio_devices:
        for region in device["regions"]:
            base, size = region["address"], region["size"]
            if base > 0 and size > 0:
                gpu_ranges.append((base, base + size, f"BAR{region['bar']}"))
    for line in full_lines:
        if "memory_region_ops_write" not in line:
            continue
        match = re.search(r"\baddr 0x([0-9a-fA-F]+)\b", line)
        if not match:
            errors.append("QEMU MMIO-write trace line is malformed: " + line)
            continue
        address = int(match.group(1), 16)
        for start, end, label in gpu_ranges:
            if start <= address < end:
                errors.append(f"VirtIO-GPU {label} MMIO write observed: {line}")

    mapping_pattern = re.compile(
        r"^pci_update_mappings_(add|del) \S+ ([0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-7]) "
        r"(\d+),0x([0-9a-fA-F]+)\+0x([0-9a-fA-F]+)$"
    )
    mapping_adds: dict[tuple[str, int], list[tuple[int, int]]] = {}
    mapping_deletes: set[tuple[str, int]] = set()
    for line in full_lines:
        if "pci_update_mappings_" not in line:
            continue
        match = mapping_pattern.fullmatch(line)
        if not match:
            errors.append("QEMU PCI mapping trace line is malformed: " + line)
            continue
        action, address, index_text, base_text, size_text = match.groups()
        key = (f"0000:{address.lower()}", int(index_text))
        extent = (int(base_text, 16), int(size_text, 16))
        if action == "add":
            mapping_adds.setdefault(key, []).append(extent)
        else:
            mapping_deletes.add(key)
    if standard_device is not None:
        vga_regions = [region for region in standard_device["regions"] if region["bar"] == 0]
        _assert(len(vga_regions) == 1, "QMP Standard VGA BAR0 mapping evidence is missing", errors)
        if len(vga_regions) == 1:
            vga_region = vga_regions[0]
            vga_key = (standard_device["bdf"], 0)
            vga_adds = mapping_adds.get(vga_key, [])
            _assert(vga_adds == [(vga_region["address"], vga_region["size"])],
                    "Standard VGA BAR0 mapping moved or disagrees with live QMP", errors)
            _assert(vga_key not in mapping_deletes, "Standard VGA BAR0 mapping was removed during the diagnostic", errors)
            vga_start, vga_end = vga_region["address"], vga_region["address"] + vga_region["size"]
            for device in virtio_devices:
                for region in device["regions"]:
                    if region["type"] != "memory" or region["address"] <= 0 or region["size"] <= 0:
                        continue
                    key = (device["bdf"], region["bar"])
                    expected = (region["address"], region["size"])
                    _assert(mapping_adds.get(key, []) == [expected],
                            f"VirtIO-GPU BAR{region['bar']} mapping is missing, changed, or repeated", errors)
                    _assert(key not in mapping_deletes,
                            f"VirtIO-GPU BAR{region['bar']} mapping was removed during the diagnostic", errors)
                    _assert(not (vga_start < expected[0] + expected[1] and expected[0] < vga_end),
                            f"VirtIO-GPU BAR{region['bar']} mapping overlaps Standard VGA BAR0", errors)

    config_reads = 0
    firmware_config_writes = 0
    command_register = re.compile(
        r"^pci_cfg_(read|write) virtio-gpu-pci 00:03\.0 @0x4 (?:->|<-) 0x([0-9a-fA-F]+)$"
    )
    for line in full_lines:
        if line.startswith("pci_cfg_write "):
            firmware_config_writes += 1
            gpu_config = re.fullmatch(
                r"pci_cfg_write virtio-gpu-pci 00:03\.0 @0x([0-9a-fA-F]+) <- 0x([0-9a-fA-F]+)", line
            )
            if gpu_config:
                offset, value = int(gpu_config.group(1), 16), int(gpu_config.group(2), 16)
                if offset not in {0x04, 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x30, 0x3C}:
                    errors.append("Unaccounted VirtIO-GPU PCI configuration write: " + line)
                if offset in {0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x30} and value not in {0, 0xFFFFFFFF}:
                    if offset == 0x30 and value == 0xFFFFF800:
                        continue
                    matching = [
                        region for device in virtio_devices for region in device["regions"]
                        if region["bar"] == (offset - 0x10) // 4 and region["address"] > 0
                    ]
                    flags = [
                        (0x1 if region["type"] == "io" else 0)
                        | (0x4 if region["mem_type_64"] else 0)
                        | (0x8 if region["prefetch"] else 0)
                        for region in matching
                    ]
                    if not any((region["address"] & 0xFFFFFFFF) == value or flag == value
                               for region, flag in zip(matching, flags)):
                        errors.append("VirtIO-GPU firmware resource write disagrees with QMP BAR assignments: " + line)
        match = command_register.fullmatch(line)
        if not match:
            continue
        if match.group(1) == "read":
            config_reads += 1
        if int(match.group(2), 16) & 0x4:
            errors.append("VirtIO-GPU PCI Bus Master Enable was observed in a config read/write: " + line)
    _assert(config_reads > 0, "QEMU trace lacks a VirtIO-GPU PCI Command-register read for Bus Master evidence", errors)
    return firmware_config_writes, config_reads, callback_records


def _check_qmp_resources(devices: list[dict[str, Any]], errors: list[str]) -> None:
    seen_bdfs: set[str] = set()
    seen_qdevs: set[str] = set()
    assigned: list[tuple[str, int, int, str, int]] = []
    for device in devices:
        address = device["bdf"]
        _assert(address not in seen_bdfs, f"duplicate QMP PCI BDF {address}", errors)
        seen_bdfs.add(address)
        qdev = device["qdev_id"]
        if qdev:
            _assert(qdev not in seen_qdevs, f"duplicate QMP qdev id {qdev}", errors)
            seen_qdevs.add(qdev)
        seen_regions: set[int] = set()
        for region in device["regions"]:
            index, size, base = region["bar"], region["size"], region["address"]
            _assert(index not in seen_regions, f"duplicate QMP BAR index {address} BAR{index}", errors)
            seen_regions.add(index)
            _assert(size > 0, f"missing or invalid QMP resource size for {address} BAR{index}", errors)
            _assert(base >= -1, f"negative QMP resource base for {address} BAR{index}", errors)
            if size > 0 and base > 0:
                _assert(base <= (1 << 64) - size, f"QMP resource range overflows for {address} BAR{index}", errors)
                assigned.append((address, index, base, region["type"], size))
    for pos, left in enumerate(assigned):
        l_bdf, l_bar, l_base, l_type, l_size = left
        for r_bdf, r_bar, r_base, r_type, r_size in assigned[pos + 1 :]:
            if l_type != r_type:
                continue
            if l_base < r_base + r_size and r_base < l_base + l_size:
                errors.append(f"overlapping PCI BAR extents: {l_bdf} BAR{l_bar} and {r_bdf} BAR{r_bar}")


def verify_observations(
    *,
    expected_run_id: str,
    launch: dict[str, Any],
    qmp_initial: dict[str, Any],
    qmp_live: dict[str, Any],
    qmp_final: dict[str, Any],
    qmp_normalized: dict[str, Any],
    prelaunch_trace_text: str,
    guest: dict[str, Any],
    trace_text: str,
    full_trace_text: str,
    trace_event_names: list[str],
    build_marker: dict[str, Any],
    kernel_map_text: str,
) -> dict[str, Any]:
    errors: list[str] = []
    _assert(bool(RUN_ID_RE.fullmatch(expected_run_id)), "expected run id is malformed", errors)
    _assert(launch.get("run_id") == expected_run_id, "launch run id does not match the fresh expected run id", errors)
    _assert(guest.get("run_id") == expected_run_id, "guest run id does not match the launch run id", errors)
    _assert(qmp_initial.get("run_id") == expected_run_id, "prelaunch QMP run id does not match the launch run id", errors)
    _assert(qmp_live.get("run_id") == expected_run_id, "live QMP run id does not match the launch run id", errors)
    _assert(qmp_final.get("run_id") == expected_run_id, "final QMP run id does not match the launch run id", errors)
    _assert(launch.get("firmware_mode") == "BIOS", "launch used unexpected firmware mode", errors)
    _assert(guest.get("firmware") == "BIOS", "guest reported unexpected firmware behavior", errors)
    _assert(launch.get("acceleration") == "tcg,thread=single", "QEMU is not pinned to single-thread TCG", errors)
    _assert(launch.get("automatic_devices_disabled") is True, "QEMU automatic devices are not disabled", errors)
    _assert(launch.get("passthrough") is False, "QEMU launch permits passthrough", errors)
    _assert(launch.get("host_gpu_acceleration") is False, "QEMU launch permits host GPU acceleration", errors)
    _assert(launch.get("machine") == PINNED_MACHINE, "QEMU machine profile differs from the pinned ownership profile", errors)
    _assert(launch.get("qemu_binary", {}).get("sha256") == PINNED_QEMU_SHA256,
            "QEMU binary hash differs from the pinned initialization evidence", errors)
    _assert(launch.get("qemu_version", {}).get("version") == PINNED_QEMU_VERSION,
            "QEMU version differs from the pinned initialization evidence", errors)
    _assert(launch.get("callback_attribution_proof") == CALLBACK_ATTRIBUTION_PROOF,
            "callback source assumptions differ from the independently validated attribution proof", errors)
    shared_inputs = CALLBACK_ATTRIBUTION_PROOF["shared_inputs"]
    _assert(launch.get("diagnostic_iso", {}).get("sha256") == shared_inputs["diagnostic_iso_sha256"],
            "diagnostic ISO differs from the independent callback-attribution run", errors)
    _assert(launch.get("firmware", {}).get("bios", {}).get("sha256") == shared_inputs["bios_sha256"],
            "BIOS image differs from the independent callback-attribution run", errors)
    _assert(launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256")
            == shared_inputs["standard_vga_option_rom_sha256"],
            "Standard VGA option ROM differs from the independent callback-attribution run", errors)
    prelaunch_evidence = launch.get("pre_vcpu_evidence", {})
    _assert(prelaunch_evidence.get("run_id") == expected_run_id
            and prelaunch_evidence.get("stage") == "pre-vcpu-before-cont",
            "pre-vCPU evidence is not bound to this run and startup stage", errors)
    serialized_qmp = (json.dumps(qmp_initial, indent=2, sort_keys=True) + "\n").encode("utf-8")
    _assert(prelaunch_evidence.get("qmp_initial_sha256") == hashlib.sha256(serialized_qmp).hexdigest(),
            "pre-vCPU allowance is not bound to the same-run raw QMP snapshot", errors)
    _assert(prelaunch_evidence.get("trace_sha256") == hashlib.sha256(prelaunch_trace_text.encode("utf-8")).hexdigest(),
            "pre-vCPU allowance is not bound to the same-run prelaunch trace", errors)

    args = launch.get("argv", [])
    _assert(isinstance(args, list), "launch argv is malformed", errors)
    if isinstance(args, list):
        joined = " ".join(str(item).lower() for item in args)
        _assert("-nodefaults" in args, "QEMU launch omitted -nodefaults", errors)
        _assert("-machine" in args and args[args.index("-machine") + 1] == PINNED_MACHINE if "-machine" in args else False,
                "QEMU argv does not select the pinned machine profile", errors)
        _assert("-no-user-config" in args, "QEMU launch did not suppress host QEMU user configuration", errors)
        _assert(args.count("-vga") == 1 and args[args.index("-vga") + 1] == "none" if "-vga" in args else False,
                "QEMU launch did not disable the automatic VGA device", errors)
        _assert(args.count("-display") == 1 and args[args.index("-display") + 1] == "none" if "-display" in args else False,
                "QEMU launch did not disable host display output", errors)
        _assert("-accel" in args and args[args.index("-accel") + 1] == "tcg,thread=single" if "-accel" in args else False,
                "QEMU launch did not explicitly select single-thread TCG", errors)
        _assert("-S" in args, "QEMU launch did not pause for the initial QMP topology snapshot", errors)
        _assert("vfio" not in joined and "vhost-user" not in joined and "gl=on" not in joined and "virgl=on" not in joined,
                "QEMU launch contains passthrough or host GPU acceleration settings", errors)
        device_args = [args[i + 1] for i, item in enumerate(args[:-1]) if item == "-device"]
        _assert(len(device_args) == 2, "QEMU launch must specify exactly two PCI display devices", errors)
        standard_args = [value for value in device_args if value.startswith("VGA,")]
        virtio_args = [value for value in device_args if value.startswith("virtio-gpu-pci,")]
        _assert(len(standard_args) == 1, "QEMU launch must specify exactly one Standard VGA device", errors)
        _assert(len(virtio_args) == 1, "QEMU launch must specify exactly one non-VGA virtio-gpu-pci device", errors)
        _assert(not any("virtio-vga" in value.lower() for value in device_args), "virtio-vga is not allowed", errors)
        if standard_args:
            _assert("id=seyrix-standard-vga" in standard_args[0] and "bus=pcie.0,addr=2.0" in standard_args[0],
                    "Standard VGA device identity or BDF differs from the pinned configuration", errors)
        if virtio_args:
            _assert("id=seyrix-virtio-gpu" in virtio_args[0] and "bus=pcie.0,addr=3.0" in virtio_args[0],
                    "VirtIO-GPU device identity or BDF differs from the pinned configuration", errors)
            _assert("disable-legacy=on" in virtio_args[0],
                    "VirtIO-GPU legacy interface is not disabled for firmware isolation", errors)
        _assert(not any("vfio" in value.lower() or "host=" in value.lower() for value in device_args),
                "passthrough device found in launch", errors)

    initial = normalize_qmp_pci(qmp_initial.get("query-pci"))
    live = normalize_qmp_pci(qmp_live.get("query-pci"))
    final = normalize_qmp_pci(qmp_final.get("query-pci"))
    _assert(qmp_initial.get("query-version") == qmp_live.get("query-version"), "QMP version changed during the run", errors)
    _assert(qmp_initial.get("query-version") == qmp_final.get("query-version"), "QMP version changed at the diagnostic stop", errors)
    qmp_version = qmp_initial.get("query-version", {})
    _assert(qmp_version.get("qemu") == {"major": 11, "minor": 0, "micro": 50}
            and qmp_version.get("package") == PINNED_QEMU_PACKAGE,
            "same-run QMP version does not match the pinned QEMU build", errors)
    _assert(qmp_initial.get("run_id") == qmp_live.get("run_id"), "QMP snapshots do not share a run id", errors)
    _assert(qmp_initial.get("run_id") == qmp_final.get("run_id"), "prelaunch and final QMP snapshots do not share a run id", errors)
    _assert(qmp_initial.get("query-status", {}).get("status") in {"paused", "prelaunch"},
            "initial QMP snapshot was not captured while paused", errors)
    _assert(qmp_live.get("query-status", {}).get("running") is True, "live QMP snapshot was not captured from the running guest", errors)
    _assert(qmp_final.get("query-status", {}).get("running") is False
            and qmp_final.get("query-status", {}).get("status") in {"paused", "prelaunch"},
            "final QMP snapshot was not captured after stopping the completed diagnostic", errors)
    _assert(qmp_normalized.get("initial") == initial, "normalized initial topology differs from raw QMP data", errors)
    _assert(qmp_normalized.get("live") == live, "normalized live topology differs from raw QMP data", errors)
    _assert(qmp_normalized.get("final") == final, "normalized final topology differs from raw QMP data", errors)
    _check_virtio_state(qmp_initial, "prelaunch", errors)
    _check_virtio_state(qmp_live, "live", errors)
    _check_virtio_state(qmp_final, "final", errors)
    runtime_samples = qmp_live.get("runtime-samples")
    _assert(isinstance(runtime_samples, list) and len(runtime_samples) > 0,
            "same-run runtime QMP VirtIO sampling evidence is missing", errors)
    if isinstance(runtime_samples, list):
        for index, sample in enumerate(runtime_samples):
            _assert(isinstance(sample, dict) and sample.get("run_id") == expected_run_id,
                    f"runtime QMP sample {index} does not match the run id", errors)
            if isinstance(sample, dict):
                _check_virtio_state(sample, f"runtime sample {index}", errors)
    _check_qmp_resources(live["devices"], errors)
    initial_devices = initial["devices"]
    live_devices = live["devices"]
    _assert(live_devices == final["devices"], "PCI topology or resource assignment changed after diagnostic completion", errors)
    _assert(
        sorted(_identity(device) for device in initial_devices) == sorted(_identity(device) for device in live_devices),
        "PCI device identities, BDFs, or bridge paths changed after firmware enumeration",
        errors,
    )
    _assert(len({device["bdf"] for device in initial_devices}) == len(initial_devices), "duplicate device in initial QMP topology", errors)

    displays = [device for device in live_devices if device["class_base"] == 0x03]
    _assert(len(displays) == 2, f"expected exactly two PCI display devices, observed {len(displays)}", errors)
    standard = [device for device in live_devices if device["vendor"] == 0x1234 and device["device"] == 0x1111]
    virtio = [device for device in live_devices if device["qdev_id"] == "seyrix-virtio-gpu"]
    _assert(len(standard) == 1, "QMP must identify exactly one QEMU Standard VGA (1234:1111)", errors)
    _assert(len(virtio) == 1, "QMP must identify exactly one configured non-VGA VirtIO-GPU", errors)
    if standard:
        _assert(standard[0]["class_base"] == 0x03, "Standard VGA has an unexpected PCI class", errors)
        _assert(standard[0]["qdev_id"] == "seyrix-standard-vga", "Standard VGA qdev identity changed", errors)
    if virtio:
        _assert(virtio[0]["vendor"] == 0x1AF4, "VirtIO-GPU vendor identity is unexpected", errors)
        _assert(virtio[0]["class_base"] == 0x03, "VirtIO-GPU is not reported as a display-class device", errors)

    guest_devices = guest.get("devices", [])
    guest_by_bdf: dict[str, dict[str, Any]] = {}
    for device in guest_devices:
        address = device.get("bdf")
        _assert(address not in guest_by_bdf, f"duplicate guest PCI BDF {address}", errors)
        if address:
            guest_by_bdf[address] = device
    qmp_by_bdf = {device["bdf"]: device for device in live_devices}
    _assert(set(guest_by_bdf) == set(qmp_by_bdf), "guest PCI BDF inventory does not match live QMP topology", errors)
    for address in sorted(set(guest_by_bdf) & set(qmp_by_bdf)):
        observed, expected = guest_by_bdf[address], qmp_by_bdf[address]
        _assert(observed["vendor"] == expected["vendor"], f"guest/QMP vendor mismatch at {address}", errors)
        _assert(observed["device"] == expected["device"], f"guest/QMP device-id mismatch at {address}", errors)
        _assert(observed["class"] == expected["class_base"], f"guest/QMP class mismatch at {address}", errors)
    guest_displays = [device for device in guest_devices if device["class"] == 0x03]
    _assert(len(guest_displays) == 2, f"expected exactly two guest display devices, observed {len(guest_displays)}", errors)
    if standard:
        _assert(standard[0]["bdf"] in guest_by_bdf, "guest did not observe the QMP Standard VGA BDF", errors)
        guest_vga = guest_by_bdf.get(standard[0]["bdf"])
        if guest_vga:
            _assert((guest_vga["vendor"], guest_vga["device"], guest_vga["class"]) == (0x1234, 0x1111, 0x03),
                    "guest Standard VGA identity does not match QMP", errors)
    if virtio:
        _assert(virtio[0]["bdf"] in guest_by_bdf, "guest did not passively observe the VirtIO-GPU BDF", errors)
        guest_virtio = guest_by_bdf.get(virtio[0]["bdf"])
        if guest_virtio:
            _assert(guest_virtio["vendor"] == 0x1AF4 and guest_virtio["class"] == 0x03,
                    "guest VirtIO-GPU identity does not match QMP", errors)

    guest_bars = {(bar["bdf"], bar["index"]): bar for bar in guest.get("bars", [])}
    _assert(len(guest_bars) == len(guest.get("bars", [])), "duplicate guest BAR observation", errors)
    _assert(all(not bar["size_known"] and bar["size"] == 0 for bar in guest.get("bars", [])),
            "guest performed or reported active BAR sizing", errors)
    qmp_regions_by_bdf_bar: dict[tuple[str, int], dict[str, Any]] = {}
    for device in live_devices:
        for region in device["regions"]:
            if 0 <= region["bar"] < 6:
                qmp_regions_by_bdf_bar[(device["bdf"], region["bar"])] = region
                observed_bar = guest_bars.get((device["bdf"], region["bar"]))
                _assert(observed_bar is not None, f"guest omitted passive observation for {device['bdf']} BAR{region['bar']}", errors)
                if observed_bar:
                    observed_address = region["address"] if region["address"] > 0 else 0
                    _assert(observed_bar["base"] == observed_address,
                            f"guest/QMP BAR base mismatch at {device['bdf']} BAR{region['bar']}", errors)
                    _assert(observed_bar["assigned"] == (region["address"] > 0),
                            f"guest/QMP BAR assignment mismatch at {device['bdf']} BAR{region['bar']}", errors)
                    _assert(observed_bar["io"] == (region["type"] == "io"),
                            f"guest/QMP BAR type mismatch at {device['bdf']} BAR{region['bar']}", errors)
                    _assert(observed_bar["prefetchable"] == region["prefetch"],
                            f"guest/QMP prefetch flag mismatch at {device['bdf']} BAR{region['bar']}", errors)
                    _assert(observed_bar["wide"] == region["mem_type_64"],
                            f"guest/QMP 64-bit BAR flag mismatch at {device['bdf']} BAR{region['bar']}", errors)
    for (address, index), observed_bar in guest_bars.items():
        if observed_bar["assigned"] and not observed_bar["upper_half"]:
            _assert((address, index) in qmp_regions_by_bdf_bar,
                    f"guest reported an assigned BAR absent from QMP at {address} BAR{index}", errors)
    _assert(guest.get("end", {}).get("result") == "OK", "guest diagnostic did not complete successfully", errors)
    _assert(guest.get("end", {}).get("guest_device_count") == len(guest_devices), "guest PCI count is inconsistent", errors)
    _assert(guest.get("end", {}).get("pci_config_write_attempts") == 0, "guest attempted a PCI configuration write", errors)
    _assert(guest.get("end", {}).get("active_bar_probe_attempts") == 0, "guest attempted active BAR sizing", errors)

    if standard:
        vga = standard[0]
        vga_regions = [region for region in vga["regions"] if region["bar"] == 0]
        _assert(len(vga_regions) == 1, "Standard VGA BAR0 resource extent is missing or ambiguous", errors)
        if len(vga_regions) == 1:
            vga_bar = vga_regions[0]
            _assert(vga_bar["type"] == "memory", "Standard VGA BAR0 is not a memory resource", errors)
            _assert(vga_bar["size"] == 16 * 1024 * 1024, "Standard VGA BAR0 size differs from the pinned 16 MiB QEMU resource", errors)
            observed_bar = guest_bars.get((vga["bdf"], 0))
            _assert(observed_bar is not None, "guest did not passively observe Standard VGA BAR0", errors)
            if observed_bar:
                _assert(observed_bar["assigned"], "guest observed Standard VGA BAR0 as unassigned", errors)
                _assert(observed_bar["base"] == vga_bar["address"], "guest/QMP Standard VGA BAR0 base mismatch", errors)
                _assert(not observed_bar["io"] and not observed_bar["upper_half"], "guest Standard VGA BAR0 flags are invalid", errors)
            fb = guest.get("framebuffer", {})
            physical, size = fb.get("physical", 0), fb.get("bytes", 0)
            end = vga_bar["address"] + vga_bar["size"]
            _assert(size > 0 and physical == vga_bar["address"], "Limine framebuffer does not begin at Standard VGA BAR0", errors)
            _assert(physical >= vga_bar["address"] and physical + size <= end,
                    "Limine framebuffer interval does not fit entirely in Standard VGA BAR0", errors)
            _assert(physical <= (1 << 64) - size, "Limine framebuffer interval overflows", errors)
    fb = guest.get("framebuffer", {})
    _assert(fb.get("framebuffer_count") == 1 and fb.get("selected_index") == 0,
            "Limine returned an ambiguous framebuffer list", errors)
    _assert(fb.get("width", 0) > 0 and fb.get("height", 0) > 0 and fb.get("pitch", 0) > 0 and fb.get("bpp", 0) > 0,
            "Limine framebuffer dimensions are incomplete", errors)
    _assert(fb.get("bytes") == fb.get("pitch", 0) * fb.get("height", 0), "Limine framebuffer byte length is inconsistent", errors)
    if virtio:
        fb_start = fb.get("physical", 0)
        fb_end = fb_start + fb.get("bytes", 0)
        for region in virtio[0]["regions"]:
            if region["size"] <= 0 or region["address"] <= 0:
                continue
            resource_end = region["address"] + region["size"]
            _assert(not (fb_start < resource_end and region["address"] < fb_end),
                    f"Limine framebuffer overlaps VirtIO-GPU BAR{region['bar']}", errors)

    firmware_config_writes, command_register_reads, callback_records = _check_trace_invariants(
        prelaunch_trace_text=prelaunch_trace_text,
        trace_text=trace_text,
        full_trace_text=full_trace_text,
        trace_event_names=trace_event_names,
        virtio_devices=virtio,
        standard_device=standard[0] if len(standard) == 1 else None,
        live_devices=live_devices,
        qmp_final=qmp_final,
        guest=guest,
        errors=errors,
    )
    _assert(full_trace_text.startswith(trace_text),
            "full QEMU trace does not preserve the stopped-at-completion diagnostic trace as its prefix", errors)
    _assert(launch.get("trace_events") == trace_event_names
            and launch.get("trace_event_count") == len(trace_event_names),
            "saved trace instrumentation list differs from launch configuration", errors)
    _assert(build_marker.get("read_only_framebuffer_ownership_diagnostic") is True, "build marker does not declare the diagnostic profile", errors)
    _assert(build_marker.get("pci_config_writes_hard_disabled") is True, "build marker does not prove PCI writes are disabled", errors)
    _assert(build_marker.get("active_bar_sizing_compiled_out") is True, "build marker does not prove active BAR sizing is compiled out", errors)
    _assert(build_marker.get("framebuffer_aperture_mapping_and_painting_disabled") is True,
            "build marker does not prove framebuffer mapping and painting are disabled", errors)
    _assert(build_marker.get("contains_virtio_gpu_driver") is False, "build marker includes a VirtIO-GPU driver", errors)
    _assert(build_marker.get("contains_dma_driver") is False, "build marker includes a DMA driver", errors)
    _assert(build_marker.get("contains_storage_drivers") is False, "build marker includes storage drivers", errors)
    source_allowlist = build_marker.get("source_allowlist", [])
    forbidden_source_pattern = re.compile(r"virtio_gpu|virtio_block|dma\.c|/nvme|/ahci|/storage|/display\.c|/graphics\.c|scheduler", re.I)
    _assert(not any(forbidden_source_pattern.search(source) for source in source_allowlist), "diagnostic allowlist contains forbidden driver/runtime source", errors)
    _assert("kernel/core/framebuffer_ownership.c" in source_allowlist, "diagnostic source allowlist omits the ownership reporter", errors)
    _assert("kernel/core/framebuffer_ownership_support.c" in source_allowlist, "diagnostic source allowlist omits fail-closed interrupt support", errors)
    _assert(build_marker.get("linked_symbol_audit", {}).get("status") == "PASS", "build link-map audit did not pass", errors)
    for symbol in FORBIDDEN_MAP_SYMBOLS:
        _assert(not re.search(rf"(?i)(?:^|[^\w]){re.escape(symbol)}(?:$|[^\w])", kernel_map_text),
                f"kernel map contains forbidden symbol {symbol}", errors)
    _assert("VirtioGpuDxe" in launch.get("uefi_assessment", {}).get("blocking_evidence", ""),
            "UEFI block reason lacks firmware driver evidence", errors)
    _assert(launch.get("uefi_assessment", {}).get("status") == "BLOCKED", "UEFI must remain blocked in this proof profile", errors)

    if errors:
        raise VerificationError("; ".join(errors))
    return {
        "schema": SCHEMA,
        "status": "PASS",
        "run_id": expected_run_id,
        "firmware": "BIOS",
        "standard_vga_bdf": standard[0]["bdf"],
        "virtio_gpu_bdf": virtio[0]["bdf"],
        "framebuffer_interval": {
            "base": guest["framebuffer"]["physical"],
            "size": guest["framebuffer"]["bytes"],
            "end_exclusive": guest["framebuffer"]["physical"] + guest["framebuffer"]["bytes"],
        },
        "standard_vga_bar0": {
            "base": standard[0]["regions"][0]["address"] if standard[0]["regions"] else None,
            "size": standard[0]["regions"][0]["size"] if standard[0]["regions"] else None,
        },
        "qmp_device_count": len(live_devices),
        "guest_device_count": len(guest_devices),
        "virtio_gpu_command_events": 0,
        "diagnostic_kernel_pci_config_write_attempts": 0,
        "pci_config_writes_observed_in_qemu_trace": firmware_config_writes,
        "virtio_gpu_command_register_reads": command_register_reads,
        "postrelease_status_callbacks_attributed": callback_records[1:],
        "callback_attribution_proof": {
            "baseline_run_id": CALLBACK_ATTRIBUTION_PROOF["original_binary_run"]["run_id"],
            "baseline_trace_sha256": CALLBACK_ATTRIBUTION_PROOF["original_binary_run"]["trace_sha256"],
            "attribution_run_id": CALLBACK_ATTRIBUTION_PROOF["independent_attribution_run"]["run_id"],
            "attribution_trace_sha256": CALLBACK_ATTRIBUTION_PROOF["independent_attribution_run"]["trace_sha256"],
        },
        "active_bar_sizing_attempts": 0,
        "dma_observation": "No direct generic DMA transaction trace is available; BM, VirtIO status, queue addresses, MMIO writes, notifications, and GPU commands are checked as DMA-path preconditions.",
        "uefi_status": "BLOCKED",
    }


class Qmp:
    def __init__(self, port: int, process: subprocess.Popen[bytes], timeout: float = 30):
        self.process = process
        self.stream = None
        self.sock = None
        deadline = time.monotonic() + timeout
        last_error: Exception | None = None
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"QEMU exited before QMP connected (status {process.returncode})")
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                self.sock.settimeout(10)
                self.stream = self.sock.makefile("rwb", buffering=0)
                greeting = json.loads(self.stream.readline())
                if "QMP" not in greeting:
                    raise RuntimeError(f"unexpected QMP greeting: {greeting}")
                self.command("qmp_capabilities")
                return
            except (OSError, ValueError, RuntimeError) as error:
                last_error = error
                self.close()
                time.sleep(0.1)
        raise RuntimeError(f"QMP did not become available: {last_error}")

    def command(self, execute: str, arguments: dict[str, Any] | None = None) -> Any:
        if self.stream is None:
            raise RuntimeError("QMP connection is closed")
        request_id = f"phase9g5b-{time.monotonic_ns()}"
        request: dict[str, Any] = {"execute": execute, "id": request_id}
        if arguments is not None:
            request["arguments"] = arguments
        self.stream.write(json.dumps(request).encode("utf-8") + b"\n")
        while True:
            line = self.stream.readline()
            if not line:
                raise RuntimeError(f"QMP disconnected during {execute}")
            response = json.loads(line)
            if response.get("id") != request_id:
                continue
            if "error" in response:
                raise RuntimeError(f"QMP {execute} failed: {response['error']}")
            return response.get("return")

    def close(self) -> None:
        if self.stream is not None:
            try:
                self.stream.close()
            except OSError:
                pass
            self.stream = None
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None


def read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except FileNotFoundError:
        return ""


def reserve_port() -> int:
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        return int(listener.getsockname()[1])


def qmp_virtio_snapshot(qmp: Qmp, run_id: str, path: str) -> dict[str, Any]:
    status = qmp.command("x-query-virtio-status", {"path": path})
    queue_count = int_value(status.get("num-vqs"), "VirtIO-GPU queue count")
    queues = [
        qmp.command("x-query-virtio-queue-status", {"path": path, "queue": index})
        for index in range(queue_count)
    ]
    return {
        "run_id": run_id,
        "query-virtio-status": status,
        "query-virtio-queues": queues,
    }


def wait_for_guest(
    run_id: str,
    serial_path: Path,
    process: subprocess.Popen[bytes],
    qmp: Qmp,
    virtio_path: str,
    samples: list[dict[str, Any]],
    timeout: float,
) -> str:
    marker = f"SEYRIX_OWNERSHIP_END run_id={run_id}"
    deadline = time.monotonic() + timeout
    started = time.monotonic()
    while time.monotonic() < deadline:
        sample = qmp_virtio_snapshot(qmp, run_id, virtio_path)
        sample["query-virtio"] = [{"name": "virtio-gpu", "path": virtio_path}]
        sample["elapsed_ms"] = round((time.monotonic() - started) * 1000)
        samples.append(sample)
        serial = read_text(serial_path)
        if marker in serial:
            return serial
        if "SEYRIX_OWNERSHIP_FAIL" in serial or "SEYRIX PANIC:" in serial:
            raise RuntimeError(f"guest reported failure before the completion marker:\n{serial}")
        if process.poll() is not None:
            raise RuntimeError(f"QEMU stopped before the guest completion marker (status {process.returncode})")
        time.sleep(0.05)
    raise TimeoutError(f"timed out waiting for {marker}; guest serial:\n{read_text(serial_path)}")


def qemu_trace_event_names(qemu: Path) -> list[str]:
    result = subprocess.run([str(qemu), "-trace", "help"], capture_output=True, text=True, timeout=15)
    if result.returncode != 0:
        raise RuntimeError(f"QEMU -trace help failed: {result.stderr}")
    available = set(re.findall(r"(?m)^\s*([A-Za-z][A-Za-z0-9_]+)\s*$", result.stdout + "\n" + result.stderr))
    gpu_names = {name for name in available if name.startswith("virtio_gpu_")}
    names = sorted(gpu_names | REQUIRED_TRACE_EVENTS)
    missing = REQUIRED_TRACE_EVENTS - available
    if missing or "virtio_gpu_features" not in gpu_names:
        raise RuntimeError(f"QEMU lacks required ownership trace coverage: {sorted(missing | ({'virtio_gpu_features'} - gpu_names))}")
    return names


def qemu_version(qemu: Path) -> tuple[str, dict[str, Any]]:
    result = subprocess.run([str(qemu), "--version"], capture_output=True, text=True, timeout=15)
    if result.returncode != 0:
        raise RuntimeError(f"QEMU --version failed: {result.stderr}")
    text_value = (result.stdout or result.stderr).strip()
    match = re.search(r"QEMU emulator version ([^\s]+)", text_value)
    if not match:
        raise RuntimeError(f"could not parse QEMU version string: {text_value}")
    return text_value, {"text": text_value, "version": match.group(1)}


def file_record(path: Path) -> dict[str, Any]:
    return {"path": str(path.resolve()), "name": path.name, "size": path.stat().st_size, "sha256": sha256_file(path)}


def _require_file(path: Path, description: str) -> Path:
    resolved = path.resolve(strict=True)
    if not resolved.is_file():
        raise RuntimeError(f"{description} is not a file: {resolved}")
    return resolved


def _qmp_command_set(qmp: Qmp, run_id: str) -> dict[str, Any]:
    result: dict[str, Any] = {"query-version": qmp.command("query-version"), "query-status": qmp.command("query-status")}
    result["query-pci"] = qmp.command("query-pci")
    result["run_id"] = run_id
    devices = qmp.command("x-query-virtio")
    result["query-virtio"] = devices
    matches = [device for device in devices if device.get("name") == "virtio-gpu"]
    if len(matches) != 1 or matches[0].get("path") != "/machine/peripheral/seyrix-virtio-gpu/virtio-backend":
        raise RuntimeError("QMP did not identify exactly the pinned VirtIO-GPU path")
    result.update(qmp_virtio_snapshot(qmp, run_id, matches[0]["path"]))
    result["query-virtio"] = devices
    return result


def run_qemu(args: argparse.Namespace) -> int:
    qemu = _require_file(Path(args.qemu), "QEMU executable")
    qemu_record = file_record(qemu)
    if qemu_record["sha256"] != PINNED_QEMU_SHA256:
        raise RuntimeError("QEMU binary hash is not the independently captured Phase 9G.5B.1 build")
    iso = _require_file(Path(args.iso), "diagnostic ISO")
    build_marker_src = _require_file(Path(args.build_marker), "diagnostic build marker")
    kernel_map_src = _require_file(Path(args.kernel_map), "diagnostic kernel map")
    share = Path(args.share).resolve(strict=True)
    bios = _require_file(share / "bios-256k.bin", "SeaBIOS image")
    vga_rom = _require_file(share / "vgabios-stdvga.bin", "Standard VGA option ROM")
    uefi_code = _require_file(Path(args.uefi_code), "UEFI code image")
    uefi_vars = _require_file(Path(args.uefi_vars), "UEFI variables image")
    run_id = uuid.uuid4().hex
    output_root = Path(args.output_root).resolve()
    output_root.mkdir(parents=True, exist_ok=True)
    bundle = output_root / f"run-{run_id}"
    bundle.mkdir()
    serial_path = bundle / "guest-serial.log"
    qemu_log_path = bundle / "qemu.log"
    trace_path = bundle / "qemu-trace.log"
    diagnostic_trace_path = bundle / "qemu-trace-diagnostic.log"
    prelaunch_trace_path = bundle / "qemu-trace-prelaunch.log"
    trace_events_path = bundle / "virtio-gpu-trace-events.txt"
    trace_events = qemu_trace_event_names(qemu)
    trace_events_path.write_text("\n".join(trace_events) + "\n", encoding="ascii")
    shutil.copy2(build_marker_src, bundle / "build-marker.json")
    shutil.copy2(kernel_map_src, bundle / "kernel.map")
    qmp_port = reserve_port()
    argv = [
        str(qemu),
        "-machine", "pc-q35-9.2",
        "-accel", "tcg,thread=single",
        "-cpu", "qemu64",
        "-m", "512M",
        "-smp", "1",
        "-no-user-config",
        "-nodefaults",
        "-display", "none",
        "-monitor", "none",
        "-vga", "none",
        "-no-reboot",
        "-no-shutdown",
        "-S",
        "-serial", "stdio",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off",
        "-L", str(share),
        "-bios", str(bios),
        "-cdrom", str(iso),
        "-boot", "order=d,strict=on",
        "-device", f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile={vga_rom}",
        "-device", "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on",
        "-fw_cfg", f"name=opt/org.seyrix/framebuffer-ownership/run-id,string={run_id}",
        "-trace", f"events={trace_events_path}",
        "-trace", f"file={trace_path}",
    ]
    version_text, version_record = qemu_version(qemu)
    qemu_binary_record = qemu_record
    uefi_assessment = {
        "status": "BLOCKED",
        "boot_attempted": False,
        "blocking_evidence": (
            "The selected x86-64 OVMF firmware profile is based on EDK2 OvmfPkgX64, whose build manifest includes "
            "VirtioGpuDxe. The firmware volume is opaque in this installation and no safe per-device binding exclusion "
            "or GOP-to-PCI handoff provenance path is established. Booting with the separate VirtIO-GPU could initialize "
            "or bind it before the guest diagnostic. UEFI ownership is therefore not inferred."
        ),
        "code_firmware": file_record(uefi_code),
        "variables_firmware": file_record(uefi_vars),
        "source_reference": "https://github.com/tianocore/edk2/blob/master/OvmfPkg/OvmfPkgX64.dsc",
    }
    launch = {
        "schema": SCHEMA,
        "run_id": run_id,
        "created_utc": timestamp(),
        "firmware_mode": "BIOS",
        "qemu_binary": qemu_binary_record,
        "qemu_version": version_record,
        "qemu_version_command_output": version_text,
        "qmp_version": None,
        "machine": "pc-q35-9.2",
        "acceleration": "tcg,thread=single",
        "automatic_devices_disabled": True,
        "passthrough": False,
        "host_gpu_acceleration": False,
        "launch_paused_for_initial_qmp": True,
        "qmp_endpoint": {"host": "127.0.0.1", "port": qmp_port},
        "qemu_share": str(share),
        "firmware": {"bios": file_record(bios), "standard_vga_option_rom": file_record(vga_rom)},
        "diagnostic_iso": file_record(iso),
        "build_map_sha256": sha256_file(bundle / "kernel.map"),
        "trace_event_count": len(trace_events),
        "trace_events": trace_events,
        "qmp_capture_commands": [
            "query-version", "query-status", "query-pci", "x-query-virtio",
            "x-query-virtio-status", "x-query-virtio-queue-status",
        ],
        "trace_coverage": {
            "pci_cfg_read_write": "All observed guest PCI configuration transactions; firmware BAR sizing/assignment is retained separately from guest diagnostic counters.",
            "memory_region_ops_write": "Guest CPU writes to QEMU MMIO MemoryRegions; VirtIO-GPU BAR writes are rejected.",
            "virtio_gpu_events": "All available virtio_gpu_* events; any post-vCPU event is rejected.",
            "dma": "The pinned build has no generic PCI DMA transaction trace. DMA-path prerequisites are checked independently via BME, features/status, queue state, BAR writes, notifications, and GPU command events.",
        },
        "callback_attribution_proof": CALLBACK_ATTRIBUTION_PROOF,
        "uefi_assessment": uefi_assessment,
        "argv": argv,
    }
    write_json(bundle / "launch.json", launch)
    (bundle / "qemu.log").write_bytes(b"")
    (bundle / "qemu-trace.log").write_bytes(b"")
    (bundle / "qemu-trace-diagnostic.log").write_bytes(b"")
    (bundle / "qemu-trace-prelaunch.log").write_bytes(b"")
    process: subprocess.Popen[bytes] | None = None
    qmp: Qmp | None = None
    run_error: str | None = None
    serial_thread: threading.Thread | None = None
    serial_reader_error: list[str] = []

    def serial_reader(stream: Any) -> None:
        try:
            with serial_path.open("wb") as serial_output:
                while True:
                    line = stream.readline()
                    if not line:
                        break
                    serial_output.write(line)
                    serial_output.flush()
        except Exception as error:
            serial_reader_error.append(f"{type(error).__name__}: {error}")

    try:
        with qemu_log_path.open("ab") as qemu_log:
            process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=qemu_log)
            if process.stdout is None:
                raise RuntimeError("QEMU serial pipe was not created")
            serial_thread = threading.Thread(target=serial_reader, args=(process.stdout,), daemon=True)
            serial_thread.start()
            qmp = Qmp(qmp_port, process)
            initial = _qmp_command_set(qmp, run_id)
            launch["qmp_version"] = initial["query-version"]
            prelaunch_deadline = time.monotonic() + 5
            prelaunch_trace = ""
            stable_reads = 0
            previous_trace = None
            while time.monotonic() < prelaunch_deadline:
                prelaunch_trace = read_text(trace_path)
                current_status = qmp.command("query-status")
                if current_status.get("status") not in {"paused", "prelaunch"} or current_status.get("running") is not False:
                    raise RuntimeError("QEMU left prelaunch before the initialization signature was captured")
                if prelaunch_trace and prelaunch_trace == previous_trace:
                    stable_reads += 1
                else:
                    stable_reads = 0
                previous_trace = prelaunch_trace
                if stable_reads >= 2:
                    break
                time.sleep(0.05)
            write_json(bundle / "qmp-initial.json", initial)
            # Store the canonical UTF-8 trace bytes verbatim so the run-bound
            # signature digest also equals the manifest's raw evidence hash.
            prelaunch_trace_path.write_bytes(prelaunch_trace.encode("utf-8"))
            launch["pre_vcpu_evidence"] = {
                "run_id": run_id,
                "stage": "pre-vcpu-before-cont",
                "qmp_initial_sha256": sha256_file(bundle / "qmp-initial.json"),
                "trace_sha256": hashlib.sha256(prelaunch_trace.encode("utf-8")).hexdigest(),
            }
            write_json(bundle / "launch.json", launch)
            virtio_entry = next(device for device in initial["query-virtio"] if device.get("name") == "virtio-gpu")
            runtime_samples: list[dict[str, Any]] = []
            qmp.command("cont")
            serial = wait_for_guest(
                run_id, serial_path, process, qmp, virtio_entry["path"], runtime_samples, args.timeout
            )
            live = _qmp_command_set(qmp, run_id)
            live["runtime-samples"] = runtime_samples
            write_json(bundle / "qmp-live.json", live)
            stop_result = qmp.command("stop")
            final = _qmp_command_set(qmp, run_id)
            final["stop-result"] = stop_result
            write_json(bundle / "qmp-final.json", final)
            time.sleep(0.1)
            diagnostic_trace_path.write_text(read_text(trace_path), encoding="utf-8")
    except Exception as error:  # Preserve partial, run-bound evidence for diagnosis.
        run_error = f"{type(error).__name__}: {error}"
    finally:
        if qmp is not None:
            try:
                qmp.command("quit")
            except Exception:
                pass
            qmp.close()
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
        if serial_thread is not None:
            serial_thread.join(timeout=10)
        if serial_reader_error:
            run_error = run_error or f"serial capture failed: {serial_reader_error[0]}"

    if run_error:
        write_json(bundle / "run-error.json", {"run_id": run_id, "error": run_error, "created_utc": timestamp()})
        print(f"INCOMPLETE: {run_error}", file=sys.stderr)
        print(f"RUN_ID={run_id}")
        print(f"BUNDLE={bundle}")
        return 2

    trace_text = read_text(trace_path)
    serial = read_text(serial_path)
    write_json(bundle / "guest-observations.json", parse_guest_serial(serial))
    qmp_initial = json.loads((bundle / "qmp-initial.json").read_text(encoding="utf-8"))
    qmp_live = json.loads((bundle / "qmp-live.json").read_text(encoding="utf-8"))
    qmp_final = json.loads((bundle / "qmp-final.json").read_text(encoding="utf-8"))
    trace_event_names = [line.strip() for line in read_text(trace_events_path).splitlines() if line.strip()]
    normalized = {
        "initial": normalize_qmp_pci(qmp_initial["query-pci"]),
        "live": normalize_qmp_pci(qmp_live["query-pci"]),
        "final": normalize_qmp_pci(qmp_final["query-pci"]),
    }
    write_json(bundle / "qmp-normalized.json", normalized)
    build_marker = json.loads((bundle / "build-marker.json").read_text(encoding="utf-8"))
    try:
        result = verify_observations(
            expected_run_id=run_id,
            launch=launch,
            qmp_initial=qmp_initial,
            qmp_live=qmp_live,
            qmp_final=qmp_final,
            qmp_normalized=normalized,
            prelaunch_trace_text=read_text(prelaunch_trace_path),
            guest=json.loads((bundle / "guest-observations.json").read_text(encoding="utf-8")),
            trace_text=read_text(diagnostic_trace_path),
            full_trace_text=trace_text,
            trace_event_names=trace_event_names,
            build_marker=build_marker,
            kernel_map_text=(bundle / "kernel.map").read_text(encoding="utf-8", errors="replace"),
        )
        verification = {"schema": SCHEMA, **result}
        verification_status = "PASS"
    except VerificationError as error:
        verification = {"schema": SCHEMA, "status": "REJECTED", "run_id": run_id, "reason": str(error)}
        verification_status = "REJECTED"
    write_json(bundle / "verification.json", verification)
    evidence_hashes = {
        name: sha256_file(bundle / name)
        for name in sorted(REQUIRED_EVIDENCE)
        if (bundle / name).is_file()
    }
    manifest = {
        "schema": SCHEMA,
        "run_id": run_id,
        "status": verification_status,
        "created_utc": launch["created_utc"],
        "completed_utc": timestamp(),
        "evidence_files": evidence_hashes,
        "verification_sha256": sha256_file(bundle / "verification.json"),
        "qemu_binary_sha256": qemu_binary_record["sha256"],
        "bios_sha256": launch["firmware"]["bios"]["sha256"],
        "vga_option_rom_sha256": launch["firmware"]["standard_vga_option_rom"]["sha256"],
        "uefi_code_sha256": uefi_assessment["code_firmware"]["sha256"],
        "uefi_variables_sha256": uefi_assessment["variables_firmware"]["sha256"],
    }
    write_json(bundle / "manifest.json", manifest)
    print(f"{verification_status}: {verification.get('reason', 'framebuffer ownership evidence verified')}")
    print(f"RUN_ID={run_id}")
    print(f"BUNDLE={bundle}")
    return 0 if verification_status == "PASS" else 1


def verify_bundle(bundle: Path, expected_run_id: str, now: dt.datetime | None = None) -> dict[str, Any]:
    if not RUN_ID_RE.fullmatch(expected_run_id):
        raise VerificationError("expected run id is malformed")
    bundle = bundle.resolve(strict=True)
    manifest_path = bundle / "manifest.json"
    verification_path = bundle / "verification.json"
    if not manifest_path.is_file() or not verification_path.is_file():
        raise VerificationError("evidence bundle is incomplete: manifest or verification result is missing")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("schema") != SCHEMA or manifest.get("run_id") != expected_run_id:
        raise VerificationError("manifest schema or run id does not match the expected fresh run")
    if manifest.get("status") not in {"PASS", "REJECTED"}:
        raise VerificationError("bundle does not contain a complete run-bound verdict")
    created, completed = parse_timestamp(manifest["created_utc"]), parse_timestamp(manifest["completed_utc"])
    current = now or utc_now()
    if created > current + dt.timedelta(minutes=5) or completed > current + dt.timedelta(minutes=5):
        raise VerificationError("evidence timestamps are in the future")
    if current - completed > MAX_AGE or completed < created:
        raise VerificationError("evidence is stale or has inconsistent timestamps")
    files = manifest.get("evidence_files")
    if not isinstance(files, dict) or set(files) != REQUIRED_EVIDENCE:
        raise VerificationError("evidence manifest is incomplete or contains an ambiguous file set")
    expected_directory_files = REQUIRED_EVIDENCE | {"manifest.json", "verification.json"}
    observed_directory_files = {item.name for item in bundle.iterdir() if item.is_file()}
    if observed_directory_files != expected_directory_files:
        raise VerificationError("evidence bundle directory contains missing or ambiguous files")
    for name, expected_hash in files.items():
        path = bundle / name
        if not path.is_file() or sha256_file(path) != expected_hash:
            raise VerificationError(f"evidence file is missing or altered: {name}")
    launch = json.loads((bundle / "launch.json").read_text(encoding="utf-8"))
    if launch.get("pre_vcpu_evidence", {}).get("trace_sha256") != files.get("qemu-trace-prelaunch.log"):
        raise VerificationError("pre-vCPU trace signature digest does not match the raw evidence hash")
    if sha256_file(verification_path) != manifest.get("verification_sha256"):
        raise VerificationError("saved verification result hash does not match the manifest")
    qmp_initial = json.loads((bundle / "qmp-initial.json").read_text(encoding="utf-8"))
    qmp_live = json.loads((bundle / "qmp-live.json").read_text(encoding="utf-8"))
    qmp_final = json.loads((bundle / "qmp-final.json").read_text(encoding="utf-8"))
    qmp_normalized = json.loads((bundle / "qmp-normalized.json").read_text(encoding="utf-8"))
    guest = json.loads((bundle / "guest-observations.json").read_text(encoding="utf-8"))
    serial_guest = parse_guest_serial(read_text(bundle / "guest-serial.log"))
    if guest != serial_guest:
        raise VerificationError("guest observation JSON differs from the run's serial output")
    build_marker = json.loads((bundle / "build-marker.json").read_text(encoding="utf-8"))
    trace_event_names = [line.strip() for line in read_text(bundle / "virtio-gpu-trace-events.txt").splitlines() if line.strip()]
    try:
        result = verify_observations(
            expected_run_id=expected_run_id,
            launch=launch,
            qmp_initial=qmp_initial,
            qmp_live=qmp_live,
            qmp_final=qmp_final,
            qmp_normalized=qmp_normalized,
            prelaunch_trace_text=read_text(bundle / "qemu-trace-prelaunch.log"),
            guest=guest,
            trace_text=read_text(bundle / "qemu-trace-diagnostic.log"),
            full_trace_text=read_text(bundle / "qemu-trace.log"),
            trace_event_names=trace_event_names,
            build_marker=build_marker,
            kernel_map_text=read_text(bundle / "kernel.map"),
        )
        recomputed_verification = {"schema": SCHEMA, **result}
    except VerificationError as error:
        recomputed_verification = {
            "schema": SCHEMA,
            "status": "REJECTED",
            "run_id": expected_run_id,
            "reason": str(error),
        }
    saved_verification = json.loads(verification_path.read_text(encoding="utf-8"))
    if saved_verification != recomputed_verification or manifest.get("status") != saved_verification.get("status"):
        raise VerificationError("saved verdict differs from independent recomputation")
    launch_qemu = launch.get("qemu_binary", {})
    if manifest.get("qemu_binary_sha256") != launch_qemu.get("sha256"):
        raise VerificationError("QEMU binary hash differs between launch record and manifest")
    if manifest.get("bios_sha256") != launch.get("firmware", {}).get("bios", {}).get("sha256"):
        raise VerificationError("BIOS firmware hash differs between launch record and manifest")
    if manifest.get("vga_option_rom_sha256") != launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256"):
        raise VerificationError("VGA option ROM hash differs between launch record and manifest")
    return recomputed_verification


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    run = subparsers.add_parser("run", help="launch and verify one controlled BIOS/TCG QEMU run")
    run.add_argument("--qemu", required=True)
    run.add_argument("--share", required=True)
    run.add_argument("--iso", required=True)
    run.add_argument("--build-marker", required=True)
    run.add_argument("--kernel-map", required=True)
    run.add_argument("--uefi-code", required=True)
    run.add_argument("--uefi-vars", required=True)
    run.add_argument("--output-root", required=True)
    run.add_argument("--timeout", type=float, default=90)
    verify = subparsers.add_parser("verify", help="recompute a recent immutable run bundle")
    verify.add_argument("--bundle", required=True)
    verify.add_argument("--expected-run-id", required=True)
    args = parser.parse_args()
    try:
        if args.command == "run":
            return run_qemu(args)
        result = verify_bundle(Path(args.bundle), args.expected_run_id)
        print(json.dumps(result, indent=2, sort_keys=True))
        return 0
    except Exception as error:
        print(f"FAIL: {type(error).__name__}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
