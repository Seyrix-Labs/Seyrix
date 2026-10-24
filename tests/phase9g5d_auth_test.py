#!/usr/bin/env python3
"""Deterministic tests for the guest Ed25519 authorization parser and gate."""

from __future__ import annotations

import copy
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import virtio_gpu_auth_protocol as protocol
from virtio_gpu_auth_protocol import HostCrypto, default_claims, encode_manifest
from phase9g5d_ownership import AuthorizationError, launch_fixture, verify_supported_argv


TEST_SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
TEST_PUBLIC = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
ERROR = {
    "replay": 1,
    "length": 2,
    "version": 3,
    "signature": 4,
    "run-id": 5,
    "challenge": 6,
    "profile": 7,
    "qemu": 8,
    "firmware": 9,
    "device": 10,
    "framebuffer": 11,
    "scope": 12,
}


def run() -> int:
    production_source = (Path(__file__).resolve().parents[1] /
                         "kernel" / "drivers" / "virtio_gpu.c").read_text(encoding="utf-8")
    pinned_hashes = {
        "profile_hash": protocol.PROFILE_SHA256,
        "qemu_hash": protocol.QEMU_SHA256,
        "bios_hash": protocol.BIOS_SHA256,
        "vga_rom_hash": protocol.VGA_ROM_SHA256,
    }
    for name, expected in pinned_hashes.items():
        match = re.search(rf"static const uint8_t {name}\[32\] = \{{([^}}]+)\}}",
                          production_source, flags=re.DOTALL)
        actual = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})", match.group(1))) if match else b""
        if actual != expected:
            raise AssertionError(f"guest-pinned {name} differs from the authenticated host profile")
    if default_claims(bytes(16), bytes(32))["gpu"]["subclass"] != 0x80:
        raise AssertionError("host claim fixture does not preserve QEMU VirtIO-GPU subclass 0x80")

    library = Path(__file__).resolve().parents[1] / "build" / "virtio_gpu_auth_test.dll"
    crypto = HostCrypto(seed=TEST_SEED, library_path=library)
    if not crypto.rfc8032_test():
        raise AssertionError("Monocypher did not verify the RFC 8032 Ed25519 empty-message vector")
    if crypto.derive_public() != TEST_PUBLIC or not crypto.verify_public_pin():
        raise AssertionError("host test key does not match the fixture guest pin")

    claims = default_claims(bytes.fromhex("102030405060708090a0b0c0d0e0f001"),
                            bytes.fromhex("11223344556677889900aabbccddeeff" * 2))
    body = encode_manifest(claims)
    valid = body + crypto.sign(body)
    cases: list[tuple[str, bytes, dict, int]] = []

    altered_signature = bytearray(valid)
    altered_signature[-1] ^= 0x80
    cases.append(("forged-signature", bytes(altered_signature), claims, ERROR["signature"]))

    altered_body = bytearray(body)
    altered_body[248 + 14] ^= 0x01
    cases.append(("unsigned-altered-claim", bytes(altered_body) + valid[360:], claims,
                  ERROR["signature"]))

    altered_claims = copy.deepcopy(claims)
    altered_claims["gpu"]["bar1_base"] += 0x1000
    changed_claim_body = encode_manifest(altered_claims)
    cases.append(("signed-device-mismatch", changed_claim_body + crypto.sign(changed_claim_body),
                  claims, ERROR["device"]))

    changed_framebuffer = copy.deepcopy(claims)
    changed_framebuffer["framebuffer"]["physical"] += 0x1000
    framebuffer_body = encode_manifest(changed_framebuffer)
    cases.append(("signed-framebuffer-mismatch", framebuffer_body + crypto.sign(framebuffer_body),
                  claims, ERROR["framebuffer"]))

    changed_qemu = copy.deepcopy(claims)
    changed_qemu["qemu_sha256"] = bytes.fromhex("42" * 32)
    qemu_body = encode_manifest(changed_qemu)
    cases.append(("signed-qemu-identity-mismatch", qemu_body + crypto.sign(qemu_body),
                  claims, ERROR["qemu"]))
    changed_firmware = copy.deepcopy(claims)
    changed_firmware["bios_sha256"] = bytes.fromhex("43" * 32)
    firmware_body = encode_manifest(changed_firmware)
    cases.append(("signed-firmware-mismatch", firmware_body + crypto.sign(firmware_body),
                  claims, ERROR["firmware"]))

    cases.append(("truncated-frame", valid[:-1], claims, ERROR["length"]))
    cases.append(("oversized-frame", valid + bytes(89), claims, ERROR["length"]))
    bad_length = bytearray(valid)
    bad_length[6:8] = (360).to_bytes(2, "big")
    cases.append(("malformed-declared-length", bytes(bad_length), claims, ERROR["length"]))
    bad_version = bytearray(valid)
    bad_version[4:6] = (4).to_bytes(2, "big")
    cases.append(("unsupported-version", bytes(bad_version), claims, ERROR["version"]))

    nonzero_reserved = bytearray(body)
    nonzero_reserved[357] = 1
    reserved_body = bytes(nonzero_reserved)
    cases.append(("nonzero-reserved-field", reserved_body + crypto.sign(reserved_body),
                  claims, ERROR["scope"]))

    stale = copy.deepcopy(claims)
    stale["challenge"] = bytes.fromhex("a5" * 32)
    cases.append(("stale-challenge", valid, stale, ERROR["challenge"]))
    other_run = copy.deepcopy(claims)
    other_run["run_id"] = bytes.fromhex("fe" * 16)
    cases.append(("cross-run-replay", valid, other_run, ERROR["run-id"]))
    wrong_profile = copy.deepcopy(claims)
    wrong_profile["profile_sha256"] = bytes.fromhex("5c" * 32)
    cases.append(("unsupported-profile", valid, wrong_profile, ERROR["profile"]))

    wrong_seed = bytes.fromhex("01" * 32)
    cases.append(("wrong-signing-key", body + crypto.sign(body, wrong_seed), claims,
                  ERROR["signature"]))

    unsupported_operation = copy.deepcopy(claims)
    unsupported_operation["operation"] = protocol.OPERATION_GPU_RESOURCE_2D
    operation_body = encode_manifest(unsupported_operation)
    cases.append(("unsupported-operation", operation_body + crypto.sign(operation_body), claims,
                  ERROR["scope"]))

    scoped_resource = copy.deepcopy(claims)
    scoped_resource["protocol_version"] = protocol.VERSION_SCOPED
    scoped_resource["operation"] = protocol.OPERATION_GPU_RESOURCE_2D
    resource_body = encode_manifest(scoped_resource)
    resource_frame = resource_body + crypto.sign(resource_body)
    resource_ok, resource_error = crypto.verify_frame(resource_frame, scoped_resource)
    if not resource_ok or resource_error != 0:
        raise AssertionError(f"version-2 resource-only grant failed: accepted={resource_ok}, error={resource_error}")

    scoped_scanout = copy.deepcopy(claims)
    scoped_scanout["protocol_version"] = protocol.VERSION_SCOPED
    scoped_scanout["operation"] = protocol.OPERATION_GPU_SCANOUT
    scanout_body = encode_manifest(scoped_scanout)
    scanout_frame = scanout_body + crypto.sign(scanout_body)
    scanout_ok, scanout_error = crypto.verify_frame(scanout_frame, scoped_scanout)
    if not scanout_ok or scanout_error != 0:
        raise AssertionError(f"version-2 scanout grant failed: accepted={scanout_ok}, error={scanout_error}")

    v2_init = copy.deepcopy(claims)
    v2_init["protocol_version"] = protocol.VERSION_SCOPED
    v2_init_body = encode_manifest(v2_init)
    cases.append(("version-2-initialization-scope-rejected",
                  v2_init_body + crypto.sign(v2_init_body), v2_init,
                  ERROR["scope"]))
    bad_verifier_result = copy.deepcopy(claims)
    bad_verifier_result["verifier_result"] = 0
    result_body = encode_manifest(bad_verifier_result)
    cases.append(("unsupported-verifier-result", result_body + crypto.sign(result_body), claims,
                  ERROR["scope"]))

    replay_ok, replay_error = crypto.verify_frame(valid, claims, second_attempt=True)
    if replay_ok or replay_error != ERROR["replay"]:
        raise AssertionError(f"same-session replay was not rejected: accepted={replay_ok}, error={replay_error}")

    good, good_error = crypto.verify_frame(valid, claims)
    if not good or good_error != 0:
        raise AssertionError(f"valid RFC-key grant did not verify: accepted={good}, error={good_error}")

    for name, frame, expected, error in cases:
        accepted, actual_error = crypto.verify_frame(frame, expected)
        if accepted or actual_error != error:
            raise AssertionError(
                f"{name} was not rejected as expected: accepted={accepted}, error={actual_error}, expected={error}")

    verify_supported_argv(launch_fixture())
    for scope_name, scope_value in (("resources-v2", "resources-v2"),
                                    ("scanout-v2", "scanout-v2")):
        scoped_launch = launch_fixture()
        scoped_launch["authorization_scope"] = scope_name
        insertion = scoped_launch["argv"].index("-trace")
        scoped_launch["argv"][insertion:insertion] = [
            "-fw_cfg", f"name=opt/org.seyrix/virtio-gpu/authorization-scope,string={scope_value}"]
        verify_supported_argv(scoped_launch)
    bad_scope_launch = launch_fixture()
    bad_scope_launch["authorization_scope"] = "resource-and-scanout"
    try:
        verify_supported_argv(bad_scope_launch)
    except AuthorizationError:
        pass
    else:
        raise AssertionError("unversioned combined operation scope was accepted")
    mismatched_scope_launch = launch_fixture()
    mismatched_scope_launch["authorization_scope"] = "resources-v2"
    insertion = mismatched_scope_launch["argv"].index("-trace")
    mismatched_scope_launch["argv"][insertion:insertion] = [
        "-fw_cfg", "name=opt/org.seyrix/virtio-gpu/authorization-scope,string=scanout-v2"]
    try:
        verify_supported_argv(mismatched_scope_launch)
    except AuthorizationError:
        pass
    else:
        raise AssertionError("QEMU scope selector mismatch was accepted")
    profile_cases = []
    profile_cases.append(("wrong-cpu", lambda launch: launch["argv"].__setitem__(
        launch["argv"].index("-cpu") + 1, "qemu64")))
    profile_cases.append(("seeded-rdrand", lambda launch: launch["argv"].extend(["-seed", "7"])))
    profile_cases.append(("replay-mode", lambda launch: launch["argv"].extend(["-replay", "play,file=x"])))
    profile_cases.append(("disk-device", lambda launch: launch["argv"].extend(["-drive", "file=disk.img"])))
    profile_cases.append(("equals-form-device", lambda launch: launch["argv"].__setitem__(
        launch["argv"].index("-device"), "-device=virtio-gpu-pci,id=rogue")))
    profile_cases.append(("config-injection", lambda launch: launch["argv"].extend(["-readconfig", "host.cfg"])))
    profile_cases.append(("machine-alias", lambda launch: launch["argv"].__setitem__(
        launch["argv"].index("-machine"), "-M")))
    profile_cases.append(("unsupported-firmware-profile", lambda launch: launch.__setitem__(
        "firmware_mode", "UEFI")))
    profile_cases.append(("wrong-serial-endpoint", lambda launch: launch["serial_endpoint"].__setitem__(
        "host", "0.0.0.0")))
    for name, mutate in profile_cases:
        launch = launch_fixture()
        mutate(launch)
        try:
            verify_supported_argv(launch)
        except AuthorizationError:
            pass
        else:
            raise AssertionError(f"unsupported QEMU profile was accepted: {name}")

    crypto.close()
    print("PASS RFC8032-vector and production-verifier fixture pin")
    print("PASS guest and host QEMU/firmware/profile pin consistency")
    print("PASS valid grant")
    print("PASS version-2 resource-only grant")
    print("PASS version-2 scanout grant")
    for name, _, _, _ in cases:
        print(f"PASS {name}")
    print("PASS same-session-replay")
    print("PASS exact-BIOS-TCG-RDRAND-argv")
    print("PASS versioned-resource-and-scanout-QEMU-scope-argv")
    print("PASS unversioned-or-mismatched-scope-rejected")
    for name, _ in profile_cases:
        print(f"PASS profile-reject-{name}")
    print(f"AUTH_NEGATIVE_CASES={len(cases) + 1}")
    print(f"PROFILE_NEGATIVE_CASES={len(profile_cases)}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(run())
    except Exception as error:
        print(f"FAIL {type(error).__name__}: {error}", file=sys.stderr)
        raise
