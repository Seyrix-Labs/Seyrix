#!/usr/bin/env python3
"""Authenticated ownership handoff for the pinned BIOS/QEMU TCG profile."""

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

import phase9g5b_ownership as phase9g5b
import phase9g5c_ownership as phase9g5c
from virtio_gpu_auth_protocol import (
    FRAME_BYTES,
    OPERATION_GPU_INIT_2D,
    OPERATION_GPU_RESOURCE_2D,
    OPERATION_GPU_SCANOUT,
    PROFILE_ID,
    VERSION_INIT_ONLY,
    VERSION_SCOPED,
    VERSION_TWO_OUTPUT,
    OPERATION_GPU_DISCOVERY_2_OUTPUTS,
    OPERATION_GPU_TWO_OUTPUTS,
    TWO_OUTPUT_FRAME_BYTES,
    TWO_OUTPUT_MAX_AGE_MS,
    TWO_OUTPUT_START_MAGIC,
    TWO_OUTPUT_COMMIT_MAGIC,
    TWO_OUTPUT_HOST_ACK_BYTES,
    HostCrypto,
    build_two_output_host_ack,
    two_output_host_ack_payload,
    claims_record,
    default_claims,
    two_output_claims,
    require_signing_key,
)
from phase9g6a_two_output_preflight import verify_two_output_preflight


SCHEMA = 1
AUTH_TRANSPORT_MARKER = (
    "v1/v2 fixed 424-byte or v3 fixed 509-byte signed frame over loopback QEMU COM1 serial"
)
RUN_ID_RE = re.compile(r"^[0-9a-f]{32}$")
SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
RESOURCE_ID_HEX_RE = re.compile(r"^0x[0-9a-f]{8}$")
FNV64_HEX_RE = re.compile(r"^0x[0-9a-f]{16}$")
BIOS_SHA256 = "ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650"
VGA_ROM_SHA256 = "e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472"
PUBLIC_KEY_SHA256 = "b531686fa23cafc1ffa4322d0d40199730efeecf4dc075e35878f75068381350"
PREAUTH_FILES = {
    "launch-preauthorization.json",
    "qmp-initial.json",
    "qmp-gate.json",
    "guest-serial-pregate.log",
    "qemu-log-pregate.txt",
    "qemu-trace-prelaunch.log",
    "qemu-trace-gate.log",
    "virtio-gpu-trace-events.txt",
    "build-marker.json",
    "kernel.map",
    "ownership-proof.json",
}
TWO_OUTPUT_COMPLETION_FILES = {
    "authorization-frame-stage2-issued.bin",
    "authorization-frame-stage2.bin",
    "authorization-claims-stage2.json",
    "two-output-stage2-evidence.json",
    "two-output-preflight-evidence.json",
    "two-output-qmp-before.json",
    "two-output-qmp-after.json",
    "two-output-stage2-guest-serial.log",
    "two-output-stage2-trace.log",
    "standard-vga-two-output-before.png",
    "standard-vga-two-output-after.png",
    "virtio-gpu-head-0.png",
    "virtio-gpu-head-1.png",
    "two-output-armed-trace.log",
    "two-output-armed-guest-serial.log",
    "two-output-present-trace.log",
    "two-output-complete-trace.log",
    "two-output-execution-guest-serial.log",
    "two-output-qmp-armed.json",
    "two-output-qmp-present.json",
    "two-output-qmp-complete.json",
    "two-output-completion-evidence.json",
    "two-output-cleanup-token.bin",
    "two-output-start-token.bin",
    "two-output-commit-token.bin",
    "standard-vga-two-output-present.png",
    "standard-vga-two-output-complete.png",
    "virtio-gpu-head-0-present.png",
    "virtio-gpu-head-1-present.png",
}
DETERMINISTIC_OPTIONS = {"-seed", "-icount", "-replay", "-rr"}
GPU_DEVICE = "virtio-gpu-pci,id=seyrix-virtio-gpu,bus=pcie.0,addr=3.0,disable-legacy=on"
TWO_OUTPUT_GPU_DEVICE = GPU_DEVICE + ",max_outputs=2"
AUTH_SCOPES = {
    "init-only-v1": (VERSION_INIT_ONLY, OPERATION_GPU_INIT_2D, "virtio-gpu-2d-init", None),
    "resources-v2": (VERSION_SCOPED, OPERATION_GPU_RESOURCE_2D,
                     "virtio-gpu-resource-2d", "resources-v2"),
    "scanout-v2": (VERSION_SCOPED, OPERATION_GPU_SCANOUT,
                   "virtio-gpu-scanout", "scanout-v2"),
    "two-output-v3": (VERSION_TWO_OUTPUT, OPERATION_GPU_DISCOVERY_2_OUTPUTS,
                      "virtio-gpu-two-output-discovery", "two-output-v3"),
}


def authorization_scope(launch: dict[str, Any]) -> tuple[int, int, str, str | None]:
    name = launch.get("authorization_scope", "init-only-v1")
    if name not in AUTH_SCOPES:
        raise AuthorizationError("authorization scope is outside the versioned allowlist")
    return AUTH_SCOPES[name]


class AuthorizationError(RuntimeError):
    pass


def canonical_json(value: Any) -> bytes:
    return (json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True) + "\n").encode("ascii")


def digest_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def digest_file(path: Path) -> str:
    return phase9g5c.sha256_file(path)


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def option_values(argv: list[str], option: str) -> list[str]:
    values = []
    for index, value in enumerate(argv):
        if value == option:
            if index + 1 >= len(argv):
                raise AuthorizationError(f"QEMU argument {option} has no value")
            values.append(argv[index + 1])
    return values


def _expect_option(argv: list[str], option: str, expected: str) -> None:
    values = option_values(argv, option)
    if values != [expected]:
        raise AuthorizationError(f"pinned QEMU profile requires exactly {option} {expected!r}")


def verify_supported_argv(launch: dict[str, Any]) -> None:
    """Reject any launch outside the single supported BIOS/TCG/RDRAND profile."""
    if launch.get("profile") != PROFILE_ID or launch.get("firmware_mode") != "BIOS":
        raise AuthorizationError("unsupported firmware or authorization profile")
    if launch.get("machine") != phase9g5b.PINNED_MACHINE or launch.get("acceleration") != "tcg,thread=single":
        raise AuthorizationError("machine or accelerator is outside the pinned profile")
    if launch.get("qemu_binary", {}).get("sha256") != phase9g5b.PINNED_QEMU_SHA256:
        raise AuthorizationError("QEMU executable hash is not the pinned build")
    if launch.get("qemu_version", {}).get("version") != phase9g5b.PINNED_QEMU_VERSION or \
       launch.get("qemu_version", {}).get("package") != phase9g5b.PINNED_QEMU_PACKAGE:
        raise AuthorizationError("QEMU version or source package is not pinned")
    argv = launch.get("argv")
    if not isinstance(argv, list) or not all(isinstance(value, str) for value in argv):
        raise AuthorizationError("QEMU argv is not a string vector")
    if not argv or argv[0] != launch.get("qemu_binary", {}).get("path"):
        raise AuthorizationError("QEMU argv executable differs from the recorded pinned executable")
    _expect_option(argv, "-machine", phase9g5b.PINNED_MACHINE)
    _expect_option(argv, "-accel", "tcg,thread=single")
    _expect_option(argv, "-cpu", "qemu64,+rdrand")
    _expect_option(argv, "-smp", "1")
    _expect_option(argv, "-m", "512M")
    _expect_option(argv, "-bios", launch.get("firmware", {}).get("bios", {}).get("path", ""))
    _expect_option(argv, "-cdrom", launch.get("production_iso", {}).get("path", ""))
    _expect_option(argv, "-L", launch.get("qemu_share", ""))
    protocol_version, operation, _operation_name, scope_value = authorization_scope(launch)
    gpu_device = TWO_OUTPUT_GPU_DEVICE if launch.get("authorization_scope") == "two-output-v3" else GPU_DEVICE
    expected_devices = [
        f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile=" +
        launch.get("firmware", {}).get("standard_vga_option_rom", {}).get("path", ""),
        gpu_device,
    ]
    if option_values(argv, "-device") != expected_devices:
        raise AuthorizationError("QEMU device list differs from the pinned Standard VGA and VirtIO-GPU pair")
    expected_options = {
        "-machine": [phase9g5b.PINNED_MACHINE], "-accel": ["tcg,thread=single"],
        "-cpu": ["qemu64,+rdrand"], "-m": ["512M"], "-smp": ["1"],
        "-display": ["none"], "-monitor": ["none"], "-vga": ["none"],
        "-chardev": [f"socket,id=seyrix-serial,host=127.0.0.1,port={launch.get('serial_endpoint', {}).get('port')},server=on,wait=off"],
        "-serial": ["chardev:seyrix-serial"],
        "-qmp": [f"tcp:127.0.0.1:{launch.get('qmp_endpoint', {}).get('port')},server=on,wait=off"],
        "-L": [launch.get("qemu_share", "")],
        "-bios": [launch.get("firmware", {}).get("bios", {}).get("path", "")],
        "-cdrom": [launch.get("production_iso", {}).get("path", "")],
        "-boot": ["order=d,strict=on"],
        "-device": expected_devices,
        "-fw_cfg": [
            "name=opt/org.seyrix/virtio-gpu/enable,string=1",
            f"name=opt/org.seyrix/virtio-gpu/run-id,string={launch.get('run_id', '')}",
            f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}",
        ] + ([f"name=opt/org.seyrix/virtio-gpu/authorization-scope,string={scope_value}"]
             if scope_value else []),
        "-trace": [f"events={launch.get('trace_event_file', '')}",
                   f"file={launch.get('trace_file', '')}"],
    }
    flag_options = {"-no-user-config", "-nodefaults", "-no-reboot", "-no-shutdown", "-S"}
    parsed: dict[str, list[str]] = {}
    index = 1
    while index < len(argv):
        token = argv[index]
        if not token.startswith("-") or "=" in token or token not in expected_options | {x: [] for x in flag_options}:
            raise AuthorizationError(f"QEMU option is not in the strict pinned argv grammar: {token!r}")
        if token in flag_options:
            parsed.setdefault(token, []).append("")
            index += 1
            continue
        if index + 1 >= len(argv) or argv[index + 1].startswith("-"):
            raise AuthorizationError(f"QEMU option {token} is missing its separate value")
        parsed.setdefault(token, []).append(argv[index + 1])
        index += 2
    required_options = set(expected_options) | flag_options
    if set(parsed) != required_options:
        raise AuthorizationError("QEMU argv omitted or added a pinned-profile option")
    for option, expected in expected_options.items():
        if parsed.get(option) != expected:
            raise AuthorizationError(f"QEMU option {option} differs from the pinned profile")
    if any(parsed.get(flag) != [""] for flag in flag_options):
        raise AuthorizationError("QEMU default-device or pre-vCPU isolation flags are malformed")
    for option in DETERMINISTIC_OPTIONS:
        if any(value == option or value.startswith(option + "=") for value in argv):
            raise AuthorizationError(f"deterministic or replay option {option} is forbidden")
    if any(value in {"-drive", "-blockdev", "-incoming", "-enable-kvm", "-accel=kvm"} for value in argv):
        raise AuthorizationError("disk, migration, or hardware-accelerator options are outside the profile")
    if launch.get("passthrough") is not False or launch.get("host_gpu_acceleration") is not False or \
       launch.get("automatic_devices_disabled") is not True:
        raise AuthorizationError("passthrough, host GPU acceleration, or automatic devices are enabled")
    run_id = launch.get("run_id", "")
    fw_cfg = option_values(argv, "-fw_cfg")
    expected_fw_cfg = {
        "name=opt/org.seyrix/virtio-gpu/enable,string=1",
        f"name=opt/org.seyrix/virtio-gpu/run-id,string={run_id}",
        f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}",
    }
    if scope_value:
        expected_fw_cfg.add(f"name=opt/org.seyrix/virtio-gpu/authorization-scope,string={scope_value}")
    if set(fw_cfg) != expected_fw_cfg or len(fw_cfg) != len(expected_fw_cfg):
        raise AuthorizationError("fw_cfg activation, run identity, or profile differs from the supported grant scope")
    qmp_endpoint = launch.get("qmp_endpoint", {})
    if qmp_endpoint.get("host") != "127.0.0.1":
        raise AuthorizationError("QMP is not bound to the verifier's loopback endpoint")
    serial_errors: list[str] = []
    phase9g5c._check_serial_channel(launch, serial_errors)
    if serial_errors:
        raise AuthorizationError("; ".join(serial_errors))


def launch_fixture(authorization_scope_name: str = "init-only-v1") -> dict[str, Any]:
    """Supported-argv fixture for deterministic host verifier rejection tests."""
    share = r"C:\qemu\share"
    bios = share + r"\bios-256k.bin"
    rom = share + r"\vgabios-stdvga.bin"
    iso = r"C:\seyrix\build\seyrix.iso"
    run_id = "0123456789abcdef0123456789abcdef"
    serial_port, qmp_port = 50001, 50002
    trace_events = r"C:\tmp\events.txt"
    trace_file = r"C:\tmp\qemu-trace.log"
    argv = ["qemu.exe", "-machine", phase9g5b.PINNED_MACHINE, "-accel", "tcg,thread=single",
            "-cpu", "qemu64,+rdrand", "-m", "512M", "-smp", "1", "-no-user-config", "-nodefaults",
            "-display", "none", "-monitor", "none", "-vga", "none", "-no-reboot", "-no-shutdown", "-S",
            "-chardev", f"socket,id=seyrix-serial,host=127.0.0.1,port={serial_port},server=on,wait=off",
            "-serial", "chardev:seyrix-serial", "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off",
            "-L", share, "-bios", bios, "-cdrom", iso, "-boot", "order=d,strict=on",
            "-device", f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile={rom}",
            "-device", TWO_OUTPUT_GPU_DEVICE if authorization_scope_name == "two-output-v3" else GPU_DEVICE,
            "-fw_cfg", "name=opt/org.seyrix/virtio-gpu/enable,string=1",
            "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/run-id,string={run_id}",
            "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}",
            "-trace", f"events={trace_events}", "-trace", f"file={trace_file}"]
    if authorization_scope_name != "init-only-v1":
        _protocol, _operation, _name, scope_value = authorization_scope(
            {"authorization_scope": authorization_scope_name})
        argv[-2:-2] = ["-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/authorization-scope,string={scope_value}"]
    return {
        "profile": PROFILE_ID, "firmware_mode": "BIOS", "machine": phase9g5b.PINNED_MACHINE,
        "acceleration": "tcg,thread=single", "qemu_binary": {"path": "qemu.exe", "sha256": phase9g5b.PINNED_QEMU_SHA256},
        "qemu_version": {"version": phase9g5b.PINNED_QEMU_VERSION,
                         "package": phase9g5b.PINNED_QEMU_PACKAGE},
        "firmware": {"bios": {"path": bios}, "standard_vga_option_rom": {"path": rom}},
        "production_iso": {"path": iso}, "qemu_share": share, "run_id": run_id,
        "authorization_scope": authorization_scope_name,
        "trace_event_file": trace_events, "trace_file": trace_file,
        "automatic_devices_disabled": True, "passthrough": False, "host_gpu_acceleration": False,
        "qmp_endpoint": {"host": "127.0.0.1", "port": qmp_port},
        "serial_endpoint": {"host": "127.0.0.1", "port": serial_port,
                             "server": "qemu", "client": "verifier"},
        "argv": argv,
    }


def _read_verified_file_record(record: dict[str, Any], label: str,
                               expected_sha256: str | None = None) -> tuple[Path, bytes]:
    path = Path(record.get("path", "")).resolve(strict=True)
    if not path.is_file():
        raise AuthorizationError(f"{label} is not a file")
    before = path.stat()
    content = path.read_bytes()
    after = path.stat()
    if (before.st_size != after.st_size or before.st_mtime_ns != after.st_mtime_ns or
            record.get("size") != len(content) or record.get("sha256") != digest_bytes(content)):
        raise AuthorizationError(f"{label} changed after its launch identity was recorded")
    if expected_sha256 and record.get("sha256") != expected_sha256:
        raise AuthorizationError(f"{label} differs from the pinned profile")
    return path, content


def _verify_input_files(launch: dict[str, Any], saved: dict[str, bytes]) -> dict[str, Any]:
    qemu, _ = _read_verified_file_record(launch.get("qemu_binary", {}), "QEMU executable",
                                         phase9g5b.PINNED_QEMU_SHA256)
    bios, _ = _read_verified_file_record(launch.get("firmware", {}).get("bios", {}), "SeaBIOS", BIOS_SHA256)
    vga_rom, _ = _read_verified_file_record(launch.get("firmware", {}).get("standard_vga_option_rom", {}),
                                            "Standard VGA option ROM", VGA_ROM_SHA256)
    iso, _ = _read_verified_file_record(launch.get("production_iso", {}), "production ISO")
    marker, marker_bytes = _read_verified_file_record(launch.get("build_marker", {}), "production build marker")
    kernel_map, map_bytes = _read_verified_file_record(launch.get("kernel_map", {}), "production kernel map")
    argv = launch.get("argv", [])
    if not argv or Path(argv[0]).resolve(strict=True) != qemu:
        raise AuthorizationError("launched QEMU executable path differs from its hashed input")
    share = Path(launch.get("qemu_share", "")).resolve(strict=True)
    if bios != (share / "bios-256k.bin").resolve(strict=True) or \
       vga_rom != (share / "vgabios-stdvga.bin").resolve(strict=True):
        raise AuthorizationError("firmware files do not come from the pinned QEMU share directory")
    if saved.get("build-marker.json") != marker_bytes or saved.get("kernel.map") != map_bytes:
        raise AuthorizationError("saved build marker or kernel map differs from its production input")
    return {"qemu": qemu, "bios": bios, "vga_rom": vga_rom, "iso": iso,
            "build_marker": marker, "kernel_map": kernel_map}


def verify_pregrant_bundle(bundle: Path, *, allow_completed: bool = False) -> dict[str, Any]:
    """Independently verify every saved pre-grant evidence input before signing."""
    bundle = bundle.resolve(strict=True)
    evidence_path = bundle / "preauthorization-evidence.json"
    if not evidence_path.is_file():
        raise AuthorizationError("pre-authorization evidence bundle is missing")
    evidence_names = PREAUTH_FILES | {evidence_path.name}
    live_capture_names = {"guest-serial.log", "qemu.log", "qemu-trace.log"}
    expected_names = evidence_names if allow_completed else evidence_names | live_capture_names
    bundle_items = list(bundle.iterdir())
    if any(item.is_symlink() or not item.is_file() for item in bundle_items):
        raise AuthorizationError("pre-authorization bundle contains a symlink or nested directory")
    present_names = {item.name for item in bundle_items}
    if (not expected_names.issubset(present_names) or
            (not allow_completed and present_names != expected_names)):
        raise AuthorizationError("pre-authorization bundle contains an unaccounted file")
    snapshot = {name: (bundle / name).read_bytes() for name in sorted(expected_names)}
    if not allow_completed:
        live_trace = snapshot["qemu-trace.log"].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
        gate_trace = snapshot["qemu-trace-gate.log"].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
        if (snapshot["guest-serial.log"].replace(b"\r", b"") !=
                snapshot["guest-serial-pregate.log"] or
                snapshot["qemu.log"] != snapshot["qemu-log-pregate.txt"] or
                not live_trace.startswith(gate_trace)):
            raise AuthorizationError("live serial or QEMU logs do not contain the verified pre-grant snapshots")
    evidence_bytes = snapshot[evidence_path.name]
    evidence = json.loads(evidence_bytes.decode("utf-8"))
    if evidence.get("schema") != SCHEMA or evidence.get("status") != "PASS_EVIDENCE_ONLY":
        raise AuthorizationError("host verifier did not record a passing pre-grant verdict")
    recorded_files = evidence.get("evidence_files")
    if not isinstance(recorded_files, dict) or set(recorded_files) != PREAUTH_FILES:
        raise AuthorizationError("pre-authorization bundle file set is incomplete or ambiguous")
    for name, expected_digest in recorded_files.items():
        if not SHA256_RE.fullmatch(expected_digest) or digest_bytes(snapshot[name]) != expected_digest:
            raise AuthorizationError(f"pre-authorization evidence hash mismatch: {name}")

    launch = json.loads(snapshot["launch-preauthorization.json"].decode("utf-8"))
    protocol_version, operation, operation_name, _scope_value = authorization_scope(launch)
    run_id = launch.get("run_id", "")
    if not RUN_ID_RE.fullmatch(run_id):
        raise AuthorizationError("fresh run identity is malformed")
    verify_supported_argv(launch)
    source_paths = _verify_input_files(launch, snapshot)
    marker = json.loads(snapshot["build-marker.json"].decode("utf-8"))
    if marker.get("production_virtio_gpu_linked") is not True or \
       marker.get("activation_default_off") is not True or \
       marker.get("active_gpu_initialization_requires_authenticated_grant") is not True or \
       marker.get("authorization_protocol_version") != 1 or \
       marker.get("authorization_signature") != "Ed25519 (RFC 8032), Monocypher 4.0.3 verifier" or \
       marker.get("authorization_transport") not in {
           "fixed 424-byte binary frame over loopback QEMU COM1 serial",
           AUTH_TRANSPORT_MARKER,
       } or \
       marker.get("guest_challenge_source") != "CPUID-gated RDRAND; pinned TCG profile rejects deterministic seed and replay options" or \
       marker.get("private_signing_key_in_image") is not False or \
       marker.get("public_verification_key_sha256") != PUBLIC_KEY_SHA256:
        raise AuthorizationError("production kernel build marker does not attest the pinned authenticated gate")
    if marker.get("secure_host_attestation_supported") is not True or \
       marker.get("explicit_opt_in_fails_closed") is not True:
        raise AuthorizationError("production build marker does not guarantee fail-closed authorization")
    supported_versions = marker.get("authorization_protocol_versions")
    if protocol_version == VERSION_SCOPED and (
        supported_versions not in ([VERSION_INIT_ONLY, VERSION_SCOPED],
                                   [VERSION_INIT_ONLY, VERSION_SCOPED, VERSION_TWO_OUTPUT]) or
        marker.get("authorization_protocol_v1_scope") != "virtio-gpu-initialization-only" or
        marker.get("authorization_protocol_v2_scopes") !=
        ["virtio-gpu-resource-2d", "virtio-gpu-scanout"]
    ):
        raise AuthorizationError("production build marker does not attest the separately scoped version-2 grants")
    if protocol_version == VERSION_TWO_OUTPUT and (
        supported_versions != [VERSION_INIT_ONLY, VERSION_SCOPED, VERSION_TWO_OUTPUT] or
        marker.get("authorization_protocol_v1_scope") != "virtio-gpu-initialization-only" or
        marker.get("authorization_protocol_v2_scopes") !=
        ["virtio-gpu-resource-2d", "virtio-gpu-scanout"] or
        marker.get("authorization_protocol_v3_scopes") !=
        ["virtio-gpu-two-output-discovery", "virtio-gpu-two-output"] or
        marker.get("authorization_transport") != AUTH_TRANSPORT_MARKER or
        marker.get("authorization_protocol_v3_max_age_ms") != 30000 or
        marker.get("authorization_protocol_v3_max_outputs") != 2 or
        marker.get("authorization_protocol_v3_per_output_bytes") != 16384 or
        marker.get("authorization_protocol_v3_aggregate_bytes") != 32768
    ):
        raise AuthorizationError("production build marker does not attest the bounded staged version-3 scope")
    map_text = snapshot["kernel.map"].decode("utf-8", errors="replace")
    if "crypto_ed25519_check" not in map_text or "vgpu_auth_verify_once" not in map_text:
        raise AuthorizationError("production kernel map omits the guest Ed25519 verifier")

    trace_events = [line for line in snapshot["virtio-gpu-trace-events.txt"].decode("ascii").splitlines() if line]
    if len(trace_events) != len(set(trace_events)) or \
       not (set(phase9g5b.REQUIRED_TRACE_EVENTS) | {"virtio_gpu_features"}) <= set(trace_events):
        raise AuthorizationError("pre-grant QEMU trace catalog lacks required reset and GPU coverage")
    qmp_initial = json.loads(snapshot["qmp-initial.json"].decode("utf-8"))
    qmp_gate = json.loads(snapshot["qmp-gate.json"].decode("utf-8"))
    serial = snapshot["guest-serial-pregate.log"].decode("utf-8", errors="replace")
    guest = phase9g5c.parse_guest_observations(serial)
    trace_pre = snapshot["qemu-trace-prelaunch.log"].decode("utf-8", errors="replace")
    trace_gate = snapshot["qemu-trace-gate.log"].decode("utf-8", errors="replace")
    qemu_log = snapshot["qemu-log-pregate.txt"].decode("utf-8", errors="replace")
    if re.search(r"(?im)^.*(?:\bfatal\b|\berror\b|failed to|could not|cannot open).*", qemu_log):
        raise AuthorizationError("QEMU stderr contains a pre-grant error or failed resource operation")
    proof = phase9g5c.verify_prepermit_gate(
        launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
        prelaunch_trace_text=trace_pre, gate_trace_text=trace_gate,
        guest=guest, expected_run_id=run_id, profile_id=PROFILE_ID,
        waiting_for_grant=True)
    if proof.get("status") != "PASS_EVIDENCE_ONLY":
        raise AuthorizationError("same-run BIOS/QEMU evidence did not pass independent verification")
    recorded_proof = json.loads(snapshot["ownership-proof.json"].decode("utf-8"))
    if recorded_proof != proof:
        raise AuthorizationError("saved ownership proof differs from independent recomputation")
    ready = guest.get("ready", [])
    if len(ready) != 1:
        raise AuthorizationError("guest did not provide exactly one fresh challenge and ownership record")
    challenge_hex = ready[0].get("challenge", "")
    if not re.fullmatch(r"[0-9a-f]{64}", challenge_hex):
        raise AuthorizationError("guest challenge is malformed")
    challenge_bytes = bytes.fromhex(challenge_hex)
    if len(set(challenge_bytes[i:i + 8] for i in range(0, 32, 8))) != 4:
        raise AuthorizationError("guest challenge did not contain four distinct RDRAND words")
    observed_pci_class = tuple(phase9g5c._marker_int(ready[0], key) for key in (
        "gpu_class", "gpu_subclass", "gpu_prog_if", "vga_class", "vga_subclass", "vga_prog_if"))
    if observed_pci_class != (0x03, 0x80, 0x00, 0x03, 0x00, 0x00):
        raise AuthorizationError("guest PCI class and subclass claims differ from the pinned profile")
    try:
        ready_version = int(ready[0].get("protocol_version", "0"), 0)
        ready_operation = int(ready[0].get("operation", "0"), 0)
    except ValueError as error:
        raise AuthorizationError("guest authorization scope fields are malformed") from error
    if ready_version != protocol_version or ready_operation != operation:
        raise AuthorizationError("guest challenge declares a different authorization version or operation")

    expected_fields = {
        "run_id": run_id,
        "profile_id": PROFILE_ID,
        "challenge": challenge_hex,
        "proof_sha256": proof["proof_sha256"],
        "qemu_sha256": phase9g5b.PINNED_QEMU_SHA256,
        "bios_sha256": BIOS_SHA256,
        "vga_rom_sha256": VGA_ROM_SHA256,
        "iso_sha256": launch["production_iso"]["sha256"],
        "build_marker_sha256": launch["build_marker"]["sha256"],
        "kernel_map_sha256": launch["kernel_map"]["sha256"],
    }
    for name, expected in expected_fields.items():
        if evidence.get(name) != expected:
            raise AuthorizationError(f"signed evidence context does not match its verified source: {name}")
    if evidence.get("launch_sha256") != digest_bytes(snapshot["launch-preauthorization.json"]):
        raise AuthorizationError("launch arguments are not bound to the pre-authorization bundle")
    if evidence.get("verifier_result") != "PASS" or \
       evidence.get("protocol_version") != protocol_version or \
       evidence.get("operation") != operation_name:
        raise AuthorizationError("pre-authorization verdict or permitted operation differs from the versioned scope")
    return {
        "bundle": bundle,
        "launch": launch,
        "guest": guest,
        "ready": ready[0],
        "proof": proof,
        "evidence": evidence,
        "evidence_sha256": digest_bytes(evidence_bytes),
        "paths": source_paths,
        "qmp_initial": qmp_initial,
        "qmp_gate": qmp_gate,
        "snapshot": snapshot,
    }


def claims_for_verified_bundle(verified: dict[str, Any]) -> dict[str, Any]:
    launch = verified["launch"]
    ready = verified["ready"]
    protocol_version, operation, _operation_name, _scope_value = authorization_scope(launch)
    claims = default_claims(bytes.fromhex(launch["run_id"]),
                            bytes.fromhex(ready["challenge"]),
                            iso_sha256=bytes.fromhex(launch["production_iso"]["sha256"]),
                            evidence_sha256=bytes.fromhex(verified["evidence_sha256"]))
    claims["protocol_version"] = protocol_version
    claims["operation"] = operation
    claims["gpu"].update({
        "class_code": int(ready["gpu_class"], 0),
        "subclass": int(ready["gpu_subclass"], 0),
        "prog_if": int(ready["gpu_prog_if"], 0),
        "bar1_base": int(ready["gpu_bar1"], 0),
        "bar1_size": int(ready["gpu_bar1_size"], 0),
        "bar4_base": int(ready["gpu_bar4"], 0),
        "bar4_size": int(ready["gpu_bar4_size"], 0),
        "command": int(ready["gpu_command"], 0),
    })
    claims["vga"].update({
        "class_code": int(ready["vga_class"], 0),
        "subclass": int(ready["vga_subclass"], 0),
        "prog_if": int(ready["vga_prog_if"], 0),
        "bar0_base": int(ready["vga_bar0"], 0),
        "bar0_size": int(ready["vga_bar0_size"], 0),
        "command": int(ready["vga_command"], 0),
    })
    claims["framebuffer"].update({
        "physical": int(ready["fb_base"], 0),
        "bytes": int(ready["fb_bytes"], 0),
        "width": int(ready["fb_width"], 0),
        "height": int(ready["fb_height"], 0),
        "pitch": int(ready["fb_pitch"], 0),
        "bpp": int(ready["fb_bpp"], 0),
        "selected_index": int(ready["fb_selected"], 0),
        "framebuffer_count": int(ready["fb_count"], 0),
        "mapping_stable": int(ready["fb_mapping_stable"], 0),
    })
    if protocol_version == VERSION_TWO_OUTPUT:
        claims = two_output_claims(claims, discovery=True)
    return claims


def issue_authorization(bundle: Path, signer: HostCrypto, *, age_ms: int = 0,
                        challenge_observed_at: float | None = None
                        ) -> tuple[bytes, dict[str, Any], dict[str, Any], int]:
    """Return a grant only after recomputing and accepting every saved pre-grant input."""
    verified = verify_pregrant_bundle(bundle)
    if signer.seed is None:
        raise AuthorizationError("host signing key was not loaded after evidence verification")
    public_key = signer.trusted_public_key()
    if digest_bytes(public_key) != PUBLIC_KEY_SHA256 or not signer.verify_public_pin():
        raise AuthorizationError("host private signing key does not match the guest-pinned public key")
    claims = claims_for_verified_bundle(verified)
    if claims["protocol_version"] == VERSION_TWO_OUTPUT and challenge_observed_at is not None:
        if not isinstance(challenge_observed_at, (int, float)) or isinstance(challenge_observed_at, bool):
            raise AuthorizationError("two-output discovery challenge start time is malformed")
        age_ms = int((time.monotonic() - challenge_observed_at) * 1000)
    if claims["protocol_version"] == VERSION_TWO_OUTPUT and (
        not isinstance(age_ms, int) or isinstance(age_ms, bool) or not 0 <= age_ms <= TWO_OUTPUT_MAX_AGE_MS
    ):
        raise AuthorizationError("two-output discovery grant is outside the 30-second host freshness window")
    frame = signer.sign_frame(claims)
    verifier_age_ms = age_ms
    if claims["protocol_version"] == VERSION_TWO_OUTPUT and challenge_observed_at is not None:
        verifier_age_ms = int((time.monotonic() - challenge_observed_at) * 1000)
        if not 0 <= verifier_age_ms <= TWO_OUTPUT_MAX_AGE_MS:
            raise AuthorizationError("two-output discovery grant expired before host verification")
    accepted, error = signer.verify_frame(frame, claims, age_ms=verifier_age_ms)
    expected_frame_bytes = TWO_OUTPUT_FRAME_BYTES if claims["protocol_version"] == VERSION_TWO_OUTPUT else FRAME_BYTES
    if len(frame) != expected_frame_bytes or not accepted or error != 0:
        raise AuthorizationError(f"host-signed grant failed the guest verifier ({error})")
    return frame, claims, verified, age_ms


def two_output_mutation_claims(
        verified: dict[str, Any], *, preflight_inputs: dict[str, Any], age_ms: int
        ) -> tuple[dict[str, Any], dict[str, Any], dict[str, Any]]:
    """Derive op-5 claims only from independently revalidated preflight inputs."""
    if not isinstance(age_ms, int) or isinstance(age_ms, bool) or \
       not 0 <= age_ms <= TWO_OUTPUT_MAX_AGE_MS:
        raise AuthorizationError("two-output mutation grant is outside the 30-second host freshness window")
    launch = verified.get("launch")
    ready = verified.get("ready")
    if not isinstance(launch, dict) or not isinstance(ready, dict) or \
       launch.get("authorization_scope") != "two-output-v3" or \
       verified.get("evidence", {}).get("iso_sha256") != launch.get("production_iso", {}).get("sha256"):
        raise AuthorizationError("stage-2 signing lacks the verified two-output launch and exact production artifact")
    if preflight_inputs.get("launch") != launch:
        raise AuthorizationError("stage-2 preflight launch differs from the independently verified stage-1 launch")
    try:
        preflight = verify_two_output_preflight(
            **preflight_inputs,
            expected_stage1_evidence_sha256=verified.get("evidence_sha256"))
    except Exception as error:
        raise AuthorizationError(f"read-only two-output host preflight rejected the stage-2 grant: {error}") from error
    if preflight.get("status") != "PASS_TWO_OUTPUT_PREFLIGHT" or \
       preflight.get("run_id") != launch.get("run_id") or \
       preflight.get("profile_id") != PROFILE_ID or \
       preflight.get("challenge") != ready.get("challenge") or \
       preflight.get("gpu_bdf") != "0000:00:03.0" or \
       preflight.get("max_outputs") != 2 or preflight.get("scanout_ids") != [0, 1] or \
       preflight.get("edid_valid_mask") != 3 or \
       preflight.get("stage1_evidence_sha256") != verified.get("evidence_sha256") or \
       preflight.get("standard_vga_pixels_unchanged") is not True or \
       preflight.get("resource_or_scanout_mutations_before_grant") != 0:
        raise AuthorizationError("stage-2 preflight evidence is not bound to this guest run, challenge, and device")
    outputs = preflight.get("outputs")
    if not isinstance(outputs, list) or len(outputs) != 2 or \
       [item.get("scanout_id") for item in outputs] != [0, 1]:
        raise AuthorizationError("stage-2 preflight does not contain exactly scanouts 0 and 1")
    modes = [{name: item[name] for name in ("x", "y", "width", "height")}
             for item in outputs]
    base = claims_for_verified_bundle(verified)
    mutation = two_output_claims(base, mode0=modes[0], mode1=modes[1])
    stage2_evidence = {
        "schema": SCHEMA,
        "run_id": launch["run_id"],
        "challenge": ready["challenge"],
        "profile_id": PROFILE_ID,
        "iso_sha256": launch["production_iso"]["sha256"],
        "build_marker_sha256": launch["build_marker"]["sha256"],
        "kernel_map_sha256": launch["kernel_map"]["sha256"],
        "stage1_evidence_sha256": verified["evidence_sha256"],
        "stage2_host_age_ms": age_ms,
        "stage2_age_origin": "host-monotonic-after-SEYRIX_GPU_STAGE2_WAIT",
        "two_output_preflight": preflight,
    }
    stage2_evidence_sha256 = digest_bytes(canonical_json(stage2_evidence))
    mutation["evidence_sha256"] = bytes.fromhex(stage2_evidence_sha256)
    return mutation, preflight, stage2_evidence


def issue_two_output_mutation_authorization(
        verified: dict[str, Any], signer: HostCrypto, *,
        preflight_inputs: dict[str, Any], age_ms: int | None = None,
        stage2_wait_observed_at: float | None = None
        ) -> tuple[bytes, dict[str, Any], dict[str, Any], dict[str, Any]]:
    """Verify fresh read-only host observations, then sign the bounded stage-2 grant.

    The guest challenge has no trusted wall clock. In the runner path, the host
    measures freshness from receipt of ``SEYRIX_GPU_STAGE2_WAIT`` through signing
    and host verification. The guest independently checks its monotonic challenge
    age when it receives the frame and again at each command boundary.
    """
    if (age_ms is None) == (stage2_wait_observed_at is None):
        raise AuthorizationError("provide exactly one host age or stage-2 wait observation time")
    if stage2_wait_observed_at is not None and (
        not isinstance(stage2_wait_observed_at, (int, float)) or
        isinstance(stage2_wait_observed_at, bool)
    ):
        raise AuthorizationError("stage-2 wait observation time is malformed")
    provisional_age_ms = age_ms if age_ms is not None else 0
    if not isinstance(provisional_age_ms, int) or isinstance(provisional_age_ms, bool) or \
       not 0 <= provisional_age_ms <= TWO_OUTPUT_MAX_AGE_MS:
        raise AuthorizationError("two-output mutation grant is outside the 30-second host freshness window")
    mutation, preflight, stage2_evidence = two_output_mutation_claims(
        verified, preflight_inputs=preflight_inputs, age_ms=provisional_age_ms)
    if signer.seed is None or digest_bytes(signer.trusted_public_key()) != PUBLIC_KEY_SHA256 or \
       not signer.verify_public_pin():
        raise AuthorizationError("host signing key does not match the guest-pinned v3 verifier key")
    if stage2_wait_observed_at is not None:
        age_ms = int((time.monotonic() - stage2_wait_observed_at) * 1000)
    if not isinstance(age_ms, int) or isinstance(age_ms, bool) or not 0 <= age_ms <= TWO_OUTPUT_MAX_AGE_MS:
        raise AuthorizationError("two-output mutation grant is outside the 30-second host freshness window")
    stage2_evidence["stage2_host_age_ms"] = age_ms
    stage2_evidence["stage2_age_origin"] = "host-monotonic-after-SEYRIX_GPU_STAGE2_WAIT"
    mutation["evidence_sha256"] = bytes.fromhex(digest_bytes(canonical_json(stage2_evidence)))
    frame = signer.sign_frame(mutation)
    verifier_age_ms = age_ms
    if stage2_wait_observed_at is not None:
        verifier_age_ms = int((time.monotonic() - stage2_wait_observed_at) * 1000)
    if not 0 <= verifier_age_ms <= TWO_OUTPUT_MAX_AGE_MS:
        raise AuthorizationError("two-output mutation grant expired before host verification")
    accepted, error = signer.verify_frame(frame, mutation, age_ms=verifier_age_ms)
    if len(frame) != TWO_OUTPUT_FRAME_BYTES or not accepted or error != 0:
        raise AuthorizationError(f"host-signed stage-2 grant failed the guest verifier ({error})")
    return frame, mutation, preflight, stage2_evidence


def _write_pregrant_evidence(bundle: Path, launch: dict[str, Any], qmp_initial: dict[str, Any],
                             qmp_gate: dict[str, Any], prelaunch: str, gate_trace: str,
                             guest_serial: str, proof: dict[str, Any]) -> dict[str, Any]:
    phase9g5c.write_json(bundle / "launch-preauthorization.json", launch)
    phase9g5c.write_json(bundle / "qmp-initial.json", qmp_initial)
    phase9g5c.write_json(bundle / "qmp-gate.json", qmp_gate)
    (bundle / "guest-serial-pregate.log").write_bytes(guest_serial.encode("utf-8"))
    (bundle / "qemu-trace-prelaunch.log").write_bytes(prelaunch.encode("utf-8"))
    (bundle / "qemu-trace-gate.log").write_bytes(gate_trace.encode("utf-8"))
    (bundle / "qemu-log-pregate.txt").write_bytes((bundle / "qemu.log").read_bytes())
    phase9g5c.write_json(bundle / "ownership-proof.json", proof)
    files = {name: digest_file(bundle / name) for name in sorted(PREAUTH_FILES)}
    guest = phase9g5c.parse_guest_observations(guest_serial)
    ready = guest["ready"][0]
    protocol_version, _operation, operation_name, _scope_value = authorization_scope(launch)
    evidence = {
        "schema": SCHEMA,
        "status": proof["status"],
        "run_id": launch["run_id"],
        "profile_id": PROFILE_ID,
        "challenge": ready["challenge"],
        "proof_sha256": proof["proof_sha256"],
        "qemu_sha256": launch["qemu_binary"]["sha256"],
        "bios_sha256": launch["firmware"]["bios"]["sha256"],
        "vga_rom_sha256": launch["firmware"]["standard_vga_option_rom"]["sha256"],
        "iso_sha256": launch["production_iso"]["sha256"],
        "build_marker_sha256": launch["build_marker"]["sha256"],
        "kernel_map_sha256": launch["kernel_map"]["sha256"],
        "launch_sha256": digest_file(bundle / "launch-preauthorization.json"),
        "evidence_files": files,
        "verifier_result": "PASS",
        "protocol_version": protocol_version,
        "operation": operation_name,
    }
    encoded = canonical_json(evidence)
    (bundle / "preauthorization-evidence.json").write_bytes(encoded)
    evidence["evidence_sha256"] = digest_bytes(encoded)
    return evidence


def _wait_for_ready(process: subprocess.Popen[bytes], serial_path: Path,
                    run_id: str, timeout: float) -> str:
    marker = f"SEYRIX_GPU_GATE_READY run_id={run_id} "
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        serial = phase9g5b.read_text(serial_path).replace("\r", "")
        lines = serial.splitlines(keepends=True)
        if any(line.startswith(marker) and line.endswith("\n") for line in lines):
            return serial
        if "SEYRIX PANIC:" in serial or "SEYRIX_GPU_GATE_BLOCKED" in serial:
            raise RuntimeError("guest failed before producing the authenticated ownership challenge:\n" + serial)
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited before the guest challenge (status {process.returncode})\n{serial}")
        time.sleep(0.05)
    raise TimeoutError(f"timed out waiting for the fresh guest challenge:\n{phase9g5b.read_text(serial_path)}")


def _wait_for_gate_result(process: subprocess.Popen[bytes], serial_path: Path,
                          run_id: str, scenario: str, timeout: float) -> str:
    if scenario == "authorized":
        marker = f"SEYRIX_GPU_GATE_RESULT run_id={run_id} status=ACTIVE"
        serial = phase9g5c._wait_for_serial(process, serial_path, marker, timeout)
    elif scenario == "forged-signature":
        marker = f"SEYRIX_GPU_GATE_BLOCKED run_id={run_id} reason=signature"
        serial = phase9g5c._wait_for_serial(process, serial_path, marker, timeout)
    elif scenario == "authorization-timeout":
        marker = f"SEYRIX_GPU_GATE_BLOCKED run_id={run_id} reason=length"
        serial = phase9g5c._wait_for_serial(process, serial_path, marker, timeout)
    else:
        raise AuthorizationError(f"unsupported grant scenario: {scenario}")
    return phase9g5c._wait_for_owned_guest(process, serial_path, timeout,
                                            allow_blocked_record=True)


def _gpu_mmio_ranges(qmp_gate: dict[str, Any]) -> dict[int, tuple[int, int]]:
    devices = phase9g5c._qmp_devices(qmp_gate)
    gpu = [device for device in devices if device.get("qdev_id") == "seyrix-virtio-gpu"]
    if len(gpu) != 1 or gpu[0].get("bdf") != "0000:00:03.0":
        raise AuthorizationError("gate QMP evidence does not identify the pinned VirtIO-GPU")
    ranges: dict[int, tuple[int, int]] = {}
    for region in gpu[0].get("regions", []):
        bar = region.get("bar")
        address = region.get("address")
        size = region.get("size")
        if bar not in {1, 4}:
            continue
        if region.get("type") != "memory" or not isinstance(address, int) or \
           not isinstance(size, int) or address <= 0 or size <= 0:
            raise AuthorizationError(f"gate QMP evidence has an invalid GPU BAR{bar} extent")
        ranges[bar] = (address, address + size)
    if set(ranges) != {1, 4}:
        raise AuthorizationError("gate QMP evidence does not contain both GPU BAR1 and BAR4 extents")
    return ranges


def _verify_separate_output_devices(snapshot: dict[str, Any]) -> None:
    devices = phase9g5c._qmp_devices(snapshot)
    vga = [device for device in devices if device.get("qdev_id") == "seyrix-standard-vga"]
    gpu = [device for device in devices if device.get("qdev_id") == "seyrix-virtio-gpu"]
    if len(vga) != 1 or vga[0].get("bdf") != "0000:00:02.0" or \
       len(gpu) != 1 or gpu[0].get("bdf") != "0000:00:03.0":
        raise AuthorizationError("QMP does not expose distinct Standard VGA and VirtIO-GPU PCI outputs")


def _png_facts(path: Path, device: str) -> dict[str, Any]:
    if not path.is_file() or path.stat().st_size < 32:
        raise AuthorizationError(f"QMP produced no usable {device} output screenshot")
    raw = path.read_bytes()
    if raw[:8] != b"\x89PNG\r\n\x1a\n":
        raise AuthorizationError(f"QMP screenshot for {device} is not a PNG image")
    try:
        from PIL import Image
        with Image.open(path) as image_file:
            image_file.load()
            width, height = image_file.size
            rgb = image_file.convert("RGB")
            pixel_bytes = rgb.tobytes()
            samples = {
                "top_left": list(rgb.getpixel((min(16, width - 1), min(16, height - 1)))),
                "top_right": list(rgb.getpixel((min(48, width - 1), min(16, height - 1)))),
                "bottom_left": list(rgb.getpixel((min(16, width - 1), min(48, height - 1)))),
                "bottom_right": list(rgb.getpixel((min(48, width - 1), min(48, height - 1)))),
            }
    except Exception as error:
        raise AuthorizationError(f"cannot decode QMP screenshot for {device}: {error}") from error
    if width <= 48 or height <= 48:
        raise AuthorizationError(f"QMP screenshot for {device} is too small for separate output verification")
    return {"device": device, "path": path.name, "sha256": digest_bytes(raw),
            "width": width, "height": height, "pixels_sha256": digest_bytes(pixel_bytes),
            "samples_rgb": samples}


def _qmp_screendump(qmp: Any, path: Path, device: str) -> dict[str, Any]:
    result = qmp.command("screendump", {
        "filename": str(path), "device": device, "head": 0, "format": "png"
    })
    facts = _png_facts(path, device)
    facts["qmp_result"] = result
    return facts


def _qmp_preflight_capture(qmp: Any, path: Path, *, run_id: str,
                           device: str, head: int) -> dict[str, Any]:
    result = qmp.command("screendump", {
        "filename": str(path), "device": device, "head": head, "format": "png"
    })
    raw = path.read_bytes()
    if len(raw) < 32 or raw[:8] != b"\x89PNG\r\n\x1a\n":
        raise AuthorizationError(f"QMP preflight produced an invalid PNG for {device} head {head}")
    return {"run_id": run_id, "device": device, "head": head,
            "format": "png", "png": raw, "qmp_result": result}


def _qmp_screendump_head(qmp: Any, path: Path, *, device: str,
                         head: int) -> dict[str, Any]:
    result = qmp.command("screendump", {
        "filename": str(path), "device": device, "head": head, "format": "png"
    })
    facts = _png_facts(path, device)
    facts["head"] = head
    facts["qmp_result"] = result
    return facts


def _verify_test_pattern(metadata: dict[str, Any], *, rotated: bool = False) -> None:
    expected = ({
        "top_left": (0, 0, 255), "top_right": (255, 255, 255),
        "bottom_left": (255, 0, 0), "bottom_right": (0, 255, 0),
    } if rotated else {
        "top_left": (255, 0, 0), "top_right": (0, 255, 0),
        "bottom_left": (0, 0, 255), "bottom_right": (255, 255, 255),
    })
    for key, expected_rgb in expected.items():
        actual = tuple(metadata["samples_rgb"][key])
        if any(abs(left - right) > 8 for left, right in zip(actual, expected_rgb)):
            raise AuthorizationError(f"VirtIO-GPU screenshot does not show the known {key} test-pattern color: {actual}")


def _verify_two_output_present_captures(screens: dict[str, dict[str, Any]],
                                        preflight: dict[str, Any]) -> None:
    required = {"standard_vga_present", "virtio_gpu_head_0_present",
                "virtio_gpu_head_1_present"}
    if not isinstance(screens, dict) or set(screens) not in (
            required, required | {"standard_vga_complete"}):
        raise AuthorizationError("two-output presentation did not capture both heads and Standard VGA")
    if not isinstance(preflight, dict):
        raise AuthorizationError("two-output presentation has no verified preflight evidence")
    modes = preflight.get("outputs")
    if not isinstance(modes, list) or len(modes) != 2:
        raise AuthorizationError("two-output preflight did not provide both signed mode geometries")
    for index, mode in enumerate(modes):
        if not isinstance(mode, dict) or mode.get("scanout_id") != index or \
           mode.get("enabled") != 1 or not isinstance(mode.get("width"), int) or \
           isinstance(mode.get("width"), bool) or not isinstance(mode.get("height"), int) or \
           isinstance(mode.get("height"), bool) or mode["width"] <= 0 or mode["height"] <= 0:
            raise AuthorizationError(f"signed preflight mode geometry for scanout {index} is malformed")
        screen = screens[f"virtio_gpu_head_{index}_present"]
        if screen.get("head") != index or screen.get("device") != "seyrix-virtio-gpu" or \
           (screen.get("width"), screen.get("height")) != (64, 64):
            raise AuthorizationError(f"QMP presentation capture for scanout {index} is not the bounded 64x64 resource surface")
        _verify_test_pattern(screen, rotated=bool(index))
    baseline = preflight.get("standard_vga_baseline")
    standard = screens["standard_vga_present"]
    if not isinstance(baseline, dict) or \
       (standard.get("width"), standard.get("height"), standard.get("pixels_sha256")) != (
           baseline.get("width"), baseline.get("height"), baseline.get("pixels_sha256")):
        raise AuthorizationError("Standard VGA pixels changed while both VirtIO-GPU heads were presented")
    if "standard_vga_complete" in screens:
        complete = screens["standard_vga_complete"]
        if (complete.get("width"), complete.get("height"), complete.get("pixels_sha256")) != (
                baseline.get("width"), baseline.get("height"), baseline.get("pixels_sha256")):
            raise AuthorizationError("Standard VGA pixels changed during two-output cleanup")


def _capture_two_output_present_screens(
        qmp: Any, bundle: Path, preflight: dict[str, Any]
        ) -> tuple[dict[str, dict[str, Any]], Exception | None]:
    """Attempt every required capture before returning to the cleanup handshake."""
    screens: dict[str, dict[str, Any]] = {}
    capture_errors: list[str] = []
    captures = (
        ("standard_vga_present", "standard-vga-two-output-present.png",
         "seyrix-standard-vga", 0),
        ("virtio_gpu_head_0_present", "virtio-gpu-head-0-present.png",
         "seyrix-virtio-gpu", 0),
        ("virtio_gpu_head_1_present", "virtio-gpu-head-1-present.png",
         "seyrix-virtio-gpu", 1),
    )
    for key, filename, device, head in captures:
        try:
            screens[key] = _qmp_screendump_head(
                qmp, bundle / filename, device=device, head=head)
        except Exception as error:
            capture_errors.append(f"{key}: {type(error).__name__}: {error}")

    if capture_errors:
        return screens, AuthorizationError(
            "required presentation capture failed: " + "; ".join(capture_errors))
    try:
        _verify_two_output_present_captures(screens, preflight)
    except Exception as error:
        return screens, error
    return screens, None


def _screen_record(facts: dict[str, Any]) -> dict[str, Any]:
    return {key: facts[key] for key in (
        "device", "head", "path", "sha256", "width", "height", "pixels_sha256", "samples_rgb")}


def _wait_for_two_output_marker(process: subprocess.Popen[bytes], serial_path: Path,
                                marker: str, timeout: float) -> str:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        serial = phase9g5b.read_text(serial_path).replace("\r", "")
        if marker in serial:
            return serial
        failed = [line for line in serial.splitlines()
                  if line.startswith("SEYRIX_GPU_TWO_OUTPUT_FAILED ")]
        if failed:
            raise AuthorizationError("guest reported a bounded two-output execution failure: " + failed[-1])
        if "SEYRIX PANIC:" in serial:
            raise AuthorizationError("guest panicked during bounded two-output execution")
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited before {marker!r} (status {process.returncode})\n{serial}")
        time.sleep(0.05)
    raise TimeoutError(f"timed out waiting for {marker!r}; guest serial:\n{phase9g5b.read_text(serial_path)}")


def _verify_active_qmp_state(qmp_gate: dict[str, Any], qmp_live: dict[str, Any],
                             qmp_final: dict[str, Any]) -> None:
    gate_devices = phase9g5c._qmp_devices(qmp_gate)
    for label, snapshot in (("live", qmp_live), ("final", qmp_final)):
        if phase9g5c._qmp_devices(snapshot) != gate_devices:
            raise AuthorizationError(f"authorized {label} QMP PCI topology/resources changed after the gate")
    if qmp_live.get("query-status", {}).get("running") is not True:
        raise AuthorizationError("authorized live QMP snapshot was not captured while the guest was running")
    if qmp_final.get("query-status", {}).get("running") is not False or \
       qmp_final.get("query-status", {}).get("status") not in {"paused", "prelaunch"}:
        raise AuthorizationError("authorized final QMP snapshot was not captured after the guest was stopped")

    status = qmp_live.get("query-virtio-status")
    if not isinstance(status, dict) or status.get("name") != "virtio-gpu" or \
       status.get("started") is not True or status.get("vhost-started") is not False:
        raise AuthorizationError("authorized live QMP status does not show the pinned VirtIO-GPU started without vhost")
    guest_features = status.get("guest-features")
    if not isinstance(guest_features, dict) or \
       not isinstance(guest_features.get("transports"), list) or not guest_features["transports"] or \
       not isinstance(guest_features.get("dev-features"), list) or not guest_features["dev-features"]:
        raise AuthorizationError("authorized live QMP snapshot lacks negotiated transport and GPU features")
    device_status = status.get("status")
    statuses = device_status.get("statuses") if isinstance(device_status, dict) else None
    status_names = set()
    if isinstance(statuses, list) and all(isinstance(value, str) for value in statuses):
        status_names = {
            value.partition(":")[0][len("VIRTIO_CONFIG_S_"):]
            for value in statuses if value.startswith("VIRTIO_CONFIG_S_")
        }
    if not {"ACKNOWLEDGE", "DRIVER", "FEATURES_OK", "DRIVER_OK"} <= status_names:
        raise AuthorizationError("authorized live QMP snapshot lacks successful VirtIO driver status")

    queues = qmp_live.get("query-virtio-queues")
    if not isinstance(queues, list) or len(queues) != 2:
        raise AuthorizationError("authorized live QMP snapshot has incomplete VirtIO-GPU queue evidence")
    control_queue = queues[0].get("return", queues[0]) if isinstance(queues[0], dict) else None
    if not isinstance(control_queue, dict) or control_queue.get("queue-index") != 0 or \
       any(not isinstance(control_queue.get(field), int) or control_queue[field] <= 0
           for field in ("vring-desc", "vring-avail", "vring-used")):
        raise AuthorizationError("authorized live QMP snapshot does not show a configured control queue")


def _verify_two_output_marker_order(guest_serial: str) -> None:
    marker_order = (
        "SEYRIX_GPU_GATE_PERMIT_ACCEPTED",
        "SEYRIX_GPU_OUTPUTS_READY",
        "SEYRIX_GPU_STAGE2_WAIT",
        "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED",
        "SEYRIX_GPU_TWO_OUTPUT_ARMED",
    )
    normalized_lines = guest_serial.replace("\r", "").splitlines()
    positions: list[int] = []
    for marker in marker_order:
        matches = [index for index, line in enumerate(normalized_lines)
                   if line.startswith(marker + " ")]
        if len(matches) != 1:
            raise AuthorizationError(f"guest transcript does not contain exactly one {marker} marker")
        positions.append(matches[0])
    if positions != sorted(positions):
        raise AuthorizationError("guest stage-2 acceptance and armed markers are out of order")


def _verify_two_output_command_allowlist(commands: list[str]) -> None:
    expected = [
        "virtio_gpu_cmd_get_display_info",
        "virtio_gpu_cmd_get_edid scanout 0",
        "virtio_gpu_cmd_get_edid scanout 1",
    ] * 2
    if commands != expected:
        raise AuthorizationError("two-output preparation issued a command outside the two permitted read-only display-info/EDID passes")


def _verify_authorized_trace(scenario: str, gate_trace: str, full_trace: str,
                             qmp_gate: dict[str, Any], qmp_live: dict[str, Any],
                             scope_name: str = "init-only-v1") -> None:
    gate_lines = gate_trace.splitlines()
    full_lines = full_trace.splitlines()
    if full_lines[:len(gate_lines)] != gate_lines:
        raise AuthorizationError("full QEMU trace does not preserve the captured pre-grant prefix")
    after = full_lines[len(gate_lines):]
    gpu_config = re.compile(r"^pci_cfg_write virtio-gpu-pci(?:\s|$)")
    vga_config = re.compile(r"^pci_cfg_write VGA(?:\s|$)")
    mapping_pattern = re.compile(
        r"^pci_update_mappings_(add|del) (\S+) ([0-9a-fA-F]{2}:[0-9a-fA-F]{2}\.[0-7]) "
        r"(\d+),0x([0-9a-fA-F]+)\+0x([0-9a-fA-F]+)$"
    )
    gpu_ranges = _gpu_mmio_ranges(qmp_gate)
    gpu_mmio_writes: dict[int, list[str]] = {1: [], 4: []}
    for line in after:
        if not line.startswith("memory_region_ops_write "):
            continue
        address = re.search(r"\baddr 0x([0-9a-fA-F]+)", line)
        if address is None:
            raise AuthorizationError("QEMU emitted a malformed MMIO-write trace after the gate: " + line)
        physical = int(address.group(1), 16)
        for bar, (start, end) in gpu_ranges.items():
            if start <= physical < end:
                gpu_mmio_writes[bar].append(line)
    mapping_lines = [line for line in after if line.startswith("pci_update_mappings_")]
    gpu_mapping_events = []
    ownership_mapping_events = []
    for line in mapping_lines:
        match = mapping_pattern.fullmatch(line)
        if match is None:
            raise AuthorizationError("QEMU emitted a malformed PCI mapping event after the gate: " + line)
        action, qdev_name, bdf, _bar, _base, _size = match.groups()
        if qdev_name == "virtio-gpu-pci" or bdf.lower() in {"00:02.0", "00:03.0"}:
            ownership_mapping_events.append((action, qdev_name, bdf.lower(), line))
        if qdev_name == "virtio-gpu-pci" and bdf.lower() == "00:03.0":
            gpu_mapping_events.append((action, line))
    device_events = [line for line in after if line.startswith(("virtio_gpu_", "virtio_queue_notify",
                                                                 "virtio_pci_notify"))]
    queue_events = [line for line in after if line.startswith("virtio_queue_notify") or
                    line.startswith("virtio_pci_notify_write")]
    status_events = [line for line in after if line.startswith("virtio_set_status ")]
    unexpected_status_events = status_events
    if status_events and status_events[-1] == full_lines[-1] and \
       re.fullmatch(r"virtio_set_status vdev [0-9a-fA-F]+ val 0", status_events[-1]):
        # QMP stop produces one final zero-status callback in this pinned QEMU build.
        unexpected_status_events = status_events[:-1]
    if scenario in {"forged-signature", "authorization-timeout"}:
        if (any(gpu_config.match(line) for line in after) or
                any(vga_config.match(line) for line in after) or ownership_mapping_events or
                any(gpu_mmio_writes.values()) or device_events or unexpected_status_events):
            raise AuthorizationError("rejected or missing authorization caused a PCI write, BAR mapping, queue, or GPU command")
        if phase9g5c._qmp_devices(qmp_gate) != phase9g5c._qmp_devices(qmp_live):
            raise AuthorizationError("PCI topology/resources changed after the forged grant was rejected")
    else:
        if not any(gpu_config.match(line) for line in after) or \
           not any(vga_config.match(line) for line in after) or \
           not any(action == "add" for action, _line in gpu_mapping_events):
            raise AuthorizationError("authorized grant did not reach PCI resource recheck and GPU BAR mapping")
        negotiated_statuses = []
        for line in after:
            if not line.startswith("virtio_set_status "):
                continue
            match = re.fullmatch(r"virtio_set_status vdev [0-9a-fA-F]+ val (\d+)", line)
            if match is None:
                raise AuthorizationError("QEMU emitted a malformed VirtIO status trace after the gate: " + line)
            negotiated_statuses.append(int(match.group(1)))
        required_statuses = (1, 3, 11, 15)
        next_status = 0
        for status in negotiated_statuses:
            if next_status < len(required_statuses) and status == required_statuses[next_status]:
                next_status += 1
        if next_status != len(required_statuses):
            raise AuthorizationError("authorized grant did not negotiate VirtIO driver status after the gate")
        if not queue_events:
            raise AuthorizationError("authorized grant did not configure and notify a VirtIO queue after the gate")
        if not any(line.startswith("virtio_gpu_cmd_get_display_info") for line in after) or \
           not any(line.startswith("virtio_gpu_cmd_get_edid") for line in after):
            raise AuthorizationError("authorized grant did not issue the VirtIO-GPU display-info and EDID initialization commands")
        resource_commands = [line for line in after if line.startswith((
            "virtio_gpu_cmd_res_create_2d", "virtio_gpu_cmd_res_back_attach",
            "virtio_gpu_cmd_res_xfer_toh_2d", "virtio_gpu_cmd_res_flush",
            "virtio_gpu_cmd_res_back_detach", "virtio_gpu_cmd_res_unref"))]
        scanout_commands = [line for line in after if line.startswith("virtio_gpu_cmd_set_scanout")]
        if scope_name == "init-only-v1" and (resource_commands or scanout_commands):
            raise AuthorizationError("initialization-only authorization reached a 2D resource or scanout command")
        if scope_name == "resources-v2" and (
            not any(line.startswith("virtio_gpu_cmd_res_create_2d") for line in resource_commands) or
            not any(line.startswith("virtio_gpu_cmd_res_back_attach") for line in resource_commands) or
            not any(line.startswith("virtio_gpu_cmd_res_xfer_toh_2d") for line in resource_commands) or
            not any(line.startswith("virtio_gpu_cmd_res_flush") for line in resource_commands) or
            not any(line.startswith("virtio_gpu_cmd_res_back_detach") for line in resource_commands) or
            not any(line.startswith("virtio_gpu_cmd_res_unref") for line in resource_commands) or
            scanout_commands
        ):
            raise AuthorizationError("resource-only scope did not complete its lifecycle without SET_SCANOUT")
        if scope_name == "scanout-v2" and not scanout_commands:
            raise AuthorizationError("separately authorized scanout scope did not issue SET_SCANOUT")
        if scope_name == "two-output-v3":
            gpu_commands = [line for line in after if line.startswith("virtio_gpu_cmd_")]
            expected_commands = _two_output_read_only_pass() * 2 + \
                _two_output_execution_commands([1, 2])
            if gpu_commands != expected_commands:
                raise AuthorizationError("two-output QEMU trace is outside the exact bounded execution command sequence")


def _verify_scanout_evidence(bundle: Path, verified: dict[str, Any],
                             snapshot: dict[str, bytes], guest_serial: str) -> None:
    evidence = json.loads(snapshot["scanout-evidence.json"].decode("utf-8"))
    run_id = verified["launch"]["run_id"]
    if evidence.get("schema") != SCHEMA or evidence.get("run_id") != run_id or \
       evidence.get("authorization_scope") != "scanout-v2" or \
       evidence.get("protocol_success") is not True or \
       evidence.get("visually_verified_virtual_surface") is not True or \
       evidence.get("physical_monitor_or_vblank_verified") is not False or \
       evidence.get("standard_vga_pixels_unchanged") is not True or \
       evidence.get("virtio_gpu_test_pattern_pixels_match") is not True or \
       evidence.get("separate_qmp_device_targets") is not True or \
       evidence.get("trace_no_set_scanout_before_host_approval") is not True or \
       evidence.get("trace_no_vga_reconfiguration_after_resource_ready") is not True or \
       evidence.get("guest_scanout_cleanup_acknowledged") is not True:
        raise AuthorizationError("scanout evidence is incomplete or overstates visual/hardware verification")

    qmp_pre = json.loads(snapshot["qmp-pre-scanout.json"].decode("utf-8"))
    qmp_present = json.loads(snapshot["qmp-present-scanout.json"].decode("utf-8"))
    if qmp_pre.get("run_id") != run_id or qmp_present.get("run_id") != run_id:
        raise AuthorizationError("scanout QMP snapshots are not bound to the authenticated run")
    _verify_separate_output_devices(qmp_pre)
    _verify_separate_output_devices(qmp_present)
    if phase9g5c._qmp_devices(qmp_pre) != phase9g5c._qmp_devices(qmp_present):
        raise AuthorizationError("scanout experiment changed PCI devices or BAR mappings")
    if digest_bytes(canonical_json(qmp_pre)) != evidence.get("qmp_pre_sha256") or \
       digest_bytes(canonical_json(qmp_present)) != evidence.get("qmp_present_sha256"):
        raise AuthorizationError("saved scanout QMP snapshots differ from the recorded experiment evidence")

    screen_names = {
        "standard_vga_pre": ("standard-vga-pre-scanout.png", "seyrix-standard-vga"),
        "virtio_gpu_pre": ("virtio-gpu-pre-scanout.png", "seyrix-virtio-gpu"),
        "standard_vga_post": ("standard-vga-post-scanout.png", "seyrix-standard-vga"),
        "virtio_gpu_post": ("virtio-gpu-post-scanout.png", "seyrix-virtio-gpu"),
    }
    screens = evidence.get("screens")
    if not isinstance(screens, dict) or set(screens) != set(screen_names):
        raise AuthorizationError("scanout evidence does not contain both QMP output captures before and after SET_SCANOUT")
    recomputed: dict[str, dict[str, Any]] = {}
    for key, (filename, device) in screen_names.items():
        record = screens[key]
        if record.get("path") != filename or record.get("device") != device:
            raise AuthorizationError(f"QMP screenshot target or filename is not pinned for {key}")
        actual = _png_facts(bundle / filename, device)
        for field in ("sha256", "width", "height", "pixels_sha256", "samples_rgb"):
            if actual.get(field) != record.get(field):
                raise AuthorizationError(f"saved {key} screenshot does not match its recomputed image evidence")
        recomputed[key] = actual
    standard_pre, standard_post = recomputed["standard_vga_pre"], recomputed["standard_vga_post"]
    if (standard_pre["width"], standard_pre["height"], standard_pre["pixels_sha256"]) != \
       (standard_post["width"], standard_post["height"], standard_post["pixels_sha256"]):
        raise AuthorizationError("Standard VGA output pixels changed during the VirtIO-GPU scanout experiment")
    _verify_test_pattern(recomputed["virtio_gpu_post"])

    trace_ready_bytes = snapshot["qemu-trace-resource-ready.log"].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    trace_present_bytes = snapshot["qemu-trace-presented.log"].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    if digest_bytes(trace_ready_bytes) != evidence.get("resource_ready_trace_sha256") or \
       digest_bytes(trace_present_bytes) != evidence.get("presented_trace_sha256"):
        raise AuthorizationError("resource-ready or presented QEMU command trace differs from recorded evidence")
    trace_ready = trace_ready_bytes.decode("utf-8", errors="replace")
    trace_present = trace_present_bytes.decode("utf-8", errors="replace")
    ready_lines, present_lines = trace_ready.splitlines(), trace_present.splitlines()
    if any(line.startswith("virtio_gpu_cmd_set_scanout") for line in ready_lines):
        raise AuthorizationError("QEMU trace shows SET_SCANOUT before the host preflight token")
    if present_lines[:len(ready_lines)] != ready_lines:
        raise AuthorizationError("presented QEMU trace does not preserve the resource-only trace prefix")
    after_ready = present_lines[len(ready_lines):]
    if sum(line.startswith("virtio_gpu_cmd_set_scanout") for line in after_ready) != 1:
        raise AuthorizationError("QEMU trace does not show exactly one scanout selection before capture")
    if any(line.startswith("pci_cfg_write VGA") or
           (line.startswith("pci_update_mappings_") and
            (" VGA " in line or "00:02.0" in line)) for line in after_ready):
        raise AuthorizationError("Standard VGA PCI configuration or mappings changed after resource readiness")
    command_prefixes = (
        "virtio_gpu_cmd_res_create_2d", "virtio_gpu_cmd_res_back_attach",
        "virtio_gpu_cmd_res_xfer_toh_2d", "virtio_gpu_cmd_res_flush",
        "virtio_gpu_cmd_set_scanout", "virtio_gpu_cmd_res_back_detach",
        "virtio_gpu_cmd_res_unref",
    )
    ready_commands = [line for line in ready_lines if line.startswith(command_prefixes)]
    expected_ready_commands = [
        "virtio_gpu_cmd_res_create_2d res 0x1, fmt 0x2, w 64, h 64",
        "virtio_gpu_cmd_res_back_attach res 0x1",
    ]
    for rect in (
        "w 32, h 32, x 0, y 0", "w 32, h 32, x 32, y 0",
        "w 32, h 32, x 0, y 32", "w 32, h 32, x 32, y 32",
        "w 64, h 64, x 0, y 0",
    ):
        expected_ready_commands.extend((
            "virtio_gpu_cmd_res_xfer_toh_2d res 0x1",
            f"virtio_gpu_cmd_res_flush res 0x1, {rect}",
        ))
    if ready_commands != expected_ready_commands:
        raise AuthorizationError("scanout-ready trace does not prove the complete bounded resource-only lifecycle")
    full_trace = snapshot["qemu-trace.log"].replace(b"\r\n", b"\n").replace(b"\r", b"\n").decode(
        "utf-8", errors="replace")
    full_commands = [line for line in full_trace.splitlines() if line.startswith(command_prefixes)]
    expected_full_commands = expected_ready_commands + [
        "virtio_gpu_cmd_set_scanout id 0, res 0x1, w 64, h 64, x 0, y 0",
        "virtio_gpu_cmd_res_flush res 0x1, w 64, h 64, x 0, y 0",
        "virtio_gpu_cmd_set_scanout id 0, res 0x0, w 0, h 0, x 0, y 0",
        "virtio_gpu_cmd_res_back_detach res 0x1",
        "virtio_gpu_cmd_res_unref res 0x1",
    ]
    if full_commands != expected_full_commands:
        raise AuthorizationError("complete scanout trace does not prove selection, clear, detach, and destruction")
    for marker in ("SEYRIX_GPU_SCANOUT_READY", "SEYRIX_GPU_SCANOUT_PROTOCOL_PRESENTED",
                   "SEYRIX_GPU_SCANOUT_CLEARED", "SEYRIX_GPU_RESOURCE_DESTROYED",
                   "experiment=SCANOUT_PROTOCOL_PASS"):
        if marker not in guest_serial:
            raise AuthorizationError(f"guest scanout lifecycle is missing its {marker} record")


def _two_output_read_only_pass() -> list[str]:
    return [
        "virtio_gpu_cmd_get_display_info",
        "virtio_gpu_cmd_get_edid scanout 0",
        "virtio_gpu_cmd_get_edid scanout 1",
    ]


def _two_output_execution_commands(resource_ids: list[int]) -> list[str]:
    if resource_ids != [1, 2]:
        raise AuthorizationError("two-output resources do not have the exact run-local IDs 1 and 2")
    commands: list[str] = []
    for scanout_id, resource_id in enumerate(resource_ids):
        resource = f"0x{resource_id:x}"
        commands.extend((
            f"virtio_gpu_cmd_res_create_2d res {resource}, fmt 0x2, w 64, h 64",
            f"virtio_gpu_cmd_res_back_attach res {resource}",
            f"virtio_gpu_cmd_res_xfer_toh_2d res {resource}",
            f"virtio_gpu_cmd_set_scanout id {scanout_id}, res {resource}, w 64, h 64, x 0, y 0",
            f"virtio_gpu_cmd_res_flush res {resource}, w 64, h 64, x 0, y 0",
        ))
    commands.extend(
        f"virtio_gpu_cmd_set_scanout id {scanout_id}, res 0x0, w 0, h 0, x 0, y 0"
        for scanout_id in range(2)
    )
    commands.extend(
        f"virtio_gpu_cmd_res_back_detach res 0x{resource_id:x}"
        for resource_id in resource_ids
    )
    commands.extend(
        f"virtio_gpu_cmd_res_unref res 0x{resource_id:x}"
        for resource_id in resource_ids
    )
    return commands


def _trace_commands(trace: str) -> list[str]:
    return [line for line in trace.replace("\r", "").splitlines()
            if line.startswith("virtio_gpu_cmd_")]


def _verify_two_output_execution_trace(*, preflight_trace: str, armed_trace: str,
                                       present_trace: str, complete_trace: str,
                                       full_trace: str, resource_ids: list[int]) -> dict[str, Any]:
    """Require the two signed read passes and one exact, ordered bounded lifecycle."""
    traces = [value.replace("\r\n", "\n").replace("\r", "\n")
              for value in (preflight_trace, armed_trace, present_trace,
                            complete_trace, full_trace)]
    preflight, armed, present, complete, full = [value.splitlines() for value in traces]
    for label, earlier, later in (
        ("armed", preflight, armed),
        ("presented", armed, present),
        ("complete", present, complete),
        ("final", complete, full),
    ):
        if later[:len(earlier)] != earlier:
            raise AuthorizationError(f"two-output {label} trace does not preserve its captured same-run prefix")

    read_pass = _two_output_read_only_pass()
    preflight_commands = _trace_commands(traces[0])
    armed_commands = _trace_commands(traces[1])
    present_commands = _trace_commands(traces[2])
    complete_commands = _trace_commands(traces[3])
    full_commands = _trace_commands(traces[4])
    if preflight_commands != read_pass:
        raise AuthorizationError("stage-2 wait trace is not exactly one read-only two-head pass")
    if armed_commands != read_pass * 2:
        raise AuthorizationError("armed trace does not contain only the preflight and post-grant read-only passes")

    expected_lifecycle = _two_output_execution_commands(resource_ids)
    expected_present = read_pass * 2 + expected_lifecycle[:10]
    if present_commands != expected_present:
        raise AuthorizationError("presentation trace is not the exact two-output create/attach/transfer/select/flush sequence")
    expected_complete = read_pass * 2 + expected_lifecycle
    if complete_commands != expected_complete or full_commands != expected_complete:
        raise AuthorizationError("completed trace is not the exact bounded clear/detach/unref lifecycle")
    after_stage2_preflight = full[len(preflight):]
    if any(line.startswith("pci_cfg_write VGA") or
           (line.startswith("pci_update_mappings_") and
            (" VGA " in line or "00:02.0" in line))
           for line in after_stage2_preflight):
        raise AuthorizationError("Standard VGA PCI configuration or mappings changed after two-output preflight")
    return {
        "preflight_trace_sha256": digest_bytes(traces[0].encode("utf-8")),
        "armed_trace_sha256": digest_bytes(traces[1].encode("utf-8")),
        "present_trace_sha256": digest_bytes(traces[2].encode("utf-8")),
        "complete_trace_sha256": digest_bytes(traces[3].encode("utf-8")),
        "mutation_commands": expected_lifecycle,
    }


def _verify_two_output_start_barrier(*, preflight_trace: str, armed_trace: str,
                                     preflight_qmp: dict[str, Any], armed_qmp: dict[str, Any],
                                     preflight_serial: str, guest_serial: str,
                                     run_id: str, challenge: str) -> None:
    """Authenticate the mutation-free armed boundary before the caller signs START."""
    if not RUN_ID_RE.fullmatch(run_id) or not SHA256_RE.fullmatch(challenge) or \
       len(bytes.fromhex(run_id)) != 16 or len(bytes.fromhex(challenge)) != 32:
        raise AuthorizationError("two-output start barrier has a malformed run or challenge")
    traces = [value.replace("\r\n", "\n").replace("\r", "\n")
              for value in (preflight_trace, armed_trace)]
    preflight_lines, armed_lines = [value.splitlines() for value in traces]
    if armed_lines[:len(preflight_lines)] != preflight_lines or \
       _trace_commands(traces[0]) != _two_output_read_only_pass() or \
       _trace_commands(traces[1]) != _two_output_read_only_pass() * 2:
        raise AuthorizationError("armed boundary does not preserve the exact one-to-two read-only trace prefix")
    after_preflight = armed_lines[len(preflight_lines):]
    if any(line.startswith(("pci_cfg_write ", "pci_update_mappings_")) for line in after_preflight):
        raise AuthorizationError("PCI configuration or mappings changed before the two-output START token")

    for label, qmp_snapshot in (("preflight", preflight_qmp), ("armed", armed_qmp)):
        if not isinstance(qmp_snapshot, dict) or qmp_snapshot.get("run_id") != run_id:
            raise AuthorizationError(f"two-output {label} QMP snapshot is not bound to the start-barrier run")
        status = qmp_snapshot.get("query-status")
        if not isinstance(status, dict) or status.get("running") is not True:
            raise AuthorizationError(f"two-output {label} QMP snapshot is not from the running guest")
        _verify_separate_output_devices(qmp_snapshot)
    if phase9g5c._qmp_devices(preflight_qmp) != phase9g5c._qmp_devices(armed_qmp):
        raise AuthorizationError("two-output PCI topology or BAR mappings changed before the START token")

    normalized_serial = guest_serial.replace("\r", "")
    normalized_preflight_serial = preflight_serial.replace("\r", "")
    if not normalized_serial.startswith(normalized_preflight_serial):
        raise AuthorizationError("armed guest serial does not preserve the same-run stage-2 preflight transcript")
    _verify_two_output_marker_order(normalized_serial)
    permits = _marker_records_exact(normalized_serial, "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED")
    if len(permits) != 1 or permits[0].get("run_id") != run_id or \
       permits[0].get("challenge") != challenge:
        raise AuthorizationError("armed barrier is not bound to the exact same-run stage-2 grant acceptance")
    armed = _marker_records_exact(normalized_serial, "SEYRIX_GPU_TWO_OUTPUT_ARMED")
    if len(armed) != 1 or armed[0] != {
        "run_id": run_id, "output_count": "2",
        "resource_commands": "0", "scanout_commands": "0",
    }:
        raise AuthorizationError("guest has not reached the exact zero-mutation two-output armed barrier")
    forbidden = (
        "SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED", "SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED",
        "SEYRIX_GPU_TWO_OUTPUT_RESOURCE",
        "SEYRIX_GPU_TWO_OUTPUT_PRESENTED", "SEYRIX_GPU_TWO_OUTPUT_COMPLETE",
        "SEYRIX_GPU_TWO_OUTPUT_FAILED",
    )
    if any(marker in normalized_serial for marker in forbidden):
        raise AuthorizationError("guest crossed the two-output armed barrier before host START authorization")


def _verify_two_output_host_ack(token: bytes, *, magic: bytes, run_id: str,
                                challenge: str, evidence_sha256: str,
                                verifier: HostCrypto, label: str) -> None:
    if len(token) != TWO_OUTPUT_HOST_ACK_BYTES or token[:8] != magic:
        raise AuthorizationError(f"saved two-output {label} acknowledgment has an invalid frame")
    try:
        payload = two_output_host_ack_payload(magic, run_id, challenge, evidence_sha256)
    except ValueError as error:
        raise AuthorizationError(f"saved two-output {label} acknowledgment claims are malformed") from error
    if not verifier.verify_detached(payload, token[8:]):
        raise AuthorizationError(f"saved two-output {label} acknowledgment signature is invalid")


def _verify_two_output_start_accepted(guest_serial: str, *, run_id: str,
                                      challenge: str, allow_commit: bool = False) -> None:
    accepted = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED")
    if len(accepted) != 1 or accepted[0] != {"run_id": run_id, "challenge": challenge}:
        raise AuthorizationError("guest did not acknowledge the exact same-run two-output START token")
    commit_accepted = _marker_records_exact(
        guest_serial, "SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED")
    if commit_accepted and not allow_commit:
        raise AuthorizationError("guest crossed the START commit barrier before host COMMIT authorization")
    lines = guest_serial.replace("\r", "").splitlines()
    armed_indices = [index for index, line in enumerate(lines)
                     if line.startswith("SEYRIX_GPU_TWO_OUTPUT_ARMED ")]
    accepted_indices = [index for index, line in enumerate(lines)
                        if line.startswith("SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED ")]
    if len(armed_indices) != 1 or len(accepted_indices) != 1 or \
       accepted_indices[0] <= armed_indices[0]:
        raise AuthorizationError("two-output START acknowledgment is missing or precedes ARMED")


def _verify_two_output_start_commit_accepted(guest_serial: str, *, run_id: str,
                                            challenge: str) -> None:
    _verify_two_output_start_accepted(
        guest_serial, run_id=run_id, challenge=challenge, allow_commit=True)
    accepted = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED")
    if len(accepted) != 1 or accepted[0] != {"run_id": run_id, "challenge": challenge}:
        raise AuthorizationError("guest did not acknowledge the exact same-run signed START COMMIT")
    lines = guest_serial.replace("\r", "").splitlines()
    start_indices = [index for index, line in enumerate(lines)
                     if line.startswith("SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED ")]
    commit_indices = [index for index, line in enumerate(lines)
                      if line.startswith("SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED ")]
    if len(start_indices) != 1 or len(commit_indices) != 1 or \
       commit_indices[0] <= start_indices[0]:
        raise AuthorizationError("two-output START COMMIT acknowledgment is missing or out of order")
    resource_indices = [index for index, line in enumerate(lines)
                        if line.startswith("SEYRIX_GPU_TWO_OUTPUT_RESOURCE ")]
    if resource_indices and commit_indices[0] >= min(resource_indices):
        raise AuthorizationError("guest issued a resource command before accepting START COMMIT")


def _marker_records_exact(serial: str, marker: str) -> list[dict[str, str]]:
    records: list[dict[str, str]] = []
    for line in serial.replace("\r", "").splitlines():
        if marker not in line:
            continue
        if not line.startswith(marker + " "):
            raise AuthorizationError(f"guest {marker} record is not at the beginning of a serial line")
        fields: dict[str, str] = {}
        for token in line[len(marker):].strip().split():
            if "=" not in token:
                raise AuthorizationError(f"guest {marker} record is malformed")
            key, value = token.split("=", 1)
            if not key or not value or key in fields:
                raise AuthorizationError(f"guest {marker} record has duplicate or empty fields")
            fields[key] = value
        records.append(fields)
    return records


def _parse_two_output_resource_ids(presented: dict[str, str],
                                   completed: dict[str, str]) -> list[int]:
    required_present = {
        "run_id", "challenge", "output_count", "output0_resource", "output1_resource",
        "output0_pattern_fnv64", "output1_pattern_fnv64",
    }
    required_complete = {
        "run_id", "challenge", "output_count", "output0_resource", "output1_resource",
        "resources_remaining", "backing_pages_remaining", "dma_quarantined",
    }
    if set(presented) != required_present or set(completed) != required_complete:
        raise AuthorizationError("two-output presentation or cleanup marker has missing or unknown fields")
    if any(not RESOURCE_ID_HEX_RE.fullmatch(record.get(f"output{i}_resource", ""))
           for record in (presented, completed) for i in range(2)) or \
       any(not FNV64_HEX_RE.fullmatch(presented.get(f"output{i}_pattern_fnv64", ""))
           for i in range(2)):
        raise AuthorizationError("two-output resource IDs or pattern hashes are not fixed-width protocol hex values")
    try:
        resource_ids = [int(presented[f"output{i}_resource"], 0) for i in range(2)]
        completed_ids = [int(completed[f"output{i}_resource"], 0) for i in range(2)]
        pattern_hashes = [int(presented[f"output{i}_pattern_fnv64"], 0) for i in range(2)]
        cleanup_counts = [int(completed[name], 0) for name in
                          ("resources_remaining", "backing_pages_remaining", "dma_quarantined")]
    except (TypeError, ValueError) as error:
        raise AuthorizationError("two-output resource IDs, pattern digests, or cleanup counts are malformed") from error
    if resource_ids != [1, 2] or completed_ids != resource_ids or \
       len(set(pattern_hashes)) != 2 or any(value <= 0 or value > 0xFFFFFFFFFFFFFFFF for value in pattern_hashes) or \
       cleanup_counts != [0, 0, 0]:
        raise AuthorizationError("two-output resource attribution or final cleanup state is invalid")
    return resource_ids


def _verify_two_output_execution_markers(guest_serial: str, *, run_id: str,
                                         challenge: str) -> list[int]:
    armed = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_ARMED")
    resources = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_RESOURCE")
    presented_records = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_PRESENTED")
    completed_records = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_COMPLETE")
    _verify_two_output_start_commit_accepted(
        guest_serial, run_id=run_id, challenge=challenge)
    failed = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_FAILED")
    if len(armed) != 1 or armed[0] != {
        "run_id": run_id, "output_count": "2",
        "resource_commands": "0", "scanout_commands": "0",
    }:
        raise AuthorizationError("guest did not enter the zero-mutation two-output armed boundary")
    if len(presented_records) != 1 or len(completed_records) != 1 or failed:
        raise AuthorizationError("guest did not report exactly one successful presentation and cleanup")
    presented, completed = presented_records[0], completed_records[0]
    for record in (presented, completed):
        if record.get("run_id") != run_id or record.get("challenge") != challenge or \
           record.get("output_count") != "2":
            raise AuthorizationError("two-output execution marker is not bound to the current run and challenge")
    resource_ids = _parse_two_output_resource_ids(presented, completed)
    if len(resources) != 2:
        raise AuthorizationError("guest did not report exactly two output-attributed resource/backing records")
    resource_fields = {
        "run_id", "output", "scanout_id", "resource_id", "format", "width", "height",
        "bytes", "pages", "pattern_fnv64",
    }
    for output, record in enumerate(resources):
        if not RESOURCE_ID_HEX_RE.fullmatch(record.get("resource_id", "")) or \
           not FNV64_HEX_RE.fullmatch(record.get("pattern_fnv64", "")):
            raise AuthorizationError("output-attributed resource ID or pattern hash is not fixed-width protocol hex")
        try:
            resource_id = int(record.get("resource_id", ""), 0)
            numeric = {name: int(record[name], 0) for name in
                       ("output", "scanout_id", "width", "height", "bytes", "pages")}
            pattern = int(record.get("pattern_fnv64", ""), 0)
        except (KeyError, TypeError, ValueError) as error:
            raise AuthorizationError("output-attributed backing record contains malformed numeric fields") from error
        if set(record) != resource_fields or record.get("run_id") != run_id or \
           numeric != {"output": output, "scanout_id": output, "width": 64,
                       "height": 64, "bytes": 16384, "pages": 4} or \
           resource_id != resource_ids[output] or record.get("format") != "XRGB8888" or \
           pattern <= 0 or pattern > 0xFFFFFFFFFFFFFFFF or \
           pattern != int(presented[f"output{output}_pattern_fnv64"], 0):
            raise AuthorizationError(f"output {output} backing claim does not match the signed resource limits and attribution")
    lines = guest_serial.replace("\r", "").splitlines()
    marker_indices = {}
    for marker in ("SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED", "SEYRIX_GPU_TWO_OUTPUT_ARMED",
                   "SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED",
                   "SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED",
                   "SEYRIX_GPU_TWO_OUTPUT_RESOURCE",
                   "SEYRIX_GPU_TWO_OUTPUT_PRESENTED",
                   "SEYRIX_GPU_TWO_OUTPUT_COMPLETE"):
        matches = [index for index, line in enumerate(lines) if line.startswith(marker + " ")]
        expected_count = 2 if marker == "SEYRIX_GPU_TWO_OUTPUT_RESOURCE" else 1
        if len(matches) != expected_count:
            raise AuthorizationError(f"guest transcript must contain exactly {expected_count} {marker} marker(s)")
        marker_indices[marker] = matches
    ordered_positions = [marker_indices["SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED"][0],
                         marker_indices["SEYRIX_GPU_TWO_OUTPUT_ARMED"][0],
                         marker_indices["SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED"][0],
                         marker_indices["SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED"][0],
                         *marker_indices["SEYRIX_GPU_TWO_OUTPUT_RESOURCE"],
                         marker_indices["SEYRIX_GPU_TWO_OUTPUT_PRESENTED"][0],
                         marker_indices["SEYRIX_GPU_TWO_OUTPUT_COMPLETE"][0]]
    if ordered_positions != sorted(ordered_positions):
        raise AuthorizationError("two-output mutation or cleanup markers are out of order")
    return resource_ids


def _verify_two_output_completion_screens(bundle: Path, snapshot: dict[str, bytes], *,
                                          run_id: str, challenge: str,
                                          preflight: dict[str, Any]) -> dict[str, Any]:
    try:
        evidence = json.loads(snapshot["two-output-completion-evidence.json"].decode("utf-8"))
        qmp_preflight_after = json.loads(snapshot["two-output-qmp-after.json"].decode("utf-8"))
        qmp_armed = json.loads(snapshot["two-output-qmp-armed.json"].decode("utf-8"))
        qmp_present = json.loads(snapshot["two-output-qmp-present.json"].decode("utf-8"))
        qmp_complete = json.loads(snapshot["two-output-qmp-complete.json"].decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise AuthorizationError("two-output completion metadata or QMP snapshots are malformed") from error
    if not isinstance(evidence, dict) or not isinstance(preflight, dict):
        raise AuthorizationError("two-output completion metadata or signed preflight evidence is not an object")
    for label, qmp_snapshot in (("preflight", qmp_preflight_after), ("armed", qmp_armed), ("present", qmp_present),
                                ("complete", qmp_complete)):
        if not isinstance(qmp_snapshot, dict) or qmp_snapshot.get("run_id") != run_id:
            raise AuthorizationError(f"two-output {label} QMP snapshot is not bound to this run")
        qmp_status = qmp_snapshot.get("query-status")
        if label != "preflight" and (not isinstance(qmp_status, dict) or qmp_status.get("running") is not True):
            raise AuthorizationError(f"two-output {label} QMP snapshot was not captured from the running guest")
        _verify_separate_output_devices(qmp_snapshot)
    if not (phase9g5c._qmp_devices(qmp_preflight_after) == phase9g5c._qmp_devices(qmp_armed) ==
            phase9g5c._qmp_devices(qmp_present) ==
            phase9g5c._qmp_devices(qmp_complete)):
        raise AuthorizationError("two-output QMP PCI topology or BAR mappings changed during execution")

    modes = preflight.get("outputs")
    if not isinstance(modes, list) or len(modes) != 2:
        raise AuthorizationError("signed preflight evidence does not contain exactly two observed output modes")
    screen_specs = {
        "standard_vga_present": ("standard-vga-two-output-present.png", "seyrix-standard-vga", 0),
        "standard_vga_complete": ("standard-vga-two-output-complete.png", "seyrix-standard-vga", 0),
        "virtio_gpu_head_0_present": ("virtio-gpu-head-0-present.png", "seyrix-virtio-gpu", 0),
        "virtio_gpu_head_1_present": ("virtio-gpu-head-1-present.png", "seyrix-virtio-gpu", 1),
    }
    screens = evidence.get("screens")
    if evidence.get("schema") != SCHEMA or evidence.get("status") != "PASS_TWO_OUTPUT_EXECUTION" or \
       evidence.get("run_id") != run_id or not isinstance(screens, dict) or \
       set(screens) != set(screen_specs):
        raise AuthorizationError("two-output completion evidence is incomplete or claims another run")
    if evidence.get("challenge") != challenge:
        raise AuthorizationError("two-output completion evidence is not bound to the current guest challenge")
    recomputed: dict[str, dict[str, Any]] = {}
    for key, (filename, device, head) in screen_specs.items():
        record = screens[key]
        if not isinstance(record, dict) or record.get("path") != filename or \
           record.get("device") != device or record.get("head") != head:
            raise AuthorizationError(f"two-output QMP screenshot target is not pinned for {key}")
        actual = _png_facts(bundle / filename, device)
        actual["head"] = head
        for field in ("sha256", "width", "height", "pixels_sha256", "samples_rgb"):
            if actual.get(field) != record.get(field):
                raise AuthorizationError(f"saved {key} screenshot differs from recomputed image evidence")
        recomputed[key] = actual

    for index, mode in enumerate(modes):
        if not isinstance(mode, dict) or mode.get("scanout_id") != index or \
           mode.get("enabled") != 1 or not isinstance(mode.get("width"), int) or \
           isinstance(mode.get("width"), bool) or not isinstance(mode.get("height"), int) or \
           isinstance(mode.get("height"), bool) or mode["width"] <= 0 or mode["height"] <= 0:
            raise AuthorizationError(f"signed preflight mode geometry for scanout {index} is malformed")
        screen = recomputed[f"virtio_gpu_head_{index}_present"]
        if (screen["width"], screen["height"]) != (64, 64):
            raise AuthorizationError(f"presented scanout {index} screenshot is not the bounded 64x64 resource surface")
        _verify_test_pattern(screen, rotated=bool(index))
    vga_before = _png_facts(bundle / "standard-vga-two-output-before.png", "seyrix-standard-vga")
    vga_preflight_after = _png_facts(bundle / "standard-vga-two-output-after.png", "seyrix-standard-vga")
    vga_present = recomputed["standard_vga_present"]
    vga_complete = recomputed["standard_vga_complete"]
    vga_identity = lambda item: (item["width"], item["height"], item["pixels_sha256"])
    if not (vga_identity(vga_before) == vga_identity(vga_preflight_after) ==
            vga_identity(vga_present) == vga_identity(vga_complete)):
        raise AuthorizationError("Standard VGA baseline geometry or pixels changed during the two-output lifecycle")
    if evidence.get("standard_vga_pixels_unchanged") is not True or \
       evidence.get("virtual_surfaces_verified") is not True or \
       evidence.get("cleanup_complete") is not True:
        raise AuthorizationError("two-output completion evidence omits a required host verification result")
    return {"screens": recomputed,
            "qmp_armed_sha256": digest_bytes(canonical_json(qmp_armed)),
            "qmp_present_sha256": digest_bytes(canonical_json(qmp_present)),
            "qmp_complete_sha256": digest_bytes(canonical_json(qmp_complete))}


def _verify_two_output_stage2_artifacts(
        bundle: Path, verified: dict[str, Any], snapshot: dict[str, bytes], launch: dict[str, Any],
        guest_serial: str) -> dict[str, Any]:
    """Rebuild the stage-2 grant only from its persisted, hashed host observations."""
    try:
        stage2_age_ms = launch["ownership_authorization"]["stage2_host_age_ms"]
    except (KeyError, TypeError) as error:
        raise AuthorizationError("completed two-output run has no recorded host freshness age") from error
    if not isinstance(stage2_age_ms, int) or isinstance(stage2_age_ms, bool) or \
       not 0 <= stage2_age_ms <= TWO_OUTPUT_MAX_AGE_MS:
        raise AuthorizationError("completed two-output stage-2 grant exceeded its freshness window")

    run_id = verified["launch"]["run_id"]
    preflight_serial = snapshot["two-output-stage2-guest-serial.log"].decode(
        "utf-8", errors="replace")
    preflight_trace = snapshot["two-output-stage2-trace.log"].decode(
        "utf-8", errors="replace")
    preflight_inputs = {
        "launch": verified["launch"],
        "qmp_before": json.loads(snapshot["two-output-qmp-before.json"].decode("utf-8")),
        "qmp_after": json.loads(snapshot["two-output-qmp-after.json"].decode("utf-8")),
        "guest_serial": preflight_serial,
        "trace_text": preflight_trace,
        "standard_vga_before": {
            "run_id": run_id, "device": "seyrix-standard-vga", "head": 0,
            "format": "png", "png": snapshot["standard-vga-two-output-before.png"],
        },
        "standard_vga_after": {
            "run_id": run_id, "device": "seyrix-standard-vga", "head": 0,
            "format": "png", "png": snapshot["standard-vga-two-output-after.png"],
        },
        "virtio_head_pngs": {
            0: {"run_id": run_id, "device": "seyrix-virtio-gpu", "head": 0,
                "format": "png", "png": snapshot["virtio-gpu-head-0.png"]},
            1: {"run_id": run_id, "device": "seyrix-virtio-gpu", "head": 1,
                "format": "png", "png": snapshot["virtio-gpu-head-1.png"]},
        },
    }
    expected_claims, expected_preflight, expected_stage2_evidence = two_output_mutation_claims(
        verified, preflight_inputs=preflight_inputs, age_ms=stage2_age_ms)
    try:
        saved_preflight = json.loads(snapshot["two-output-preflight-evidence.json"].decode("utf-8"))
        saved_stage2_evidence = json.loads(snapshot["two-output-stage2-evidence.json"].decode("utf-8"))
        saved_claims = json.loads(snapshot["authorization-claims-stage2.json"].decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise AuthorizationError("saved stage-2 evidence or claims are malformed") from error
    if saved_preflight != expected_preflight or saved_stage2_evidence != expected_stage2_evidence or \
       saved_claims != claims_record(expected_claims):
        raise AuthorizationError("saved stage-2 preflight evidence or claims differ from recomputation")

    issued = snapshot["authorization-frame-stage2-issued.bin"]
    sent = snapshot["authorization-frame-stage2.bin"]
    if len(issued) != TWO_OUTPUT_FRAME_BYTES or sent != issued:
        raise AuthorizationError("stage-2 frame is missing, malformed, or differs from the issued grant")
    crypto = HostCrypto()
    try:
        issued_ok, issued_error = crypto.verify_frame(
            issued, expected_claims, age_ms=stage2_age_ms)
        sent_ok, sent_error = crypto.verify_frame(
            sent, expected_claims, age_ms=stage2_age_ms)
    finally:
        crypto.close()
    if not issued_ok or issued_error != 0 or not sent_ok or sent_error != 0:
        raise AuthorizationError("persisted stage-2 signature failed the pinned guest verifier")

    authorization = launch.get("ownership_authorization", {})
    if authorization.get("status") != "TWO_OUTPUT_EXECUTION_COMPLETE" or \
       authorization.get("stage2_operation") != "virtio-gpu-two-output" or \
       authorization.get("stage2_preflight_status") != "PASS_TWO_OUTPUT_PREFLIGHT" or \
       authorization.get("stage2_frame_sha256") != digest_bytes(sent) or \
       authorization.get("stage2_evidence_sha256") != digest_bytes(canonical_json(expected_stage2_evidence)):
        raise AuthorizationError("final launch metadata is not bound to its stage-2 grant and evidence")

    accepted = _marker_records_exact(guest_serial, "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED")
    if len(accepted) != 1 or accepted[0] != {
        "run_id": run_id,
        "challenge": verified["ready"]["challenge"],
        "evidence_sha256": expected_claims["evidence_sha256"].hex(),
        "protocol_version": "0x0003",
        "operation": "virtio-gpu-two-output",
    }:
        raise AuthorizationError("guest did not accept the exact same-run stage-2 mutation grant")
    resource_ids = _verify_two_output_execution_markers(
        guest_serial, run_id=run_id, challenge=verified["ready"]["challenge"])
    _verify_two_output_marker_order(guest_serial)
    if len(phase9g5c._marker_records(guest_serial, "SEYRIX_GPU_STAGE2_WAIT")) != 1 or \
       guest_serial.count("SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED") != 1 or \
       not guest_serial.startswith(preflight_serial) or \
       not guest_serial.startswith(verified["snapshot"]["guest-serial-pregate.log"].decode(
           "utf-8", errors="replace").replace("\r", "")):
        raise AuthorizationError("guest stage-2 transcript is incomplete or not same-run")

    preflight = saved_preflight
    trace_evidence = _verify_two_output_execution_trace(
        preflight_trace=preflight_trace,
        armed_trace=snapshot["two-output-armed-trace.log"].decode("utf-8", errors="replace"),
        present_trace=snapshot["two-output-present-trace.log"].decode("utf-8", errors="replace"),
        complete_trace=snapshot["two-output-complete-trace.log"].decode("utf-8", errors="replace"),
        full_trace=snapshot["qemu-trace.log"].decode("utf-8", errors="replace"),
        resource_ids=resource_ids)
    armed_serial = snapshot["two-output-armed-guest-serial.log"].decode(
        "utf-8", errors="replace").replace("\r", "")
    armed_trace = snapshot["two-output-armed-trace.log"].decode("utf-8", errors="replace")
    qmp_preflight_after = json.loads(snapshot["two-output-qmp-after.json"].decode("utf-8"))
    qmp_armed = json.loads(snapshot["two-output-qmp-armed.json"].decode("utf-8"))
    _verify_two_output_start_barrier(
        preflight_trace=preflight_trace, armed_trace=armed_trace,
        preflight_qmp=qmp_preflight_after, armed_qmp=qmp_armed,
        preflight_serial=preflight_serial, guest_serial=armed_serial,
        run_id=run_id, challenge=verified["ready"]["challenge"])
    start_token = snapshot["two-output-start-token.bin"]
    commit_token = snapshot["two-output-commit-token.bin"]
    if not guest_serial.startswith(armed_serial):
        raise AuthorizationError("saved START token or pre-mutation armed transcript is missing, mismatched, or out of order")
    ack_crypto = HostCrypto()
    try:
        _verify_two_output_host_ack(
            start_token, magic=TWO_OUTPUT_START_MAGIC, run_id=run_id,
            challenge=verified["ready"]["challenge"],
            evidence_sha256=expected_claims["evidence_sha256"].hex(),
            verifier=ack_crypto, label="START")
        _verify_two_output_host_ack(
            commit_token, magic=TWO_OUTPUT_COMMIT_MAGIC, run_id=run_id,
            challenge=verified["ready"]["challenge"],
            evidence_sha256=expected_claims["evidence_sha256"].hex(),
            verifier=ack_crypto, label="START COMMIT")
    finally:
        ack_crypto.close()
    cleanup_token = snapshot["two-output-cleanup-token.bin"]
    expected_cleanup_token = (
        f"SEYRIX_GPU_TWO_OUTPUT_CLEANUP run_id={run_id} "
        f"challenge={verified['ready']['challenge']}\n"
    ).encode("ascii")
    if cleanup_token != expected_cleanup_token:
        raise AuthorizationError("host cleanup token is not the exact same-run cleanup command")
    execution_serial = snapshot["two-output-execution-guest-serial.log"].decode(
        "utf-8", errors="replace").replace("\r", "")
    if not guest_serial.startswith(execution_serial) or \
       "SEYRIX_GPU_TWO_OUTPUT_COMPLETE " not in execution_serial:
        raise AuthorizationError("saved execution serial is not a same-run prefix through completed cleanup")
    completion_screen_evidence = _verify_two_output_completion_screens(
        bundle, snapshot, run_id=run_id,
        challenge=verified["ready"]["challenge"], preflight=preflight)
    completion_evidence = json.loads(snapshot["two-output-completion-evidence.json"].decode("utf-8"))
    expected_completion_links = {
        "stage2_frame_sha256": digest_bytes(sent),
        "stage2_evidence_sha256": digest_bytes(canonical_json(expected_stage2_evidence)),
        "preflight_evidence_sha256": expected_preflight["preflight_evidence_sha256"],
        "start_token_sha256": digest_bytes(start_token),
        "commit_token_sha256": digest_bytes(commit_token),
        "armed_guest_serial_sha256": digest_bytes(armed_serial.encode("utf-8")),
        "start_barrier_trace_sha256": digest_bytes(
            armed_trace.replace("\r\n", "\n").replace("\r", "\n").encode("utf-8")),
        "start_barrier_qmp_sha256": digest_bytes(canonical_json(qmp_armed)),
        "resource_ids": resource_ids,
        "per_output_bytes": [16384, 16384],
        "per_output_pages": [4, 4],
        "aggregate_bytes": 32768,
        "aggregate_pages": 8,
        **trace_evidence,
        **completion_screen_evidence,
    }
    for name, expected in expected_completion_links.items():
        if completion_evidence.get(name) != expected:
            raise AuthorizationError(f"two-output completion evidence is not bound to verified {name}")
    return {"status": "PASS_TWO_OUTPUT_EXECUTION", "age_ms": stage2_age_ms,
            "frame_sha256": digest_bytes(sent),
            "stage2_evidence_sha256": digest_bytes(canonical_json(expected_stage2_evidence)),
            "resource_ids": resource_ids}


def verify_completed_bundle(bundle: Path) -> dict[str, Any]:
    """Recompute the pre-grant proof and post-grant transport result from saved bytes."""
    bundle = bundle.resolve(strict=True)
    preauth_names = PREAUTH_FILES | {"preauthorization-evidence.json"}
    # Read the pre-grant launch first so negative scanout-authorization runs do
    # not require successful-presentation artifacts.
    preliminary = verify_pregrant_bundle(bundle, allow_completed=True)
    launch_scenario = preliminary["launch"].get("scenario")
    final_names = {
        "launch.json", "qmp-live.json", "qmp-final.json", "guest-serial.log",
        "qemu.log", "qemu-trace.log", "authorization-frame-issued.bin",
        "authorization-frame.bin", "authorization-claims.json", "postauthorization-evidence.json",
    }
    verified = preliminary
    scope_name = verified["launch"].get("authorization_scope", "init-only-v1")
    if scope_name == "two-output-v3" and launch_scenario == "authorized":
        final_names |= TWO_OUTPUT_COMPLETION_FILES
    if scope_name == "scanout-v2" and launch_scenario == "authorized":
        final_names |= {
            "qmp-pre-scanout.json", "qmp-present-scanout.json", "scanout-evidence.json",
            "qemu-trace-resource-ready.log", "qemu-trace-presented.log",
            "standard-vga-pre-scanout.png", "virtio-gpu-pre-scanout.png",
            "standard-vga-post-scanout.png", "virtio-gpu-post-scanout.png",
        }
    expected_names = preauth_names | final_names
    bundle_items = list(bundle.iterdir())
    if any(item.is_symlink() or not item.is_file() for item in bundle_items):
        raise AuthorizationError("completed authorization bundle contains a symlink or nested directory")
    present_names = {item.name for item in bundle_items}
    if present_names != expected_names:
        raise AuthorizationError("completed authorization bundle file set is incomplete or ambiguous")
    snapshot = {name: (bundle / name).read_bytes() for name in sorted(final_names)}
    post = json.loads(snapshot["postauthorization-evidence.json"].decode("utf-8"))
    hashed_names = final_names - {"postauthorization-evidence.json"}
    hashed_names.add("preauthorization-evidence.json")
    recorded_hashes = post.get("files")
    if not isinstance(recorded_hashes, dict) or set(recorded_hashes) != hashed_names:
        raise AuthorizationError("post-authorization evidence file inventory is incomplete")
    for name, expected in recorded_hashes.items():
        raw = verified["snapshot"][name] if name == "preauthorization-evidence.json" else snapshot[name]
        if digest_bytes(raw) != expected:
            raise AuthorizationError(f"post-authorization evidence hash mismatch: {name}")

    launch = json.loads(snapshot["launch.json"].decode("utf-8"))
    run_id = verified["launch"]["run_id"]
    scenario = launch.get("scenario")
    expected_status = {
        "authorized": "PASS_AUTHORIZED",
        "forged-signature": "PASS_FORGED_SIGNATURE_REJECTED",
        "authorization-timeout": "PASS_AUTHORIZATION_TIMEOUT_REJECTED",
    }.get(scenario, "INVALID")
    if scenario not in {"authorized", "forged-signature", "authorization-timeout"} or \
       post.get("schema") != SCHEMA or post.get("status") != expected_status or \
       post.get("run_id") != run_id or post.get("scenario") != scenario:
        raise AuthorizationError("post-authorization result has the wrong run, scenario, or verdict")
    prelaunch = verified["launch"]
    comparable_launch = dict(launch)
    comparable_launch["ownership_authorization"] = prelaunch["ownership_authorization"]
    if comparable_launch != prelaunch:
        raise AuthorizationError("post-grant launch identity differs from the verified pre-grant launch")

    saved_claims = json.loads(snapshot["authorization-claims.json"].decode("utf-8"))
    if scenario == "authorization-timeout":
        if saved_claims != {}:
            raise AuthorizationError("no-grant timeout case contains claims that could imply authorization")
        claims = {}
    else:
        claims = claims_for_verified_bundle(verified)
        if saved_claims != claims_record(claims):
            raise AuthorizationError("saved authorization claims differ from the verified same-run evidence")
    issued = snapshot["authorization-frame-issued.bin"]
    sent = snapshot["authorization-frame.bin"]
    sent_error: int | None = None
    sent_ok = False
    if scenario == "authorization-timeout":
        if issued or sent:
            raise AuthorizationError("no-grant timeout case unexpectedly contains an authorization frame")
    else:
        stage1_age_ms = 0
        if verified["launch"].get("authorization_scope") == "two-output-v3":
            stage1_age_ms = launch.get("ownership_authorization", {}).get("stage1_host_age_ms")
            if not isinstance(stage1_age_ms, int) or isinstance(stage1_age_ms, bool) or \
               not 0 <= stage1_age_ms <= TWO_OUTPUT_MAX_AGE_MS:
                raise AuthorizationError("two-output discovery grant has no valid recorded host freshness age")
        crypto = HostCrypto()
        try:
            issued_ok, issued_error = crypto.verify_frame(
                issued, claims, age_ms=stage1_age_ms)
            if not issued_ok or issued_error != 0:
                raise AuthorizationError("issued grant signature does not verify against the guest pin")
            sent_ok, sent_error = crypto.verify_frame(
                sent, claims, age_ms=stage1_age_ms)
        finally:
            crypto.close()

    guest_serial = snapshot["guest-serial.log"].decode("utf-8", errors="replace").replace("\r", "")
    pregrant_serial = verified["snapshot"]["guest-serial-pregate.log"].decode(
        "utf-8", errors="replace").replace("\r", "")
    if not guest_serial.startswith(pregrant_serial):
        raise AuthorizationError("full guest serial log does not preserve the pre-grant challenge transcript")
    if not snapshot["qemu.log"].startswith(verified["snapshot"]["qemu-log-pregate.txt"]):
        raise AuthorizationError("full QEMU stderr log does not preserve the pre-grant capture")
    guest = phase9g5c.parse_guest_observations(guest_serial)
    if verified["launch"].get("authorization_scope", "init-only-v1") == "scanout-v2" and \
       scenario == "authorized":
        _verify_scanout_evidence(bundle, verified, snapshot, guest_serial)
    two_output_result = None
    if verified["launch"].get("authorization_scope", "init-only-v1") == "two-output-v3" and \
       scenario == "authorized":
        two_output_result = _verify_two_output_stage2_artifacts(
            bundle, verified, snapshot, launch, guest_serial)
    ready = guest.get("ready", [])
    if len(ready) != 1 or ready[0].get("run_id") != run_id or \
       ready[0].get("challenge") != verified["ready"].get("challenge"):
        raise AuthorizationError("guest challenge changed between evidence verification and grant result")
    if scenario == "authorized":
        scope_protocol, scope_operation, scope_operation_name, _scope_value = authorization_scope(
            verified["launch"])
        if scope_name == "two-output-v3":
            if sent != issued or not sent_ok or sent_error != 0 or \
               len(guest.get("permit_accepted", [])) != 1 or len(guest.get("result", [])) != 1 or \
               guest["result"][0].get("status") != "ACTIVE" or \
               guest["result"][0].get("experiment") != "TWO_OUTPUT_PASS" or \
               guest.get("blocked") or two_output_result is None or \
               two_output_result.get("status") != "PASS_TWO_OUTPUT_EXECUTION":
                raise AuthorizationError("two-output run did not complete the same-run bounded execution and cleanup")
        elif sent != issued or not sent_ok or sent_error != 0 or \
             len(guest.get("permit_accepted", [])) != 1 or len(guest.get("result", [])) != 1 or \
             guest["result"][0].get("status") != "ACTIVE" or guest.get("blocked"):
            raise AuthorizationError("valid same-run grant was not accepted and activated by the guest")
        accepted = guest["permit_accepted"][0]
        expected_acceptance = {
            "run_id": run_id,
            "challenge": verified["ready"]["challenge"],
            "evidence_sha256": verified["evidence_sha256"],
            "operation": scope_operation_name,
        }
        if any(accepted.get(name) != expected for name, expected in expected_acceptance.items()) or \
           claims.get("run_id") != bytes.fromhex(run_id) or \
           claims.get("challenge") != bytes.fromhex(verified["ready"]["challenge"]) or \
           claims.get("evidence_sha256") != bytes.fromhex(verified["evidence_sha256"]) or \
           claims.get("protocol_version") != scope_protocol or \
           claims.get("operation") != scope_operation or \
           verified["evidence"].get("protocol_version") != scope_protocol or \
           verified["evidence"].get("operation") != scope_operation_name:
            raise AuthorizationError("guest permit acceptance does not match the verified run, challenge, evidence digest, and operation claims")
        expected_experiment = {
            "init-only-v1": None,
            "resources-v2": "RESOURCE_ONLY_PASS",
            "scanout-v2": "SCANOUT_PROTOCOL_PASS",
            "two-output-v3": "TWO_OUTPUT_PASS",
        }[verified["launch"].get("authorization_scope", "init-only-v1")]
        if guest["result"][0].get("experiment") != expected_experiment and expected_experiment:
            raise AuthorizationError("guest result does not report completion of the explicitly authorized scope")
        if not guest.get("normal_shell_reached") or guest.get("panic"):
            raise AuthorizationError("authorized guest did not finish normal boot")
    elif scenario == "forged-signature":
        if sent == issued or sent_ok or sent_error != 4 or \
           len(guest.get("blocked", [])) != 1 or guest["blocked"][0].get("reason") != "signature" or \
           guest.get("permit_accepted") or guest.get("result"):
            raise AuthorizationError("tampered signature was not explicitly rejected before registration")
        if not guest.get("normal_shell_reached") or guest.get("panic"):
            raise AuthorizationError("rejected-grant guest did not finish normal boot")
    else:
        if len(guest.get("blocked", [])) != 1 or guest["blocked"][0].get("reason") != "length" or \
           guest.get("permit_accepted") or guest.get("result"):
            raise AuthorizationError("guest did not fail closed after the no-grant timeout")
        if not guest.get("normal_shell_reached") or guest.get("panic"):
            raise AuthorizationError("timed-out guest did not finish normal boot")

    qmp_live = json.loads(snapshot["qmp-live.json"].decode("utf-8"))
    qmp_final = json.loads(snapshot["qmp-final.json"].decode("utf-8"))
    if qmp_live.get("run_id") != run_id or qmp_final.get("run_id") != run_id:
        raise AuthorizationError("post-grant QMP snapshots are not bound to this run")
    gate_trace = verified["snapshot"]["qemu-trace-gate.log"].decode("utf-8", errors="replace")
    full_trace = snapshot["qemu-trace.log"].decode("utf-8", errors="replace")
    qmp_final = json.loads(snapshot["qmp-final.json"].decode("utf-8"))
    qmp_errors: list[str] = []
    if scenario == "authorized":
        # verify_pregrant_bundle already checked the initial and gate snapshots
        # while the device was inert. Here verify the intentional post-permit state.
        try:
            _verify_active_qmp_state(verified["qmp_gate"], qmp_live, qmp_final)
        except AuthorizationError as error:
            qmp_errors.append(str(error))
    else:
        phase9g5c._check_qmp_stage(
            [("initial", verified["qmp_initial"]), ("gate", verified["qmp_gate"]),
             ("live", qmp_live), ("final", qmp_final)], run_id, True, qmp_errors)
    if qmp_errors:
        raise AuthorizationError("post-grant QMP evidence failed: " + "; ".join(qmp_errors))
    _verify_authorized_trace(scenario, gate_trace, full_trace, verified["qmp_gate"], qmp_live,
                             verified["launch"].get("authorization_scope", "init-only-v1"))
    return {"status": expected_status, "run_id": run_id, "scenario": scenario,
            "challenge": ready[0]["challenge"], "evidence_sha256": verified["evidence_sha256"],
            "issued_frame_sha256": digest_bytes(issued), "sent_frame_sha256": digest_bytes(sent),
            "guest_accept_error": sent_error}


def run_case(args: argparse.Namespace, scenario: str) -> int:
    scope_name = getattr(args, "scope", "init-only-v1")
    _scope_protocol, _scope_operation, _scope_operation_name, scope_value = authorization_scope(
        {"authorization_scope": scope_name})
    qemu = phase9g5b._require_file(Path(args.qemu), "pinned QEMU executable").resolve(strict=True)
    iso = phase9g5b._require_file(Path(args.iso), "production Seyrix ISO").resolve(strict=True)
    marker_src = phase9g5b._require_file(Path(args.build_marker), "production VirtIO-GPU build marker").resolve(strict=True)
    map_src = phase9g5b._require_file(Path(args.kernel_map), "production kernel link map").resolve(strict=True)
    share = Path(args.share).resolve(strict=True)
    bios = phase9g5b._require_file(share / "bios-256k.bin", "SeaBIOS image").resolve(strict=True)
    vga_rom = phase9g5b._require_file(share / "vgabios-stdvga.bin", "Standard VGA option ROM").resolve(strict=True)
    qemu_record = phase9g5b.file_record(qemu)
    if qemu_record["sha256"] != phase9g5b.PINNED_QEMU_SHA256:
        raise AuthorizationError("QEMU binary hash differs from the independently pinned TCG executable")
    version_text, version_record = phase9g5b.qemu_version(qemu)
    package_match = re.search(r"\(([^)]+)\)", version_text)
    version_record["package"] = package_match.group(1) if package_match else ""
    if version_record["version"] != phase9g5b.PINNED_QEMU_VERSION or \
       version_record["package"] != phase9g5b.PINNED_QEMU_PACKAGE:
        raise AuthorizationError("QEMU version or source package differs from the pinned profile")
    bios_record = phase9g5b.file_record(bios)
    vga_record = phase9g5b.file_record(vga_rom)
    if bios_record["sha256"] != BIOS_SHA256 or vga_record["sha256"] != VGA_ROM_SHA256:
        raise AuthorizationError("BIOS or Standard VGA option ROM differs from the pinned firmware")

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
    qmp_port, serial_port = phase9g5b.reserve_port(), phase9g5b.reserve_port()
    trace_file = bundle / "qemu-trace.log"
    gpu_device = TWO_OUTPUT_GPU_DEVICE if scope_name == "two-output-v3" else GPU_DEVICE
    argv = [
        str(qemu), "-machine", phase9g5b.PINNED_MACHINE,
        "-accel", "tcg,thread=single", "-cpu", "qemu64,+rdrand", "-m", "512M", "-smp", "1",
        "-no-user-config", "-nodefaults", "-display", "none", "-monitor", "none",
        "-vga", "none", "-no-reboot", "-no-shutdown", "-S",
        "-chardev", f"socket,id=seyrix-serial,host=127.0.0.1,port={serial_port},server=on,wait=off",
        "-serial", "chardev:seyrix-serial",
        "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off", "-L", str(share),
        "-bios", str(bios), "-cdrom", str(iso), "-boot", "order=d,strict=on",
        "-device", f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile={vga_rom}",
        "-device", gpu_device,
        "-fw_cfg", "name=opt/org.seyrix/virtio-gpu/enable,string=1",
        "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/run-id,string={run_id}",
        "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/profile,string={PROFILE_ID}",
        "-trace", f"events={event_file}", "-trace", f"file={trace_file}",
    ]
    if scope_value:
        argv.extend(["-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/authorization-scope,string={scope_value}"])
    launch = {
        "schema": SCHEMA, "run_id": run_id,
        "created_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z"),
        "scenario": scenario, "firmware_mode": "BIOS", "profile": PROFILE_ID,
        "authorization_scope": scope_name,
        "qemu_binary": qemu_record, "qemu_version": version_record,
        "qemu_version_command_output": version_text,
        "machine": phase9g5b.PINNED_MACHINE, "acceleration": "tcg,thread=single",
        "cpu": "qemu64,+rdrand", "automatic_devices_disabled": True,
        "passthrough": False, "host_gpu_acceleration": False,
        "firmware": {"bios": bios_record, "standard_vga_option_rom": vga_record},
        "production_iso": phase9g5b.file_record(iso), "qemu_share": str(share),
        "build_marker": phase9g5b.file_record(marker_src), "kernel_map": phase9g5b.file_record(map_src),
        "callback_attribution_proof": phase9g5b.CALLBACK_ATTRIBUTION_PROOF,
        "qmp_endpoint": {"host": "127.0.0.1", "port": qmp_port},
        "serial_endpoint": {"host": "127.0.0.1", "port": serial_port,
                            "server": "qemu", "client": "verifier"},
        "qmp_capture_commands": ["query-version", "query-status", "query-pci", "x-query-virtio",
                                 "x-query-virtio-status", "x-query-virtio-queue-status",
                                 "screendump(device,head,format=png)"],
        "ownership_authorization": {
            "status": "AWAITING_HOST_VERIFICATION", "permit_sent": False,
            "guest_signature_verification": "Ed25519-implemented",
            "transport": AUTH_TRANSPORT_MARKER if scope_name == "two-output-v3"
                         else "fixed 424-byte frame over loopback QEMU COM1 serial",
        },
        "trace_events": trace_events, "trace_event_count": len(trace_events),
        "trace_event_file": str(event_file), "trace_file": str(trace_file),
        "argv": argv,
    }

    serial_path, qemu_log_path = bundle / "guest-serial.log", bundle / "qemu.log"
    serial_path.write_bytes(b"")
    qemu_log_path.write_bytes(b"")
    process: subprocess.Popen[bytes] | None = None
    qmp: phase9g5b.Qmp | None = None
    serial_socket: socket.socket | None = None
    reader: threading.Thread | None = None
    reader_errors: list[str] = []
    serial_close_requested = threading.Event()
    qmp_initial = qmp_gate = qmp_live = qmp_final = None
    prelaunch = gate_trace = full_trace = ""
    scanout_qmp_pre = scanout_qmp_present = None
    scanout_screens: dict[str, dict[str, Any]] = {}
    scanout_trace_at_ready = scanout_trace_present = ""
    scanout_evidence: dict[str, Any] | None = None
    two_output_mutation_issued = two_output_mutation_sent = b""
    two_output_start_token = two_output_commit_token = b""
    two_output_mutation_claims: dict[str, Any] | None = None
    two_output_preflight: dict[str, Any] | None = None
    two_output_stage2_evidence: dict[str, Any] | None = None
    two_output_stage2_age_ms: int | None = None
    two_output_preflight_inputs: dict[str, Any] | None = None
    two_output_captures: dict[str, dict[str, Any]] = {}
    two_output_qmp_before = two_output_qmp_after = None
    two_output_preflight_serial = two_output_preflight_trace = ""
    two_output_armed_trace = two_output_present_trace = two_output_complete_trace = ""
    two_output_armed_serial = ""
    two_output_execution_serial = ""
    two_output_qmp_armed = two_output_qmp_present = two_output_qmp_complete = None
    two_output_execution_screens: dict[str, dict[str, Any]] = {}
    two_output_cleanup_token = b""
    two_output_cleanup_token = b""
    two_output_completion_evidence: dict[str, Any] | None = None
    challenge_observed_at: float | None = None
    launch_error: str | None = None
    signing_seed: bytearray | None = None
    signer: HostCrypto | None = None
    issued = sent = b""
    claims: dict[str, Any] | None = None

    def serial_reader(stream: socket.socket) -> None:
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
            connect_deadline = time.monotonic() + 15
            last_serial_error: Exception | None = None
            while time.monotonic() < connect_deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before serial connected (status {process.returncode})")
                try:
                    serial_socket = socket.create_connection(("127.0.0.1", serial_port), timeout=0.5)
                    serial_socket.settimeout(None)
                    break
                except OSError as error:
                    last_serial_error = error
                    time.sleep(0.05)
            if serial_socket is None:
                raise RuntimeError(f"QEMU COM1 loopback endpoint did not accept the verifier: {last_serial_error}")
            reader = threading.Thread(target=serial_reader, args=(serial_socket,), daemon=True)
            reader.start()
            qmp = phase9g5b.Qmp(qmp_port, process)
            qmp_initial = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            launch["qmp_version"] = qmp_initial["query-version"]
            if qmp_initial["query-version"].get("package") != phase9g5b.PINNED_QEMU_PACKAGE:
                raise AuthorizationError("same-run QMP package differs from the pinned executable")
            prelaunch = phase9g5c._stable_trace(trace_file)
            launch["pre_vcpu_evidence"] = {
                "run_id": run_id, "stage": "pre-vcpu-before-cont",
                "qmp_initial_sha256": digest_bytes(canonical_json(qmp_initial)),
                "trace_sha256": digest_bytes(prelaunch.encode("utf-8")),
            }
            qmp.command("cont")
            serial_at_gate = _wait_for_ready(process, serial_path, run_id, args.timeout)
            challenge_observed_at = time.monotonic()
            qmp_gate = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            gate_trace = phase9g5c._stable_trace(trace_file)
            guest_at_gate = phase9g5c.parse_guest_observations(serial_at_gate)
            proof = phase9g5c.verify_prepermit_gate(
                launch=launch, qmp_initial=qmp_initial, qmp_gate=qmp_gate,
                prelaunch_trace_text=prelaunch, gate_trace_text=gate_trace,
                guest=guest_at_gate, expected_run_id=run_id, profile_id=PROFILE_ID,
                waiting_for_grant=True)
            if proof.get("status") != "PASS_EVIDENCE_ONLY":
                raise AuthorizationError("independent ownership verifier rejected same-run evidence")
            _write_pregrant_evidence(bundle, launch, qmp_initial, qmp_gate,
                                     prelaunch, gate_trace, serial_at_gate, proof)

            # The key is not opened until the complete evidence bundle has passed independently.
            verified_before_signing = verify_pregrant_bundle(bundle)
            authorization = launch["ownership_authorization"]
            if scenario == "authorization-timeout":
                issued, sent, claims = b"", b"", {}
                authorization.update({"status": "BLOCKED_NO_GRANT_TIMEOUT",
                                      "permit_sent": False,
                                      "host_verifier_result": "PASS_EVIDENCE_ONLY"})
                serial_full = _wait_for_gate_result(process, serial_path, run_id, scenario, args.timeout)
            else:
                signing_seed = require_signing_key()
                signer = HostCrypto(seed=signing_seed)
                stage1_age_ms = 0
                if scope_name == "two-output-v3" and challenge_observed_at is None:
                    raise AuthorizationError("host freshness timer is missing for the discovery challenge")
                issued, claims, verified, stage1_age_ms = issue_authorization(
                    bundle, signer, challenge_observed_at=challenge_observed_at)
                if verified["evidence_sha256"] != verified_before_signing["evidence_sha256"]:
                    raise AuthorizationError("pre-grant evidence changed between verification and signing")
                sent = issued
                if scenario == "forged-signature":
                    damaged = bytearray(sent)
                    damaged[-1] ^= 0x01
                    sent = bytes(damaged)
                elif scenario != "authorized":
                    raise AuthorizationError(f"unsupported end-to-end scenario: {scenario}")
                authorization.update({
                    "status": "GRANT_SENT" if scenario == "authorized" else "TAMPERED_GRANT_SENT_FOR_REJECTION_TEST",
                    "permit_sent": True,
                    "guest_signature_verification": "Ed25519-pinned-Monocypher",
                    "issued_frame_sha256": digest_bytes(issued),
                    "sent_frame_sha256": digest_bytes(sent),
                    "host_verifier_result": "PASS_EVIDENCE_ONLY",
                    "transport_bytes": (TWO_OUTPUT_FRAME_BYTES if scope_name == "two-output-v3"
                                        else FRAME_BYTES),
                })
                if scope_name == "two-output-v3":
                    authorization["stage1_host_age_ms"] = stage1_age_ms
                serial_socket.sendall(sent)
                if scenario == "authorized" and scope_name == "two-output-v3":
                    stage2_wait_marker = (
                        f"SEYRIX_GPU_STAGE2_WAIT run_id={run_id} "
                        f"challenge={verified['ready']['challenge']} max_age_ms=30000"
                    )
                    stage2_wait_serial = phase9g5c._wait_for_serial(
                        process, serial_path, stage2_wait_marker, args.timeout)
                    two_output_preflight_serial = stage2_wait_serial.replace("\r", "")
                    challenge_observed_at = time.monotonic()
                    two_output_qmp_before = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    two_output_captures["standard_vga_before"] = _qmp_preflight_capture(
                        qmp, bundle / "standard-vga-two-output-before.png", run_id=run_id,
                        device="seyrix-standard-vga", head=0)
                    two_output_captures["virtio_head_0"] = _qmp_preflight_capture(
                        qmp, bundle / "virtio-gpu-head-0.png", run_id=run_id,
                        device="seyrix-virtio-gpu", head=0)
                    two_output_captures["virtio_head_1"] = _qmp_preflight_capture(
                        qmp, bundle / "virtio-gpu-head-1.png", run_id=run_id,
                        device="seyrix-virtio-gpu", head=1)
                    two_output_captures["standard_vga_after"] = _qmp_preflight_capture(
                        qmp, bundle / "standard-vga-two-output-after.png", run_id=run_id,
                        device="seyrix-standard-vga", head=0)
                    two_output_qmp_after = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    two_output_preflight_trace = phase9g5c._stable_trace(trace_file)
                    preflight_input_captures = {
                        "standard_vga_before": two_output_captures["standard_vga_before"],
                        "standard_vga_after": two_output_captures["standard_vga_after"],
                        "virtio_head_pngs": {
                            0: two_output_captures["virtio_head_0"],
                            1: two_output_captures["virtio_head_1"],
                        },
                    }
                    two_output_preflight_inputs = {
                        "launch": verified["launch"],
                        "qmp_before": two_output_qmp_before,
                        "qmp_after": two_output_qmp_after,
                        "guest_serial": two_output_preflight_serial,
                        "trace_text": two_output_preflight_trace,
                        **preflight_input_captures,
                    }
                    if challenge_observed_at is None:
                        raise AuthorizationError("host freshness timer is missing for the guest challenge")
                    (two_output_mutation_issued, two_output_mutation_claims,
                     two_output_preflight, two_output_stage2_evidence) = \
                        issue_two_output_mutation_authorization(
                            verified, signer, preflight_inputs=two_output_preflight_inputs,
                            stage2_wait_observed_at=challenge_observed_at)
                    stage2_age_ms = two_output_stage2_evidence["stage2_host_age_ms"]
                    two_output_stage2_age_ms = stage2_age_ms
                    two_output_mutation_sent = two_output_mutation_issued
                    if any(value is None for value in (
                            two_output_qmp_before, two_output_qmp_after,
                            two_output_preflight, two_output_stage2_evidence)):
                        raise AuthorizationError("stage-2 grant lacks its saved host observation set")
                    (bundle / "authorization-frame-stage2-issued.bin").write_bytes(
                        two_output_mutation_issued)
                    (bundle / "authorization-frame-stage2.bin").write_bytes(
                        two_output_mutation_sent)
                    phase9g5c.write_json(bundle / "authorization-claims-stage2.json",
                                          claims_record(two_output_mutation_claims))
                    phase9g5c.write_json(bundle / "two-output-stage2-evidence.json",
                                          two_output_stage2_evidence)
                    phase9g5c.write_json(bundle / "two-output-preflight-evidence.json",
                                          two_output_preflight)
                    phase9g5c.write_json(bundle / "two-output-qmp-before.json",
                                          two_output_qmp_before)
                    phase9g5c.write_json(bundle / "two-output-qmp-after.json",
                                          two_output_qmp_after)
                    (bundle / "two-output-stage2-guest-serial.log").write_text(
                        two_output_preflight_serial, encoding="utf-8")
                    (bundle / "two-output-stage2-trace.log").write_text(
                        two_output_preflight_trace, encoding="utf-8")
                    authorization.update({
                        "status": "DISCOVERY_AND_MUTATION_GRANTS_SENT",
                        "stage2_host_age_ms": stage2_age_ms,
                        "stage2_frame_sha256": digest_bytes(two_output_mutation_sent),
                        "stage2_evidence_sha256": digest_bytes(canonical_json(two_output_stage2_evidence)),
                        "stage2_operation": "virtio-gpu-two-output",
                        "stage2_preflight_status": two_output_preflight["status"],
                    })
                    serial_socket.sendall(two_output_mutation_sent)
                    accepted_marker = (
                        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}"
                    )
                    phase9g5c._wait_for_serial(process, serial_path, accepted_marker, args.timeout)
                    armed_marker = f"SEYRIX_GPU_TWO_OUTPUT_ARMED run_id={run_id}"
                    two_output_armed_serial = _wait_for_two_output_marker(
                        process, serial_path, armed_marker, args.timeout).replace("\r", "")
                    two_output_armed_trace = phase9g5c._stable_trace(trace_file)
                    two_output_qmp_armed = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    _verify_separate_output_devices(two_output_qmp_armed)
                    _verify_two_output_start_barrier(
                        preflight_trace=two_output_preflight_trace,
                        armed_trace=two_output_armed_trace,
                        preflight_qmp=two_output_qmp_after,
                        armed_qmp=two_output_qmp_armed,
                        preflight_serial=two_output_preflight_serial,
                        guest_serial=two_output_armed_serial,
                        run_id=run_id,
                        challenge=verified["ready"]["challenge"])
                    two_output_start_token = build_two_output_host_ack(
                        signer, TWO_OUTPUT_START_MAGIC, run_id,
                        verified["ready"]["challenge"],
                        two_output_mutation_claims["evidence_sha256"].hex())
                    serial_socket.sendall(two_output_start_token)
                    start_accepted_marker = (
                        f"SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}"
                    )
                    start_accepted_serial = _wait_for_two_output_marker(
                        process, serial_path, start_accepted_marker, args.timeout)
                    _verify_two_output_start_accepted(
                        start_accepted_serial, run_id=run_id,
                        challenge=verified["ready"]["challenge"])
                    two_output_commit_token = build_two_output_host_ack(
                        signer, TWO_OUTPUT_COMMIT_MAGIC, run_id,
                        verified["ready"]["challenge"],
                        two_output_mutation_claims["evidence_sha256"].hex())
                    serial_socket.sendall(two_output_commit_token)
                    commit_accepted_marker = (
                        f"SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}"
                    )
                    commit_accepted_serial = _wait_for_two_output_marker(
                        process, serial_path, commit_accepted_marker, args.timeout)
                    _verify_two_output_start_commit_accepted(
                        commit_accepted_serial, run_id=run_id,
                        challenge=verified["ready"]["challenge"])

                    presented_marker = (
                        f"SEYRIX_GPU_TWO_OUTPUT_PRESENTED run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}"
                    )
                    _wait_for_two_output_marker(process, serial_path, presented_marker, args.timeout)
                    two_output_present_trace = phase9g5c._stable_trace(trace_file)
                    two_output_qmp_present = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    _verify_separate_output_devices(two_output_qmp_present)
                    (two_output_execution_screens, presentation_error) = \
                        _capture_two_output_present_screens(
                            qmp, bundle, two_output_preflight)

                    two_output_cleanup_token = (
                        f"SEYRIX_GPU_TWO_OUTPUT_CLEANUP run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}\n"
                    ).encode("ascii")
                    serial_socket.sendall(two_output_cleanup_token)
                    complete_marker = (
                        f"SEYRIX_GPU_TWO_OUTPUT_COMPLETE run_id={run_id} "
                        f"challenge={verified['ready']['challenge']}"
                    )
                    _wait_for_two_output_marker(process, serial_path, complete_marker, args.timeout)
                    two_output_complete_trace = phase9g5c._stable_trace(trace_file)
                    two_output_qmp_complete = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    _verify_separate_output_devices(two_output_qmp_complete)
                    two_output_execution_screens["standard_vga_complete"] = _qmp_screendump_head(
                        qmp, bundle / "standard-vga-two-output-complete.png",
                        device="seyrix-standard-vga", head=0)
                    serial_full = phase9g5c._wait_for_owned_guest(
                        process, serial_path, args.timeout)
                    two_output_execution_serial = serial_full.replace("\r", "")
                    if presentation_error is not None:
                        raise AuthorizationError(
                            f"two-output host presentation verification failed after cleanup: {presentation_error}")
                    authorization["status"] = "TWO_OUTPUT_EXECUTION_COMPLETE"
                    authorization["stage2_execution_status"] = "PASS_TWO_OUTPUT_EXECUTION"
                elif scenario == "authorized" and scope_name == "scanout-v2":
                    challenge = verified["ready"]["challenge"]
                    scanout_ready_marker = f"SEYRIX_GPU_SCANOUT_READY run_id={run_id}"
                    ready_serial = phase9g5c._wait_for_serial(
                        process, serial_path, scanout_ready_marker, args.timeout)
                    scanout_trace_at_ready = phase9g5c._stable_trace(trace_file)
                    if any(line.startswith("virtio_gpu_cmd_set_scanout")
                           for line in scanout_trace_at_ready.splitlines()):
                        raise AuthorizationError("SET_SCANOUT appeared before host preflight approval")
                    (bundle / "qemu-trace-resource-ready.log").write_text(
                        scanout_trace_at_ready, encoding="utf-8")
                    scanout_qmp_pre = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    _verify_separate_output_devices(scanout_qmp_pre)
                    phase9g5c.write_json(bundle / "qmp-pre-scanout.json", scanout_qmp_pre)
                    scanout_screens["standard_vga_pre"] = _qmp_screendump(
                        qmp, bundle / "standard-vga-pre-scanout.png", "seyrix-standard-vga")
                    scanout_screens["virtio_gpu_pre"] = _qmp_screendump(
                        qmp, bundle / "virtio-gpu-pre-scanout.png", "seyrix-virtio-gpu")
                    serial_socket.sendall(
                        f"SEYRIX_GPU_SCANOUT_GO run_id={run_id} challenge={challenge}\n".encode("ascii"))
                    presented_marker = f"SEYRIX_GPU_SCANOUT_PROTOCOL_PRESENTED id="
                    presented_serial = phase9g5c._wait_for_serial(
                        process, serial_path, presented_marker, args.timeout)
                    scanout_trace_present = phase9g5c._stable_trace(trace_file)
                    (bundle / "qemu-trace-presented.log").write_text(
                        scanout_trace_present, encoding="utf-8")
                    scanout_qmp_present = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
                    _verify_separate_output_devices(scanout_qmp_present)
                    phase9g5c.write_json(bundle / "qmp-present-scanout.json", scanout_qmp_present)
                    scanout_screens["standard_vga_post"] = _qmp_screendump(
                        qmp, bundle / "standard-vga-post-scanout.png", "seyrix-standard-vga")
                    scanout_screens["virtio_gpu_post"] = _qmp_screendump(
                        qmp, bundle / "virtio-gpu-post-scanout.png", "seyrix-virtio-gpu")
                    _verify_test_pattern(scanout_screens["virtio_gpu_post"])
                    if (scanout_screens["standard_vga_pre"]["width"],
                        scanout_screens["standard_vga_pre"]["height"],
                        scanout_screens["standard_vga_pre"]["pixels_sha256"]) != (
                        scanout_screens["standard_vga_post"]["width"],
                        scanout_screens["standard_vga_post"]["height"],
                        scanout_screens["standard_vga_post"]["pixels_sha256"]):
                        raise AuthorizationError("Standard VGA screenshot pixels changed across the VirtIO-GPU scanout experiment")
                    if phase9g5c._qmp_devices(scanout_qmp_pre) != \
                       phase9g5c._qmp_devices(scanout_qmp_present):
                        raise AuthorizationError("PCI device or BAR topology changed during the separate-output scanout experiment")
                    ready_lines = scanout_trace_at_ready.splitlines()
                    present_lines = scanout_trace_present.splitlines()
                    if present_lines[:len(ready_lines)] != ready_lines:
                        raise AuthorizationError("QEMU trace lost its resource-only prefix before scanout")
                    scanout_delta = present_lines[len(ready_lines):]
                    if any(line.startswith("pci_cfg_write VGA") or
                           (line.startswith("pci_update_mappings_") and
                            (" VGA " in line or "00:02.0" in line)) for line in scanout_delta):
                        raise AuthorizationError("VirtIO-GPU scanout modified Standard VGA PCI configuration or mappings")
                    if not any(line.startswith("virtio_gpu_cmd_set_scanout") for line in scanout_delta):
                        raise AuthorizationError("QEMU trace did not record SET_SCANOUT after explicit host approval")
                    serial_socket.sendall(
                        f"SEYRIX_GPU_SCANOUT_CLEANUP run_id={run_id} challenge={challenge}\n".encode("ascii"))
                    serial_full = _wait_for_gate_result(process, serial_path, run_id, scenario, args.timeout)
                    scanout_evidence = {
                        "schema": SCHEMA, "run_id": run_id,
                        "authorization_scope": scope_name,
                        "resource_ready_serial_sha256": digest_bytes(ready_serial.encode("utf-8")),
                        "presented_serial_sha256": digest_bytes(presented_serial.encode("utf-8")),
                        "resource_ready_trace_sha256": digest_bytes(scanout_trace_at_ready.encode("utf-8")),
                        "presented_trace_sha256": digest_bytes(scanout_trace_present.encode("utf-8")),
                        "qmp_pre_sha256": digest_bytes(canonical_json(scanout_qmp_pre)),
                        "qmp_present_sha256": digest_bytes(canonical_json(scanout_qmp_present)),
                        "screens": scanout_screens,
                        "standard_vga_pixels_unchanged": True,
                        "virtio_gpu_test_pattern_pixels_match": True,
                        "separate_qmp_device_targets": True,
                        "trace_no_set_scanout_before_host_approval": True,
                        "trace_no_vga_reconfiguration_after_resource_ready": True,
                        "guest_scanout_cleanup_acknowledged": True,
                        "protocol_success": True,
                        "visually_verified_virtual_surface": True,
                        "physical_monitor_or_vblank_verified": False,
                    }
                else:
                    serial_full = _wait_for_gate_result(process, serial_path, run_id, scenario, args.timeout)
            (bundle / "authorization-frame-issued.bin").write_bytes(issued)
            (bundle / "authorization-frame.bin").write_bytes(sent)
            phase9g5c.write_json(bundle / "authorization-claims.json",
                                  claims_record(claims) if claims else {})
            qmp_live = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            qmp.command("stop")
            qmp_final = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            time.sleep(0.15)
            full_trace = phase9g5b.read_text(trace_file)
            if not serial_full or not prelaunch or not gate_trace:
                raise RuntimeError("same-run serial or QEMU trace evidence is incomplete")
    except Exception as error:
        launch_error = f"{type(error).__name__}: {error}"
    finally:
        if signer is not None:
            signer.close()
            signing_seed = None
        elif signing_seed is not None:
            for index in range(len(signing_seed)):
                signing_seed[index] = 0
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
            launch_error = launch_error or "COM1 capture failed: " + reader_errors[0]
        full_trace = phase9g5b.read_text(trace_file) or full_trace
        guest_serial = phase9g5b.read_text(serial_path)

    if launch_error is not None:
        phase9g5c.write_json(bundle / "launch.json", launch)
        print(f"REJECTED: {launch_error}")
        print(f"RUN_ID={run_id}")
        print(f"BUNDLE={bundle.resolve()}")
        return 1
    if not all((qmp_initial, qmp_gate, qmp_live, qmp_final, claims is not None)):
        raise AuthorizationError("same-run authorization flow ended without complete evidence")
    phase9g5c.write_json(bundle / "launch.json", launch)
    phase9g5c.write_json(bundle / "qmp-live.json", qmp_live)
    phase9g5c.write_json(bundle / "qmp-final.json", qmp_final)
    if scope_name == "scanout-v2" and scenario == "authorized":
        if scanout_evidence is None:
            raise AuthorizationError("scanout scope completed without explicit pre/post presentation evidence")
        phase9g5c.write_json(bundle / "scanout-evidence.json", scanout_evidence)
    elif scope_name == "scanout-v2" and scanout_evidence is not None:
        raise AuthorizationError("rejected scanout authorization unexpectedly produced presentation evidence")
    (bundle / "guest-serial.log").write_text(guest_serial, encoding="utf-8")
    (bundle / "qemu-trace.log").write_text(full_trace, encoding="utf-8")
    if scope_name == "two-output-v3" and scenario == "authorized":
        if any(value is None for value in (
                two_output_preflight, two_output_stage2_evidence, two_output_mutation_issued,
                two_output_qmp_armed, two_output_qmp_present, two_output_qmp_complete)) or \
           not all((two_output_armed_trace, two_output_present_trace, two_output_complete_trace,
                    two_output_armed_serial, two_output_execution_serial,
                    two_output_start_token, two_output_commit_token,
                    two_output_cleanup_token)):
            raise AuthorizationError("bounded two-output execution completed without its full host evidence set")
        preflight_trace = two_output_preflight_trace
        trace_evidence = _verify_two_output_execution_trace(
            preflight_trace=preflight_trace,
            armed_trace=two_output_armed_trace,
            present_trace=two_output_present_trace,
            complete_trace=two_output_complete_trace,
            full_trace=full_trace,
            resource_ids=[1, 2])
        resource_ids = _verify_two_output_execution_markers(
            two_output_execution_serial, run_id=run_id,
            challenge=verified["ready"]["challenge"])
        _verify_two_output_present_captures(two_output_execution_screens, two_output_preflight)
        standard_present = two_output_execution_screens["standard_vga_present"]
        standard_complete = two_output_execution_screens["standard_vga_complete"]
        if (standard_present["width"], standard_present["height"],
            standard_present["pixels_sha256"]) != (
                standard_complete["width"], standard_complete["height"],
                standard_complete["pixels_sha256"]):
            raise AuthorizationError("Standard VGA output changed during two-output cleanup")
        if not (phase9g5c._qmp_devices(two_output_qmp_armed) ==
                phase9g5c._qmp_devices(two_output_qmp_present) ==
                phase9g5c._qmp_devices(two_output_qmp_complete)):
            raise AuthorizationError("PCI topology changed during the two-output execution sequence")
        (bundle / "two-output-armed-trace.log").write_text(two_output_armed_trace, encoding="utf-8")
        (bundle / "two-output-armed-guest-serial.log").write_text(
            two_output_armed_serial, encoding="utf-8")
        (bundle / "two-output-present-trace.log").write_text(two_output_present_trace, encoding="utf-8")
        (bundle / "two-output-complete-trace.log").write_text(two_output_complete_trace, encoding="utf-8")
        (bundle / "two-output-execution-guest-serial.log").write_text(
            two_output_execution_serial, encoding="utf-8")
        (bundle / "two-output-start-token.bin").write_bytes(two_output_start_token)
        (bundle / "two-output-commit-token.bin").write_bytes(two_output_commit_token)
        (bundle / "two-output-cleanup-token.bin").write_bytes(two_output_cleanup_token)
        phase9g5c.write_json(bundle / "two-output-qmp-armed.json", two_output_qmp_armed)
        phase9g5c.write_json(bundle / "two-output-qmp-present.json", two_output_qmp_present)
        phase9g5c.write_json(bundle / "two-output-qmp-complete.json", two_output_qmp_complete)
        two_output_completion_evidence = {
            "schema": SCHEMA,
            "status": "PASS_TWO_OUTPUT_EXECUTION",
            "run_id": run_id,
            "challenge": verified["ready"]["challenge"],
            "stage2_frame_sha256": digest_bytes(two_output_mutation_sent),
            "stage2_evidence_sha256": digest_bytes(canonical_json(two_output_stage2_evidence)),
            "preflight_evidence_sha256": two_output_preflight["preflight_evidence_sha256"],
            "start_token_sha256": digest_bytes(two_output_start_token),
            "commit_token_sha256": digest_bytes(two_output_commit_token),
            "armed_guest_serial_sha256": digest_bytes(two_output_armed_serial.encode("utf-8")),
            "start_barrier_trace_sha256": digest_bytes(
                two_output_armed_trace.replace("\r\n", "\n").replace("\r", "\n").encode("utf-8")),
            "start_barrier_qmp_sha256": digest_bytes(canonical_json(two_output_qmp_armed)),
            "resource_ids": resource_ids,
            "per_output_bytes": [16384, 16384],
            "per_output_pages": [4, 4],
            "aggregate_bytes": 32768,
            "aggregate_pages": 8,
            **trace_evidence,
            "screens": {key: _screen_record(value)
                        for key, value in two_output_execution_screens.items()},
            "qmp_armed_sha256": digest_bytes(canonical_json(two_output_qmp_armed)),
            "qmp_present_sha256": digest_bytes(canonical_json(two_output_qmp_present)),
            "qmp_complete_sha256": digest_bytes(canonical_json(two_output_qmp_complete)),
            "standard_vga_pixels_unchanged": True,
            "virtual_surfaces_verified": True,
            "cleanup_complete": True,
        }
        phase9g5c.write_json(bundle / "two-output-completion-evidence.json",
                             two_output_completion_evidence)
    final_hash_names = {
        "launch.json", "qmp-live.json", "qmp-final.json", "guest-serial.log", "qemu.log",
        "qemu-trace.log", "authorization-frame-issued.bin", "authorization-frame.bin",
        "authorization-claims.json", "preauthorization-evidence.json",
    }
    if scope_name == "scanout-v2" and scenario == "authorized":
        final_hash_names |= {
            "qmp-pre-scanout.json", "qmp-present-scanout.json", "scanout-evidence.json",
            "qemu-trace-resource-ready.log", "qemu-trace-presented.log",
            "standard-vga-pre-scanout.png", "virtio-gpu-pre-scanout.png",
            "standard-vga-post-scanout.png", "virtio-gpu-post-scanout.png",
        }
    if scope_name == "two-output-v3" and scenario == "authorized":
        final_hash_names |= TWO_OUTPUT_COMPLETION_FILES
    final_hashes = {name: digest_file(bundle / name) for name in sorted(final_hash_names)}
    expected_status = {
        "authorized": "PASS_AUTHORIZED",
        "forged-signature": "PASS_FORGED_SIGNATURE_REJECTED",
        "authorization-timeout": "PASS_AUTHORIZATION_TIMEOUT_REJECTED",
    }[scenario]
    phase9g5c.write_json(bundle / "postauthorization-evidence.json", {
        "schema": SCHEMA, "status": expected_status, "scenario": scenario,
        "run_id": run_id, "files": final_hashes,
    })
    result = verify_completed_bundle(bundle)
    scenario_result = {
        "authorization-timeout": "did not receive a grant and failed closed on timeout",
        "authorized": "accepted valid Ed25519 authorization",
        "forged-signature": "rejected a tampered Ed25519 signature",
    }[scenario]
    print(f"{result['status']}: guest {scenario_result}")
    print(f"RUN_ID={run_id}")
    print(f"CHALLENGE={result['challenge']}")
    print(f"BUNDLE={bundle.resolve()}")
    return 0


def run_default_off_case(args: argparse.Namespace) -> int:
    qemu = phase9g5b._require_file(Path(args.qemu), "pinned QEMU executable").resolve(strict=True)
    iso = phase9g5b._require_file(Path(args.iso), "production Seyrix ISO").resolve(strict=True)
    share = Path(args.share).resolve(strict=True)
    bios = phase9g5b._require_file(share / "bios-256k.bin", "SeaBIOS image").resolve(strict=True)
    vga_rom = phase9g5b._require_file(share / "vgabios-stdvga.bin", "Standard VGA option ROM").resolve(strict=True)
    qemu_record = phase9g5b.file_record(qemu)
    if qemu_record["sha256"] != phase9g5b.PINNED_QEMU_SHA256:
        raise AuthorizationError("QEMU binary hash differs from the pinned default-off profile")
    version_text, version_record = phase9g5b.qemu_version(qemu)
    package_match = re.search(r"\(([^)]+)\)", version_text)
    version_record["package"] = package_match.group(1) if package_match else ""
    if version_record["version"] != phase9g5b.PINNED_QEMU_VERSION or \
       version_record["package"] != phase9g5b.PINNED_QEMU_PACKAGE or \
       phase9g5b.file_record(bios)["sha256"] != BIOS_SHA256 or \
       phase9g5b.file_record(vga_rom)["sha256"] != VGA_ROM_SHA256:
        raise AuthorizationError("default-off run is outside the pinned QEMU/BIOS/VGA-ROM profile")

    run_id = uuid.uuid4().hex
    output_root = Path(args.output_root).resolve()
    output_root.mkdir(parents=True, exist_ok=True)
    bundle = output_root / f"run-default-off-{run_id}"
    bundle.mkdir()
    shutil.copy2(args.build_marker, bundle / "build-marker.json")
    shutil.copy2(args.kernel_map, bundle / "kernel.map")
    trace_events = phase9g5b.qemu_trace_event_names(qemu)
    event_file, trace_file = bundle / "virtio-gpu-trace-events.txt", bundle / "qemu-trace.log"
    event_file.write_text("\n".join(trace_events) + "\n", encoding="ascii")
    qmp_port, serial_port = phase9g5b.reserve_port(), phase9g5b.reserve_port()
    argv = [str(qemu), "-machine", phase9g5b.PINNED_MACHINE,
            "-accel", "tcg,thread=single", "-cpu", "qemu64,+rdrand", "-m", "512M", "-smp", "1",
            "-no-user-config", "-nodefaults", "-display", "none", "-monitor", "none",
            "-vga", "none", "-no-reboot", "-no-shutdown", "-S",
            "-chardev", f"socket,id=seyrix-serial,host=127.0.0.1,port={serial_port},server=on,wait=off",
            "-serial", "chardev:seyrix-serial",
            "-qmp", f"tcp:127.0.0.1:{qmp_port},server=on,wait=off", "-L", str(share),
            "-bios", str(bios), "-cdrom", str(iso), "-boot", "order=d,strict=on",
            "-device", f"VGA,id=seyrix-standard-vga,bus=pcie.0,addr=2.0,romfile={vga_rom}",
            "-device", GPU_DEVICE,
            "-trace", f"events={event_file}", "-trace", f"file={trace_file}"]
    launch = {
        "schema": SCHEMA, "run_id": run_id, "scenario": "default-off",
        "profile": PROFILE_ID, "firmware_mode": "BIOS", "machine": phase9g5b.PINNED_MACHINE,
        "acceleration": "tcg,thread=single", "cpu": "qemu64,+rdrand",
        "qemu_binary": qemu_record, "qemu_version": version_record,
        "qemu_version_command_output": version_text, "qemu_share": str(share),
        "firmware": {"bios": phase9g5b.file_record(bios),
                     "standard_vga_option_rom": phase9g5b.file_record(vga_rom)},
        "production_iso": phase9g5b.file_record(iso),
        "automatic_devices_disabled": True, "passthrough": False,
        "host_gpu_acceleration": False,
        "qmp_endpoint": {"host": "127.0.0.1", "port": qmp_port},
        "serial_endpoint": {"host": "127.0.0.1", "port": serial_port,
                            "server": "qemu", "client": "verifier"},
        "trace_event_file": str(event_file), "trace_file": str(trace_file),
        "fw_cfg_gpu_activation": "absent", "authorization_frame_sent": False,
        "argv": argv,
    }
    serial_path, qemu_log_path = bundle / "guest-serial.log", bundle / "qemu.log"
    serial_path.write_bytes(b"")
    qemu_log_path.write_bytes(b"")
    process: subprocess.Popen[bytes] | None = None
    qmp: phase9g5b.Qmp | None = None
    serial_socket: socket.socket | None = None
    reader: threading.Thread | None = None
    close_requested = threading.Event()
    reader_errors: list[str] = []
    run_error: str | None = None
    qmp_initial = qmp_gate = qmp_live = qmp_final = None
    prelaunch = full_trace = ""

    def serial_reader(stream: socket.socket) -> None:
        try:
            with serial_path.open("wb") as output:
                while True:
                    chunk = stream.recv(4096)
                    if not chunk:
                        break
                    output.write(chunk)
                    output.flush()
        except Exception as error:
            if not close_requested.is_set():
                reader_errors.append(f"{type(error).__name__}: {error}")

    try:
        with qemu_log_path.open("ab") as qemu_log:
            process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                       stderr=qemu_log, bufsize=0)
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before the default-off COM1 connection ({process.returncode})")
                try:
                    serial_socket = socket.create_connection(("127.0.0.1", serial_port), timeout=0.5)
                    serial_socket.settimeout(None)
                    break
                except OSError:
                    time.sleep(0.05)
            if serial_socket is None:
                raise RuntimeError("default-off QEMU COM1 loopback connection did not open")
            reader = threading.Thread(target=serial_reader, args=(serial_socket,), daemon=True)
            reader.start()
            qmp = phase9g5b.Qmp(qmp_port, process)
            qmp_initial = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            prelaunch = phase9g5c._stable_trace(trace_file)
            qmp.command("cont")
            guest_serial = phase9g5c._wait_for_owned_guest(process, serial_path, args.timeout)
            qmp_gate = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            qmp_live = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            qmp.command("stop")
            qmp_final = phase9g5c._qmp_snapshot(qmp, run_id, gpu_present=True)
            full_trace = phase9g5b.read_text(trace_file)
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
            close_requested.set()
            try:
                serial_socket.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            serial_socket.close()
        if process is not None and process.poll() is None:
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=10)
        if reader is not None:
            reader.join(timeout=10)
        if reader_errors:
            run_error = run_error or "COM1 capture failed: " + reader_errors[0]
        full_trace = phase9g5b.read_text(trace_file) or full_trace
        guest_serial = phase9g5b.read_text(serial_path)

    phase9g5c.write_json(bundle / "launch.json", launch)
    phase9g5c.write_json(bundle / "qmp-initial.json", qmp_initial or {})
    phase9g5c.write_json(bundle / "qmp-gate.json", qmp_gate or {})
    phase9g5c.write_json(bundle / "qmp-live.json", qmp_live or {})
    phase9g5c.write_json(bundle / "qmp-final.json", qmp_final or {})
    (bundle / "qemu-trace-prelaunch.log").write_text(prelaunch, encoding="utf-8")
    (bundle / "qemu-trace.log").write_text(full_trace, encoding="utf-8")
    (bundle / "virtio-gpu-trace-events.txt").write_text("\n".join(trace_events) + "\n", encoding="ascii")
    (bundle / "guest-serial.log").write_text(guest_serial, encoding="utf-8")
    guest = phase9g5c.parse_guest_observations(guest_serial)
    errors: list[str] = []
    if run_error:
        errors.append("QEMU run incomplete: " + run_error)
    if len(guest.get("disabled", [])) != 1 or guest.get("ready") or guest.get("permit_accepted") or \
       guest.get("result") or guest.get("blocked") or not guest.get("normal_shell_reached") or guest.get("panic"):
        errors.append("default-off guest did not report disabled activation and continue to the normal shell")
    if not all((qmp_initial, qmp_gate, qmp_live, qmp_final)):
        errors.append("default-off run is missing same-run QMP snapshots")
    else:
        phase9g5c._check_qmp_stage(
            [("initial", qmp_initial), ("gate", qmp_gate), ("live", qmp_live), ("final", qmp_final)],
            run_id, True, errors)
        for snapshot in (qmp_gate, qmp_live, qmp_final):
            phase9g5c._check_profile_resources(snapshot, gpu_present=True, require_fb=False,
                guest_ready=None, errors=errors)
    trace_lines = full_trace.splitlines()
    phase9g5c._check_firmware_gpu_config_writes(trace_lines, errors)
    phase9g5c._check_firmware_vga_config_writes(trace_lines, errors)
    phase9g5c._check_vga_mapping_events(trace_lines, trace_lines, errors)
    forbidden = re.compile(r"^(?:virtio_gpu_(?!features\b)|virtio_gpu_cmd_|virtio_queue_notify\b|virtio_pci_notify)")
    if any(forbidden.search(line) for line in trace_lines):
        errors.append("default-off run contains guest VirtIO-GPU commands or queue activity")
    verification = {"schema": SCHEMA, "status": "PASS_DEFAULT_OFF" if not errors else "REJECTED",
                    "run_id": run_id, "guest_disabled": len(guest.get("disabled", [])) == 1,
                    "authorization_frame_sent": False, "errors": errors}
    phase9g5c.write_json(bundle / "verification.json", verification)
    print(f"{verification['status']}: default-off production path")
    print(f"RUN_ID={run_id}")
    print(f"BUNDLE={bundle.resolve()}")
    return 0 if not errors else 1


def run(args: argparse.Namespace) -> int:
    if args.scenario == "default-off":
        return run_default_off_case(args)
    statuses = []
    if args.scenario == "all":
        statuses.append(run_default_off_case(args))
        scenarios = ["authorization-timeout", "authorized", "forged-signature"]
    else:
        scenarios = [args.scenario]
    statuses.extend(run_case(args, scenario) for scenario in scenarios)
    return 0 if all(status == 0 for status in statuses) else 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    run_parser = subparsers.add_parser("run", help="run the pinned BIOS/QEMU authenticated handoff")
    run_parser.add_argument("--qemu", required=True)
    run_parser.add_argument("--share", required=True)
    run_parser.add_argument("--iso", required=True)
    run_parser.add_argument("--build-marker", required=True)
    run_parser.add_argument("--kernel-map", required=True)
    run_parser.add_argument("--output-root", required=True)
    run_parser.add_argument("--timeout", type=float, default=120)
    run_parser.add_argument("--scenario", choices=("all", "default-off", "authorization-timeout", "authorized", "forged-signature"), default="all")
    run_parser.add_argument("--scope", choices=tuple(AUTH_SCOPES), default="init-only-v1")
    verify_parser = subparsers.add_parser("verify", help="independently recompute a saved 9G.5D result")
    verify_parser.add_argument("--bundle", required=True)
    args = parser.parse_args()
    try:
        if args.command == "run":
            return run(args)
        result = verify_completed_bundle(Path(args.bundle))
        print(json.dumps(result, indent=2, sort_keys=True))
        return 0
    except Exception as error:
        print(f"FAIL: {type(error).__name__}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
