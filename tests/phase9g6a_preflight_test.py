#!/usr/bin/env python3
"""Synthetic host-only tests for the 9G.6A read-only two-output preflight."""

from __future__ import annotations

import copy
import hashlib
import struct
import zlib
from pathlib import Path
from typing import Any

import phase9g5b_ownership as phase9g5b
import phase9g5d_ownership as phase9g5d
from phase9g5d_ownership import (
    AuthorizationError,
    GPU_DEVICE as LEGACY_GPU_DEVICE,
    issue_two_output_mutation_authorization,
    launch_fixture,
)
from phase9g6a_two_output_preflight import (
    GPU_DEVICE_ARG,
    GPU_DEVICE_ID,
    GPU_PCI_DEVICE,
    GPU_VENDOR,
    PreflightError,
    PROFILE_ID,
    QEMU_SHA256,
    BIOS_SHA256,
    VGA_ROM_SHA256,
    VGA_DEVICE_ID,
    verify_two_output_preflight,
)
from virtio_gpu_auth_protocol import HostCrypto


RUN_ID = "102030405060708090a0b0c0d0e0f001"
CHALLENGE = "11223344556677889900aabbccddeeff" * 2
OUTPUT0 = (1280, 800)
OUTPUT1 = (1024, 768)
MAX_AGE_MS = 30_000
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
TEST_SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")


def _png_chunk(name: bytes, data: bytes) -> bytes:
    body = name + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def _png(width: int, height: int, color: tuple[int, int, int]) -> bytes:
    row = bytes(color) * width
    raw = b"".join(b"\x00" + row for _ in range(height))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return (PNG_SIGNATURE + _png_chunk(b"IHDR", header) +
            _png_chunk(b"IDAT", zlib.compress(raw)) + _png_chunk(b"IEND", b""))


def _device(*, slot: int, qdev_id: str, vendor: int, device: int,
            pci_class: int, regions: list[dict[str, Any]]) -> dict[str, Any]:
    return {
        "slot": slot,
        "function": 0,
        "qdev_id": qdev_id,
        "id": {"vendor": vendor, "device": device},
        "class_info": {"class": pci_class, "desc": "display controller"},
        "regions": regions,
    }


def _qmp() -> dict[str, Any]:
    devices = [
        _device(slot=2, qdev_id=VGA_DEVICE_ID, vendor=0x1234, device=0x1111,
                pci_class=0x0300,
                regions=[{"bar": 0, "type": "memory", "address": 0xFD000000,
                          "size": 0x01000000}]),
        _device(slot=3, qdev_id=GPU_DEVICE_ID, vendor=GPU_VENDOR, device=GPU_PCI_DEVICE,
                pci_class=0x0380,
                regions=[{"bar": 1, "type": "memory", "address": 0xFEBF1000,
                          "size": 0x1000},
                         {"bar": 4, "type": "memory", "address": 0xFE000000,
                          "size": 0x4000}]),
    ]
    return {
        "run_id": RUN_ID,
        "query-version": {"package": phase9g5b.PINNED_QEMU_PACKAGE},
        "query-status": {"status": "running", "running": True},
        "query-pci": [{"bus": 0, "devices": devices}],
    }


def _launch() -> dict[str, Any]:
    launch = launch_fixture()
    launch["run_id"] = RUN_ID
    launch["authorization_scope"] = "two-output-v3"
    launch["qemu_binary"]["sha256"] = QEMU_SHA256.hex()
    launch["firmware"]["bios"]["sha256"] = BIOS_SHA256.hex()
    launch["firmware"]["standard_vga_option_rom"]["sha256"] = VGA_ROM_SHA256.hex()
    launch["production_iso"]["sha256"] = "c3" * 32
    argv = launch["argv"]
    run_cfg = next(index for index, value in enumerate(argv)
                   if value.startswith("name=opt/org.seyrix/virtio-gpu/run-id,string="))
    argv[run_cfg] = f"name=opt/org.seyrix/virtio-gpu/run-id,string={RUN_ID}"
    gpu_index = argv.index(LEGACY_GPU_DEVICE)
    argv[gpu_index] = GPU_DEVICE_ARG
    trace_index = argv.index("-trace")
    argv[trace_index:trace_index] = [
        "-fw_cfg", "name=opt/org.seyrix/virtio-gpu/authorization-scope,string=two-output-v3",
    ]
    return launch


def _serial() -> str:
    return "\n".join((
        f"SEYRIX_GPU_GATE_READY run_id={RUN_ID} challenge={CHALLENGE} profile={PROFILE_ID} "
        "firmware=BIOS gpu_bdf=0000:00:03.0",
        f"SEYRIX_GPU_GATE_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE} "
        f"evidence_sha256={'d4' * 32} protocol_version=0x0003 "
        "operation=virtio-gpu-two-output-discovery",
        f"SEYRIX_GPU_OUTPUTS_READY run_id={RUN_ID} challenge={CHALLENGE} output_count=2 "
        f"edid_valid_mask=0x3 scanout0_id=0x00 scanout0_enabled=0x1 "
        f"scanout0_x=0x00000000 scanout0_y=0x00000000 "
        f"scanout0_width=0x{OUTPUT0[0]:08x} scanout0_height=0x{OUTPUT0[1]:08x} "
        f"scanout0_edid_valid=0x1 scanout1_id=0x01 scanout1_enabled=0x1 "
        f"scanout1_x=0x{OUTPUT0[0]:08x} scanout1_y=0x00000000 "
        f"scanout1_width=0x{OUTPUT1[0]:08x} scanout1_height=0x{OUTPUT1[1]:08x} "
        "scanout1_edid_valid=0x1",
        f"SEYRIX_GPU_STAGE2_WAIT run_id={RUN_ID} challenge={CHALLENGE} max_age_ms=30000",
    ))


def _capture(device: str, head: int, width: int, height: int,
             color: tuple[int, int, int]) -> dict[str, Any]:
    return {"run_id": RUN_ID, "device": device, "head": head, "format": "png",
            "png": _png(width, height, color)}


def _fixture() -> dict[str, Any]:
    qmp = _qmp()
    return {
        "launch": _launch(),
        "qmp_before": copy.deepcopy(qmp),
        "qmp_after": copy.deepcopy(qmp),
        "guest_serial": _serial(),
        "trace_text": "\n".join((
            "virtio_gpu_cmd_get_display_info",
            "virtio_gpu_cmd_get_edid scanout 0",
            "virtio_gpu_cmd_get_edid scanout 1",
        )),
        "standard_vga_before": _capture(VGA_DEVICE_ID, 0, 1280, 800, (12, 34, 56)),
        "standard_vga_after": _capture(VGA_DEVICE_ID, 0, 1280, 800, (12, 34, 56)),
        "virtio_head_pngs": {
            0: _capture(GPU_DEVICE_ID, 0, *OUTPUT0, (255, 0, 0)),
            1: _capture(GPU_DEVICE_ID, 1, *OUTPUT1, (0, 0, 255)),
        },
    }


def _verify(fixture: dict[str, Any]) -> dict[str, Any]:
    return verify_two_output_preflight(**fixture)


def _must_reject(name: str, mutate) -> None:
    fixture = _fixture()
    mutate(fixture)
    try:
        _verify(fixture)
    except PreflightError:
        return
    raise AssertionError(f"preflight accepted invalid fixture: {name}")


def _verified_stage1(fixture: dict[str, Any]) -> dict[str, Any]:
    launch = copy.deepcopy(fixture["launch"])
    ready = {
        "challenge": CHALLENGE,
        "gpu_class": "0x03", "gpu_subclass": "0x80", "gpu_prog_if": "0x00",
        "gpu_bar1": "0xfebf1000", "gpu_bar1_size": "0x1000",
        "gpu_bar4": "0xfe000000", "gpu_bar4_size": "0x4000",
        "gpu_command": "0x0103",
        "vga_class": "0x03", "vga_subclass": "0x00", "vga_prog_if": "0x00",
        "vga_bar0": "0xfd000000", "vga_bar0_size": "0x01000000",
        "vga_command": "0x0103",
        "fb_base": "0xfd000000", "fb_bytes": "0x003e8000",
        "fb_width": "0x00000500", "fb_height": "0x00000320",
        "fb_pitch": "0x00001400", "fb_bpp": "0x20",
        "fb_selected": "0x00", "fb_count": "0x01",
        "fb_mapping_stable": "0x01",
    }
    return {
        "launch": launch,
        "ready": ready,
        "evidence": {"iso_sha256": launch["production_iso"]["sha256"]},
        "evidence_sha256": "d4" * 32,
    }


def _fixture_with_stage1_artifacts() -> dict[str, Any]:
    fixture = _fixture()
    fixture["launch"]["build_marker"] = {"sha256": "a6" * 32}
    fixture["launch"]["kernel_map"] = {"sha256": "b7" * 32}
    return fixture


def _must_reject_stage2(name: str, verified: dict[str, Any],
                        preflight_inputs: dict[str, Any], signer: HostCrypto,
                        *, age_ms: int = 0) -> None:
    try:
        issue_two_output_mutation_authorization(
            verified, signer, preflight_inputs=preflight_inputs, age_ms=age_ms)
    except AuthorizationError:
        return
    raise AssertionError(f"stage-2 issuer accepted invalid authorization context: {name}")


def _test_stage2_issuer() -> int:
    library = Path(__file__).resolve().parents[1] / "build" / "virtio_gpu_auth_test.dll"
    signer = HostCrypto(seed=TEST_SEED, library_path=library)
    original_pin = phase9g5d.PUBLIC_KEY_SHA256
    # Exercise the normal pinned-key checks with the RFC test signer used by
    # the host-only verifier DLL. The production pin is restored before exit.
    phase9g5d.PUBLIC_KEY_SHA256 = hashlib.sha256(signer.trusted_public_key()).hexdigest()
    try:
        fixture = _fixture_with_stage1_artifacts()
        verified = _verified_stage1(fixture)
        frame, claims, preflight, stage2_evidence = issue_two_output_mutation_authorization(
            verified, signer, preflight_inputs=fixture, age_ms=MAX_AGE_MS)
        accepted, error = signer.verify_frame(frame, claims, age_ms=MAX_AGE_MS)
        if not accepted or error != 0 or len(frame) != 509:
            raise AssertionError(f"valid stage-2 signing result failed guest verification: {error}")
        if preflight["run_id"] != RUN_ID or preflight["challenge"] != CHALLENGE or \
           claims["two_output"]["modes"] != [
               {"x": 0, "y": 0, "width": OUTPUT0[0], "height": OUTPUT0[1]},
               {"x": OUTPUT0[0], "y": 0, "width": OUTPUT1[0], "height": OUTPUT1[1]},
           ] or claims["two_output"]["per_output_max_bytes"] != [16384, 16384] or \
           stage2_evidence["two_output_preflight"] != preflight or \
           stage2_evidence["stage2_host_age_ms"] != MAX_AGE_MS or \
           stage2_evidence["stage2_age_origin"] != "host-monotonic-after-SEYRIX_GPU_STAGE2_WAIT":
            raise AssertionError("stage-2 grant did not bind its verified preflight or bounded resource claim")

        # The preflight is individually valid, but it must belong to the challenge
        # from the independently verified stage-1 run before a mutation grant issues.
        mismatched_challenge = copy.deepcopy(verified)
        mismatched_challenge["ready"]["challenge"] = "ee" * 32
        _must_reject_stage2("stage1-preflight-challenge-mismatch", mismatched_challenge,
                            _fixture_with_stage1_artifacts(), signer)

        mismatched_artifact = copy.deepcopy(verified)
        mismatched_artifact["evidence"]["iso_sha256"] = "dd" * 32
        _must_reject_stage2("production-artifact-mismatch", mismatched_artifact,
                            _fixture_with_stage1_artifacts(), signer)

        mismatched_stage1_acceptance = _fixture_with_stage1_artifacts()
        mismatched_stage1_acceptance["guest_serial"] = mismatched_stage1_acceptance[
            "guest_serial"].replace("d4" * 32, "e3" * 32)
        _must_reject_stage2("stage1-evidence-acceptance-mismatch", verified,
                            mismatched_stage1_acceptance, signer)

        _must_reject_stage2("expired-host-age", verified, _fixture_with_stage1_artifacts(), signer,
                            age_ms=MAX_AGE_MS + 1)
        print("PASS synthetic stage-2 signer binds same-run preflight and bounded quotas")
        print("PASS stage-2 signer rejects challenge, artifact, stage-1 evidence, and expiry mismatches")
        return 4
    finally:
        phase9g5d.PUBLIC_KEY_SHA256 = original_pin
        signer.close()


def _test_final_verifier_guards() -> int:
    markers = [
        "SEYRIX_GPU_GATE_PERMIT_ACCEPTED run_id=x",
        "SEYRIX_GPU_OUTPUTS_READY run_id=x",
        "SEYRIX_GPU_STAGE2_WAIT run_id=x",
        "SEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id=x",
        "SEYRIX_GPU_TWO_OUTPUT_ARMED run_id=x",
    ]
    phase9g5d._verify_two_output_marker_order("\n".join(markers))
    try:
        phase9g5d._verify_two_output_marker_order("\n".join(
            markers[:3] + [markers[4], markers[3]]))
    except AuthorizationError:
        pass
    else:
        raise AssertionError("completed-bundle verifier accepted an armed marker before stage-2 acceptance")

    read_only = [
        "virtio_gpu_cmd_get_display_info",
        "virtio_gpu_cmd_get_edid scanout 0",
        "virtio_gpu_cmd_get_edid scanout 1",
    ] * 2
    phase9g5d._verify_two_output_command_allowlist(read_only)
    try:
        phase9g5d._verify_two_output_command_allowlist(read_only + ["virtio_gpu_cmd_get_capset"])
    except AuthorizationError:
        pass
    else:
        raise AssertionError("completed-bundle verifier accepted a GPU command outside the read-only allowlist")
    print("PASS completed-bundle marker order and exact post-gate GPU command allowlist")
    return 2


def run() -> int:
    evidence = _verify(_fixture())
    if evidence["status"] != "PASS_TWO_OUTPUT_PREFLIGHT" or \
       evidence["scanout_ids"] != [0, 1] or \
       evidence["max_outputs"] != 2 or \
       evidence["read_only_commands"] != [
           "virtio_gpu_cmd_get_display_info",
           "virtio_gpu_cmd_get_edid scanout 0",
           "virtio_gpu_cmd_get_edid scanout 1",
       ] or \
       evidence["resource_or_scanout_mutations_before_grant"] != 0:
        raise AssertionError("valid two-output read-only preflight produced incomplete evidence")

    cases = [
        ("one-head-count", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace("output_count=2", "output_count=1"))),
        ("third-head", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace("output_count=2", "output_count=3"))),
        ("disabled-head", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace("scanout1_enabled=0x1", "scanout1_enabled=0x0"))),
        ("incomplete-edid-mask", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace("edid_valid_mask=0x3", "edid_valid_mask=0x1"))),
        ("wrong-run", lambda f: f["qmp_before"].__setitem__("run_id", "ff" * 16)),
        ("wrong-challenge", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace(
                f"SEYRIX_GPU_OUTPUTS_READY run_id={RUN_ID} challenge={CHALLENGE}",
                f"SEYRIX_GPU_OUTPUTS_READY run_id={RUN_ID} challenge={'ee' * 32}"))),
        ("missing-stage2-wait", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace(
                f"SEYRIX_GPU_STAGE2_WAIT run_id={RUN_ID} challenge={CHALLENGE}", ""))),
        ("stage2-wait-challenge-mismatch", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace(
                f"SEYRIX_GPU_STAGE2_WAIT run_id={RUN_ID} challenge={CHALLENGE}",
                f"SEYRIX_GPU_STAGE2_WAIT run_id={RUN_ID} challenge={'ee' * 32}"))),
        ("premature-stage2-acceptance", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"] +
            f"\nSEYRIX_GPU_TWO_OUTPUT_PERMIT_ACCEPTED run_id={RUN_ID} challenge={CHALLENGE} "
            "operation=virtio-gpu-two-outputs")),
        ("wrong-mode-surface-geometry", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace(
                f"scanout1_width=0x{OUTPUT1[0]:08x}",
                f"scanout1_width=0x{OUTPUT1[0] + 1:08x}"))),
        ("mode-over-16mib-guest-claim-bound", lambda f: f.__setitem__(
            "guest_serial", f["guest_serial"].replace(
                f"scanout1_width=0x{OUTPUT1[0]:08x} scanout1_height=0x{OUTPUT1[1]:08x}",
                "scanout1_width=0x00000800 scanout1_height=0x00000801"))),
        ("unexpected-gpu-bdf", lambda f: f["qmp_before"]["query-pci"][0]["devices"][1].__setitem__("slot", 4)),
        ("extra-display-function", lambda f: f["qmp_before"]["query-pci"][0]["devices"].append(
            _device(slot=5, qdev_id="unexpected-display", vendor=0x1AF4, device=0x1050,
                    pci_class=0x0380, regions=[]))),
        ("premature-resource-mutation", lambda f: f.__setitem__(
            "trace_text", f["trace_text"] + "\nvirtio_gpu_cmd_resource_create_2d")),
        ("premature-scanout-mutation", lambda f: f.__setitem__(
            "trace_text", f["trace_text"] + "\nvirtio_gpu_cmd_set_scanout")),
        ("standard-vga-pixels-changed", lambda f: f.__setitem__(
            "standard_vga_after", _capture(VGA_DEVICE_ID, 0, 1280, 800, (1, 2, 3)))),
        ("missing-virtio-head-capture", lambda f: f["virtio_head_pngs"].pop(1)),
    ]
    for name, mutate in cases:
        _must_reject(name, mutate)

    stage2_case_count = _test_stage2_issuer()
    verifier_guard_count = _test_final_verifier_guards()

    print("PASS synthetic two-output preflight")
    for name, _ in cases:
        print(f"PASS preflight-reject-{name}")
    print(f"PREFLIGHT_NEGATIVE_CASES={len(cases)}")
    print(f"STAGE2_SIGNER_NEGATIVE_CASES={stage2_case_count}")
    print(f"COMPLETION_VERIFIER_NEGATIVE_CASES={verifier_guard_count}")
    return 0


if __name__ == "__main__":
    raise SystemExit(run())
