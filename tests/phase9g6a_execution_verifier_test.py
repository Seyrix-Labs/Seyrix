#!/usr/bin/env python3
"""Signing-free host tests for the bounded two-output completion verifier."""

from __future__ import annotations

import copy
import json
import struct
import sys
import zlib
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import Any

import phase9g5d_ownership as ownership
from phase9g6a_preflight_test import RUN_ID, _qmp
from phase9g6a_auth_test import TEST_SEED
from virtio_gpu_auth_protocol import (
    HostCrypto,
    TWO_OUTPUT_COMMIT_MAGIC,
    TWO_OUTPUT_HOST_ACK_BYTES,
    TWO_OUTPUT_START_MAGIC,
    build_two_output_host_ack,
)


CHALLENGE = "11223344556677889900aabbccddeeff" * 2
READ_PASS = ownership._two_output_read_only_pass()
LIFECYCLE = ownership._two_output_execution_commands([1, 2])
ACK_EVIDENCE = "ab" * 32


def _must_reject(name: str, operation) -> None:
    try:
        operation()
    except ownership.AuthorizationError:
        return
    raise AssertionError(f"completion verifier accepted invalid fixture: {name}")


def _trace_fixture() -> dict[str, str]:
    preflight = "\n".join(READ_PASS)
    armed = "\n".join(READ_PASS * 2)
    present = "\n".join(READ_PASS * 2 + LIFECYCLE[:10])
    complete = "\n".join(READ_PASS * 2 + LIFECYCLE)
    return {
        "preflight_trace": preflight,
        "armed_trace": armed,
        "present_trace": present,
        "complete_trace": complete,
        "full_trace": complete,
    }


def _test_trace_and_markers() -> int:
    trace = _trace_fixture()
    verified = ownership._verify_two_output_execution_trace(**trace, resource_ids=[1, 2])
    if len(verified["mutation_commands"]) != 16:
        raise AssertionError("trace verifier did not return the bounded 16-command lifecycle")

    extra_vga_write = dict(trace)
    extra_vga_write["full_trace"] += "\npci_cfg_write VGA 0x04\n"
    _must_reject("Standard VGA changed", lambda: ownership._verify_two_output_execution_trace(
        **extra_vga_write, resource_ids=[1, 2]))

    reordered = dict(trace)
    commands = reordered["present_trace"].splitlines()
    commands[-1], commands[-2] = commands[-2], commands[-1]
    reordered["present_trace"] = "\n".join(commands)
    _must_reject("mutations out of order", lambda: ownership._verify_two_output_execution_trace(
        **reordered, resource_ids=[1, 2]))

    _must_reject("unexpected command", lambda: ownership._verify_two_output_execution_trace(
        **trace, resource_ids=[1, 3]))

    serial = "\n".join((
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_ARMED run_id={RUN_ID} output_count=2 resource_commands=0 scanout_commands=0",
        f"SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_RESOURCE run_id={RUN_ID} output=0x0 scanout_id=0x00 resource_id=0x00000001 "
        "format=XRGB8888 width=64 height=64 bytes=16384 pages=4 pattern_fnv64=0x0000000000000111",
        f"SEYRIX_GPU_TWO_OUTPUT_RESOURCE run_id={RUN_ID} output=0x1 scanout_id=0x01 resource_id=0x00000002 "
        "format=XRGB8888 width=64 height=64 bytes=16384 pages=4 pattern_fnv64=0x0000000000000222",
        f"SEYRIX_GPU_TWO_OUTPUT_PRESENTED run_id={RUN_ID} challenge={CHALLENGE} output_count=2 "
        "output0_resource=0x00000001 output1_resource=0x00000002 "
        "output0_pattern_fnv64=0x0000000000000111 output1_pattern_fnv64=0x0000000000000222",
        f"SEYRIX_GPU_TWO_OUTPUT_COMPLETE run_id={RUN_ID} challenge={CHALLENGE} output_count=2 "
        "output0_resource=0x00000001 output1_resource=0x00000002 "
        "resources_remaining=0 backing_pages_remaining=0 dma_quarantined=0",
    ))
    if ownership._verify_two_output_execution_markers(
            serial, run_id=RUN_ID, challenge=CHALLENGE) != [1, 2]:
        raise AssertionError("valid guest execution markers lost output/resource attribution")
    _must_reject("wrong challenge", lambda: ownership._verify_two_output_execution_markers(
        serial, run_id=RUN_ID, challenge="ee" * 32))
    _must_reject("wrong output attribution", lambda: ownership._verify_two_output_execution_markers(
        serial.replace("output=0x1 scanout_id=0x01", "output=0x0 scanout_id=0x01"),
        run_id=RUN_ID, challenge=CHALLENGE))
    _must_reject("incomplete cleanup", lambda: ownership._verify_two_output_execution_markers(
        serial.replace("resources_remaining=0", "resources_remaining=1"),
        run_id=RUN_ID, challenge=CHALLENGE))
    _must_reject("failure marker", lambda: ownership._verify_two_output_execution_markers(
        serial + f"\nSEYRIX_GPU_TWO_OUTPUT_FAILED run_id={RUN_ID} stage=cleanup reset=1 quarantined=0",
        run_id=RUN_ID, challenge=CHALLENGE))
    return 7


def _start_barrier_fixture() -> dict[str, Any]:
    preflight_serial = "\n".join((
        f"SEYRIX_GPU_GATE_PERMIT_ACCEPTED run_id={RUN_ID}",
        f"SEYRIX_GPU_OUTPUTS_READY run_id={RUN_ID}",
        f"SEYRIX_GPU_STAGE2_WAIT run_id={RUN_ID} challenge={CHALLENGE} max_age_ms=30000",
    ))
    guest_serial = preflight_serial + "\n" + "\n".join((
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_ARMED run_id={RUN_ID} output_count=2 "
        "resource_commands=0 scanout_commands=0",
    ))
    preflight_qmp = _qmp()
    preflight_qmp["run_id"] = RUN_ID
    preflight_qmp["query-status"] = {"running": True, "status": "running"}
    armed_qmp = copy.deepcopy(preflight_qmp)
    return {
        "preflight_trace": "\n".join(READ_PASS),
        "armed_trace": "\n".join(READ_PASS * 2),
        "preflight_qmp": preflight_qmp,
        "armed_qmp": armed_qmp,
        "preflight_serial": preflight_serial,
        "guest_serial": guest_serial,
        "run_id": RUN_ID,
        "challenge": CHALLENGE,
    }


def _check_start_barrier(fixture: dict[str, Any]) -> None:
    result = ownership._verify_two_output_start_barrier(**fixture)
    if result is not None:
        raise AssertionError("start-barrier verifier unexpectedly returned a host token")


def _test_start_barrier_and_guest_ack_markers() -> int:
    fixture = _start_barrier_fixture()
    _check_start_barrier(fixture)
    cases = 1

    changed = copy.deepcopy(fixture)
    changed["armed_trace"] += "\nvirtio_gpu_cmd_resource_create_2d res 1, format 2, w 64, h 64\n"
    _must_reject("pre-ack resource command in armed trace", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["armed_trace"] += "\npci_cfg_write GPU 0x04\n"
    _must_reject("PCI mutation before START", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["preflight_trace"] = "\n".join(READ_PASS[:-1])
    _must_reject("incorrect read-only preflight trace", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["armed_qmp"]["query-pci"][0]["devices"][1]["regions"][0]["address"] += 0x1000
    _must_reject("changed QMP BAR topology", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["armed_qmp"]["run_id"] = "ff" * 16
    _must_reject("armed QMP run mismatch", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["preflight_qmp"]["run_id"] = "ff" * 16
    _must_reject("preflight QMP run mismatch", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["preflight_qmp"]["query-status"]["running"] = False
    _must_reject("halted preflight QMP snapshot", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["guest_serial"] = changed["guest_serial"].replace(
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={'ee' * 32}")
    _must_reject("same-run permit challenge mismatch", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["guest_serial"] = changed["guest_serial"].replace(
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}",
        f"SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={'ff' * 16} challenge={CHALLENGE}")
    _must_reject("same-run permit run mismatch", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["guest_serial"] += "\n" + changed["guest_serial"].splitlines()[-1]
    _must_reject("duplicate ARMED marker", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["guest_serial"] += (
        f"\nSEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}")
    _must_reject("guest crossed START before signed host acknowledgment", lambda: _check_start_barrier(changed))
    cases += 1

    changed = copy.deepcopy(fixture)
    changed["guest_serial"] = changed["guest_serial"].replace(
        changed["preflight_serial"], "unrelated prior run transcript")
    _must_reject("guest serial is not the same-run preflight prefix", lambda: _check_start_barrier(changed))
    cases += 1

    start_accepted = (
        f"SEYRIX_GPU_TWO_OUTPUT_START_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}")
    commit_accepted = (
        f"SEYRIX_GPU_TWO_OUTPUT_START_COMMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE}")
    accepted_serial = fixture["guest_serial"] + "\n" + start_accepted
    ownership._verify_two_output_start_accepted(
        accepted_serial, run_id=RUN_ID, challenge=CHALLENGE)
    cases += 1
    committed_serial = accepted_serial + "\n" + commit_accepted
    ownership._verify_two_output_start_commit_accepted(
        committed_serial, run_id=RUN_ID, challenge=CHALLENGE)
    cases += 1

    for name, serial, verify in (
        ("missing START acceptance", fixture["guest_serial"], "start"),
        ("wrong START challenge", accepted_serial.replace(CHALLENGE, "ee" * 32), "start"),
        ("wrong START run", accepted_serial.replace(RUN_ID, "ff" * 16), "start"),
        ("duplicate START acceptance", accepted_serial + "\n" + start_accepted, "start"),
        ("forged START marker field", accepted_serial.replace(
            start_accepted, start_accepted + " forged=1"), "start"),
        ("START acceptance before ARMED", "\n".join((start_accepted, fixture["guest_serial"])), "start"),
        ("COMMIT acceptance without marker", accepted_serial, "commit"),
        ("duplicate COMMIT acceptance", committed_serial + "\n" + commit_accepted, "commit"),
        ("wrong COMMIT challenge", committed_serial.replace(
            commit_accepted, commit_accepted.replace(CHALLENGE, "ee" * 32)), "commit"),
        ("wrong COMMIT run", committed_serial.replace(
            commit_accepted, commit_accepted.replace(RUN_ID, "ff" * 16)), "commit"),
        ("COMMIT acceptance before START", fixture["guest_serial"] + "\n" +
         commit_accepted + "\n" + start_accepted, "commit"),
        ("resource marker before COMMIT", committed_serial.replace(
            commit_accepted, "SEYRIX_GPU_TWO_OUTPUT_RESOURCE run_id=" + RUN_ID +
            " output=0x0 scanout_id=0x00 resource_id=0x00000001 format=XRGB8888 "
            "width=64 height=64 bytes=16384 pages=4 pattern_fnv64=0x0000000000000111" +
            "\n" + commit_accepted), "commit"),
    ):
        if verify == "commit":
            operation = lambda serial=serial: ownership._verify_two_output_start_commit_accepted(
                serial, run_id=RUN_ID, challenge=CHALLENGE)
        else:
            operation = lambda serial=serial: ownership._verify_two_output_start_accepted(
                serial, run_id=RUN_ID, challenge=CHALLENGE)
        _must_reject(name, operation)
        cases += 1

    return cases


def _test_signed_host_acknowledgments() -> int:
    library = Path(__file__).resolve().parents[1] / "build" / "virtio_gpu_auth_test.dll"
    crypto = HostCrypto(seed=TEST_SEED, library_path=library)
    cases = 0
    try:
        start_token = build_two_output_host_ack(
            crypto, TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE)
        commit_token = build_two_output_host_ack(
            crypto, TWO_OUTPUT_COMMIT_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE)
        if len(start_token) != TWO_OUTPUT_HOST_ACK_BYTES or len(commit_token) != TWO_OUTPUT_HOST_ACK_BYTES:
            raise AssertionError("host acknowledgment token is not the fixed-size v1 frame")
        for token, magic, label in (
            (start_token, TWO_OUTPUT_START_MAGIC, "START"),
            (commit_token, TWO_OUTPUT_COMMIT_MAGIC, "COMMIT"),
        ):
            ownership._verify_two_output_host_ack(
                token, magic=magic, run_id=RUN_ID, challenge=CHALLENGE,
                evidence_sha256=ACK_EVIDENCE, verifier=crypto, label=label)
            cases += 1

        invalid_tokens = (
            ("truncated acknowledgment", start_token[:-1], TWO_OUTPUT_START_MAGIC,
             RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("duplicate acknowledgment frames", start_token + start_token, TWO_OUTPUT_START_MAGIC,
             RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("wrong acknowledgment magic", start_token, TWO_OUTPUT_COMMIT_MAGIC,
             RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("tampered signature", start_token[:-1] + bytes([start_token[-1] ^ 1]),
             TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("mismatched run ID", build_two_output_host_ack(
                crypto, TWO_OUTPUT_START_MAGIC, "ff" * 16, CHALLENGE, ACK_EVIDENCE),
             TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("mismatched challenge", build_two_output_host_ack(
                crypto, TWO_OUTPUT_START_MAGIC, RUN_ID, "ee" * 32, ACK_EVIDENCE),
             TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE),
            ("mismatched evidence digest", build_two_output_host_ack(
                crypto, TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, "cd" * 32),
             TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE),
        )
        for name, token, magic, run_id, challenge, evidence in invalid_tokens:
            _must_reject(name, lambda token=token, magic=magic, run_id=run_id,
                         challenge=challenge, evidence=evidence: ownership._verify_two_output_host_ack(
                             token, magic=magic, run_id=run_id, challenge=challenge,
                             evidence_sha256=evidence, verifier=crypto, label="START"))
            cases += 1

        # A valid signature from a different seed is forged relative to the
        # test guest's pinned public key.
        other = HostCrypto(seed=bytes.fromhex("1f" * 32), library_path=library)
        try:
            other_key_token = build_two_output_host_ack(
                other, TWO_OUTPUT_START_MAGIC, RUN_ID, CHALLENGE, ACK_EVIDENCE)
        finally:
            other.close()
        _must_reject("signature from an untrusted key", lambda: ownership._verify_two_output_host_ack(
            other_key_token, magic=TWO_OUTPUT_START_MAGIC, run_id=RUN_ID,
            challenge=CHALLENGE, evidence_sha256=ACK_EVIDENCE,
            verifier=crypto, label="START"))
        cases += 1

        # Swapping only the wire phase tag must not turn a signed COMMIT into START.
        phase_swapped_start = TWO_OUTPUT_START_MAGIC + commit_token[8:]
        phase_swapped_commit = TWO_OUTPUT_COMMIT_MAGIC + start_token[8:]
        _must_reject("phase-swapped signed COMMIT as START", lambda: ownership._verify_two_output_host_ack(
            phase_swapped_start, magic=TWO_OUTPUT_START_MAGIC, run_id=RUN_ID,
            challenge=CHALLENGE, evidence_sha256=ACK_EVIDENCE,
            verifier=crypto, label="START"))
        cases += 1
        _must_reject("phase-swapped signed START as COMMIT", lambda: ownership._verify_two_output_host_ack(
            phase_swapped_commit, magic=TWO_OUTPUT_COMMIT_MAGIC, run_id=RUN_ID,
            challenge=CHALLENGE, evidence_sha256=ACK_EVIDENCE,
            verifier=crypto, label="COMMIT"))
        cases += 1
    finally:
        crypto.close()
    return cases


def _chunk(kind: bytes, data: bytes) -> bytes:
    payload = kind + data
    return struct.pack(">I", len(data)) + payload + struct.pack(">I", zlib.crc32(payload) & 0xFFFFFFFF)


def _png(width: int, height: int, pixels) -> bytes:
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            rows.extend(pixels(x, y))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header) +
            _chunk(b"IDAT", zlib.compress(bytes(rows))) + _chunk(b"IEND", b""))


def _pattern(rotated: bool = False):
    quadrants = ((
        ((0, 0, 255), (255, 255, 255)),
        ((255, 0, 0), (0, 255, 0)),
    ) if rotated else (
        ((255, 0, 0), (0, 255, 0)),
        ((0, 0, 255), (255, 255, 255)),
    ))
    return lambda x, y: quadrants[int(y >= 32)][int(x >= 32)]


def _solid(color: tuple[int, int, int]):
    return lambda _x, _y: color


def _json_bytes(value: Any) -> bytes:
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode("utf-8")


def _screen_fixture(bundle: Path) -> tuple[dict[str, bytes], dict[str, Any]]:
    files = {
        "standard-vga-two-output-before.png": ("seyrix-standard-vga", _solid((12, 34, 56))),
        "standard-vga-two-output-after.png": ("seyrix-standard-vga", _solid((12, 34, 56))),
        "standard-vga-two-output-present.png": ("seyrix-standard-vga", _solid((12, 34, 56))),
        "standard-vga-two-output-complete.png": ("seyrix-standard-vga", _solid((12, 34, 56))),
        "virtio-gpu-head-0-present.png": ("seyrix-virtio-gpu", _pattern(False)),
        "virtio-gpu-head-1-present.png": ("seyrix-virtio-gpu", _pattern(True)),
    }
    screens: dict[str, dict[str, Any]] = {}
    keys = {
        "standard-vga-two-output-present.png": "standard_vga_present",
        "standard-vga-two-output-complete.png": "standard_vga_complete",
        "virtio-gpu-head-0-present.png": "virtio_gpu_head_0_present",
        "virtio-gpu-head-1-present.png": "virtio_gpu_head_1_present",
    }
    for filename, (device, pixel_fn) in files.items():
        width = height = 64
        (bundle / filename).write_bytes(_png(width, height, pixel_fn))
        if filename not in keys:
            continue
        facts = ownership._png_facts(bundle / filename, device)
        if filename.startswith("virtio-gpu-head-"):
            facts["head"] = int(filename.split("-")[3])
        else:
            facts["head"] = 0
        screens[keys[filename]] = ownership._screen_record(facts)

    qmp = _qmp()
    qmp["run_id"] = RUN_ID
    qmp["query-status"] = {"running": True, "status": "running"}
    snapshot = {
        "two-output-completion-evidence.json": _json_bytes({
            "schema": ownership.SCHEMA,
            "status": "PASS_TWO_OUTPUT_EXECUTION",
            "run_id": RUN_ID,
            "challenge": CHALLENGE,
            "screens": screens,
            "standard_vga_pixels_unchanged": True,
            "virtual_surfaces_verified": True,
            "cleanup_complete": True,
        }),
        "two-output-qmp-after.json": _json_bytes(qmp),
        "two-output-qmp-armed.json": _json_bytes(qmp),
        "two-output-qmp-present.json": _json_bytes(qmp),
        "two-output-qmp-complete.json": _json_bytes(qmp),
    }
    return snapshot, screens


def _test_completion_screens() -> int:
    with TemporaryDirectory(prefix="seyrix-9g6a-completion-") as temporary:
        bundle = Path(temporary)
        snapshot, _screens = _screen_fixture(bundle)
        preflight = {"outputs": [
            {"scanout_id": 0, "enabled": 1, "width": 1024, "height": 768},
            {"scanout_id": 1, "enabled": 1, "width": 1024, "height": 768},
        ]}
        result = ownership._verify_two_output_completion_screens(
            bundle, snapshot, run_id=RUN_ID, challenge=CHALLENGE, preflight=preflight)
        if set(result["screens"]) != {
                "standard_vga_present", "standard_vga_complete",
                "virtio_gpu_head_0_present", "virtio_gpu_head_1_present"}:
            raise AssertionError("completion verifier omitted one of the two virtual surfaces or Standard VGA")

        changed = copy.deepcopy(snapshot)
        qmp = _qmp()
        qmp["run_id"] = RUN_ID
        qmp["query-status"] = {"running": True, "status": "running"}
        qmp["query-pci"][0]["devices"][1]["slot"] = 4
        changed["two-output-qmp-complete.json"] = _json_bytes(qmp)
        _must_reject("PCI topology changed", lambda: ownership._verify_two_output_completion_screens(
            bundle, changed, run_id=RUN_ID, challenge=CHALLENGE, preflight=preflight))

        changed_vga = _png(64, 64, _solid((90, 80, 70)))
        (bundle / "standard-vga-two-output-complete.png").write_bytes(changed_vga)
        facts = ownership._png_facts(bundle / "standard-vga-two-output-complete.png",
                                      "seyrix-standard-vga")
        facts["head"] = 0
        evidence = json.loads(snapshot["two-output-completion-evidence.json"])
        evidence["screens"]["standard_vga_complete"] = ownership._screen_record(facts)
        changed_pixels = dict(snapshot)
        changed_pixels["two-output-completion-evidence.json"] = _json_bytes(evidence)
        _must_reject("Standard VGA pixels changed", lambda: ownership._verify_two_output_completion_screens(
            bundle, changed_pixels, run_id=RUN_ID, challenge=CHALLENGE, preflight=preflight))
    return 3


def _test_present_capture_order() -> int:
    original_capture = ownership._qmp_screendump_head
    original_verify = ownership._verify_two_output_present_captures
    with TemporaryDirectory(prefix="seyrix-9g6a-present-capture-") as temporary:
        bundle = Path(temporary)
        calls: list[tuple[str, str, int]] = []

        def capture(_qmp, _path, *, device: str, head: int):
            calls.append(("capture", device, head))
            if device == "seyrix-virtio-gpu" and head == 0:
                raise RuntimeError("injected head 0 capture failure")
            return {"device": device, "head": head}

        def verify(_screens, _preflight):
            calls.append(("verify", "", -1))

        ownership._qmp_screendump_head = capture
        ownership._verify_two_output_present_captures = verify
        try:
            screens, error = ownership._capture_two_output_present_screens(
                object(), bundle, {})
        finally:
            ownership._qmp_screendump_head = original_capture
            ownership._verify_two_output_present_captures = original_verify

        expected = [
            ("capture", "seyrix-standard-vga", 0),
            ("capture", "seyrix-virtio-gpu", 0),
            ("capture", "seyrix-virtio-gpu", 1),
        ]
        if calls != expected or "head 0 capture failure" not in str(error) or \
           set(screens) != {"standard_vga_present", "virtio_gpu_head_1_present"}:
            raise AssertionError("a failed screenshot prevented remaining presentation captures")

        calls.clear()

        def capture_all(_qmp, _path, *, device: str, head: int):
            calls.append(("capture", device, head))
            return {"device": device, "head": head}

        ownership._qmp_screendump_head = capture_all
        ownership._verify_two_output_present_captures = verify
        try:
            _screens, error = ownership._capture_two_output_present_screens(
                object(), bundle, {})
        finally:
            ownership._qmp_screendump_head = original_capture
            ownership._verify_two_output_present_captures = original_verify
        if error is not None or calls != expected + [("verify", "", -1)]:
            raise AssertionError("presentation validation did not follow all required captures")
    return 2


def run() -> int:
    trace_marker_cases = _test_trace_and_markers()
    barrier_cases = _test_start_barrier_and_guest_ack_markers()
    host_ack_cases = _test_signed_host_acknowledgments()
    screen_cases = _test_completion_screens()
    capture_cases = _test_present_capture_order()
    print("PASS bounded two-output trace and marker verification fixtures")
    print("PASS run/challenge-bound START and COMMIT barrier verification fixtures")
    print("PASS signed host acknowledgment verification fixtures")
    print("PASS dual-surface screenshots and unchanged Standard VGA pixel verification fixtures")
    print("PASS all presentation captures are attempted before cleanup after capture failure")
    print(f"EXECUTION_TRACE_MARKER_CASES={trace_marker_cases}")
    print(f"START_BARRIER_MARKER_CASES={barrier_cases}")
    print(f"SIGNED_HOST_ACK_CASES={host_ack_cases}")
    print(f"EXECUTION_SCREEN_CASES={screen_cases}")
    print(f"PRESENT_CAPTURE_ORDER_CASES={capture_cases}")
    return 0


if __name__ == "__main__":
    raise SystemExit(run())
