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


SCHEMA = 1
MAX_AGE = dt.timedelta(hours=24)
RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
REQUIRED_EVIDENCE = {
    "launch.json",
    "qmp-initial.json",
    "qmp-live.json",
    "qmp-normalized.json",
    "guest-serial.log",
    "guest-observations.json",
    "qemu.log",
    "qemu-trace.log",
    "virtio-gpu-trace-events.txt",
    "build-marker.json",
    "kernel.map",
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
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + "\n", encoding="utf-8")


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
    qmp_normalized: dict[str, Any],
    guest: dict[str, Any],
    trace_text: str,
    build_marker: dict[str, Any],
    kernel_map_text: str,
) -> dict[str, Any]:
    errors: list[str] = []
    _assert(bool(RUN_ID_RE.fullmatch(expected_run_id)), "expected run id is malformed", errors)
    _assert(launch.get("run_id") == expected_run_id, "launch run id does not match the fresh expected run id", errors)
    _assert(guest.get("run_id") == expected_run_id, "guest run id does not match the launch run id", errors)
    _assert(launch.get("firmware_mode") == "BIOS", "launch used unexpected firmware mode", errors)
    _assert(guest.get("firmware") == "BIOS", "guest reported unexpected firmware behavior", errors)
    _assert(launch.get("acceleration") == "tcg,thread=single", "QEMU is not pinned to single-thread TCG", errors)
    _assert(launch.get("automatic_devices_disabled") is True, "QEMU automatic devices are not disabled", errors)
    _assert(launch.get("passthrough") is False, "QEMU launch permits passthrough", errors)
    _assert(launch.get("host_gpu_acceleration") is False, "QEMU launch permits host GPU acceleration", errors)

    args = launch.get("argv", [])
    _assert(isinstance(args, list), "launch argv is malformed", errors)
    if isinstance(args, list):
        joined = " ".join(str(item).lower() for item in args)
        _assert("-nodefaults" in args, "QEMU launch omitted -nodefaults", errors)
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
    _assert(qmp_initial.get("query-version") == qmp_live.get("query-version"), "QMP version changed during the run", errors)
    _assert(qmp_initial.get("query-status", {}).get("status") in {"paused", "prelaunch"},
            "initial QMP snapshot was not captured while paused", errors)
    _assert(qmp_live.get("query-status", {}).get("running") is True, "live QMP snapshot was not captured from the running guest", errors)
    _assert(qmp_normalized.get("initial") == initial, "normalized initial topology differs from raw QMP data", errors)
    _assert(qmp_normalized.get("live") == live, "normalized live topology differs from raw QMP data", errors)
    _check_qmp_resources(live["devices"], errors)
    initial_devices = initial["devices"]
    live_devices = live["devices"]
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

    _assert("virtio_gpu_" not in trace_text, "QEMU recorded VirtIO-GPU feature negotiation or command activity", errors)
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
        "pci_configuration_write_attempts": 0,
        "active_bar_sizing_attempts": 0,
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


def wait_for_guest(run_id: str, serial_path: Path, process: subprocess.Popen[bytes], timeout: float) -> str:
    marker = f"SEYRIX_OWNERSHIP_END run_id={run_id}"
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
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
    names = sorted(set(re.findall(r"(?m)^\s*(virtio_gpu_[A-Za-z0-9_]+)\s*$", result.stdout + "\n" + result.stderr)))
    if not names:
        raise RuntimeError("QEMU has no discoverable virtio_gpu trace events; cannot verify the no-command condition")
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


def _qmp_command_set(args: list[str], qmp: Qmp, initial: bool) -> dict[str, Any]:
    result: dict[str, Any] = {"query-version": qmp.command("query-version"), "query-status": qmp.command("query-status")}
    result["query-pci"] = qmp.command("query-pci")
    return result


def run_qemu(args: argparse.Namespace) -> int:
    qemu = _require_file(Path(args.qemu), "QEMU executable")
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
    qemu_binary_record = file_record(qemu)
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
        "uefi_assessment": uefi_assessment,
        "argv": argv,
    }
    write_json(bundle / "launch.json", launch)
    (bundle / "qemu.log").write_bytes(b"")
    (bundle / "qemu-trace.log").write_bytes(b"")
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
            initial = _qmp_command_set(argv, qmp, initial=True)
            launch["qmp_version"] = initial["query-version"]
            write_json(bundle / "launch.json", launch)
            write_json(bundle / "qmp-initial.json", initial)
            qmp.command("cont")
            serial = wait_for_guest(run_id, serial_path, process, args.timeout)
            live = _qmp_command_set(argv, qmp, initial=False)
            write_json(bundle / "qmp-live.json", live)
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
    normalized = {
        "initial": normalize_qmp_pci(qmp_initial["query-pci"]),
        "live": normalize_qmp_pci(qmp_live["query-pci"]),
    }
    write_json(bundle / "qmp-normalized.json", normalized)
    build_marker = json.loads((bundle / "build-marker.json").read_text(encoding="utf-8"))
    try:
        result = verify_observations(
            expected_run_id=run_id,
            launch=launch,
            qmp_initial=qmp_initial,
            qmp_live=qmp_live,
            qmp_normalized=normalized,
            guest=json.loads((bundle / "guest-observations.json").read_text(encoding="utf-8")),
            trace_text=trace_text,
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
    if manifest.get("status") != "PASS":
        raise VerificationError("bundle does not contain a passing run-bound verification")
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
    if sha256_file(verification_path) != manifest.get("verification_sha256"):
        raise VerificationError("saved verification result hash does not match the manifest")
    launch = json.loads((bundle / "launch.json").read_text(encoding="utf-8"))
    qmp_initial = json.loads((bundle / "qmp-initial.json").read_text(encoding="utf-8"))
    qmp_live = json.loads((bundle / "qmp-live.json").read_text(encoding="utf-8"))
    qmp_normalized = json.loads((bundle / "qmp-normalized.json").read_text(encoding="utf-8"))
    guest = json.loads((bundle / "guest-observations.json").read_text(encoding="utf-8"))
    serial_guest = parse_guest_serial(read_text(bundle / "guest-serial.log"))
    if guest != serial_guest:
        raise VerificationError("guest observation JSON differs from the run's serial output")
    build_marker = json.loads((bundle / "build-marker.json").read_text(encoding="utf-8"))
    result = verify_observations(
        expected_run_id=expected_run_id,
        launch=launch,
        qmp_initial=qmp_initial,
        qmp_live=qmp_live,
        qmp_normalized=qmp_normalized,
        guest=guest,
        trace_text=read_text(bundle / "qemu-trace.log"),
        build_marker=build_marker,
        kernel_map_text=read_text(bundle / "kernel.map"),
    )
    saved_verification = json.loads(verification_path.read_text(encoding="utf-8"))
    if saved_verification.get("status") != "PASS" or saved_verification.get("run_id") != expected_run_id:
        raise VerificationError("saved verification result is not a passing result for this run")
    for key, value in result.items():
        if saved_verification.get(key) != value:
            raise VerificationError(f"saved verification result disagrees with recomputed field {key}")
    launch_qemu = launch.get("qemu_binary", {})
    if manifest.get("qemu_binary_sha256") != launch_qemu.get("sha256"):
        raise VerificationError("QEMU binary hash differs between launch record and manifest")
    if manifest.get("bios_sha256") != launch.get("firmware", {}).get("bios", {}).get("sha256"):
        raise VerificationError("BIOS firmware hash differs between launch record and manifest")
    if manifest.get("vga_option_rom_sha256") != launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("sha256"):
        raise VerificationError("VGA option ROM hash differs between launch record and manifest")
    return result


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
