#!/usr/bin/env python3
"""Host-only negative and compatibility tests for the 9G.6A signed grant."""

from __future__ import annotations

import copy
import hashlib
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))

import virtio_gpu_auth_protocol as protocol
from virtio_gpu_auth_protocol import (
    HostCrypto,
    TWO_OUTPUT_COMMIT_MAGIC,
    TWO_OUTPUT_START_MAGIC,
    build_two_output_host_ack,
    default_claims,
    two_output_claims,
    two_output_host_ack_payload,
)


TEST_SEED = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
TEST_PUBLIC = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
RUN_ID = bytes.fromhex("102030405060708090a0b0c0d0e0f001")
CHALLENGE = bytes.fromhex("11223344556677889900aabbccddeeff" * 2)
ISO_SHA256 = hashlib.sha256(b"production-artifact-fixture").digest()
MAX_AGE_MS = protocol.TWO_OUTPUT_MAX_AGE_MS
COMMAND_MASK = 0x7F
RESOURCE_FORMAT_XRGB8888 = 2

ERROR = {
    "replay": 1,
    "signature": 4,
    "run-id": 5,
    "challenge": 6,
    "profile": 7,
    "qemu": 8,
    "firmware": 9,
    "device": 10,
    "scope": 12,
    "expired": 13,
}


def _two_output_claims(*, operation: int | None = None) -> dict[str, Any]:
    claims = default_claims(RUN_ID, CHALLENGE, iso_sha256=ISO_SHA256)
    if operation == protocol.OPERATION_GPU_DISCOVERY_2_OUTPUTS:
        return two_output_claims(claims, discovery=True)
    return two_output_claims(
        claims,
        mode0={"x": 0, "y": 0, "width": 1280, "height": 800},
        mode1={"x": 1280, "y": 0, "width": 1024, "height": 768},
    )


def _require_accept(crypto: HostCrypto, name: str, claims: dict[str, Any],
                    *, age_ms: int = 0) -> bytes:
    frame = crypto.sign_frame(claims)
    if claims["protocol_version"] == protocol.VERSION_TWO_OUTPUT and \
       len(frame) != protocol.TWO_OUTPUT_FRAME_BYTES:
        raise AssertionError(f"{name} produced {len(frame)} bytes instead of the bounded v3 frame")
    accepted, error = crypto.verify_frame(frame, claims, age_ms=age_ms)
    if not accepted or error != 0:
        raise AssertionError(f"{name} rejected: accepted={accepted}, error={error}")
    return frame


def _require_reject(crypto: HostCrypto, name: str, frame: bytes,
                    expected: dict[str, Any], *, age_ms: int = 0,
                    error: int | None = None) -> None:
    accepted, actual_error = crypto.verify_frame(frame, expected, age_ms=age_ms)
    if accepted or actual_error == 0 or (error is not None and actual_error != error):
        raise AssertionError(
            f"{name} was not rejected as expected: accepted={accepted}, "
            f"error={actual_error}, expected_error={error}")


def _mutated_frame(crypto: HostCrypto, claims: dict[str, Any], mutate) -> bytes:
    changed = copy.deepcopy(claims)
    mutate(changed)
    return crypto.sign_frame(changed)


def run() -> int:
    library = Path(__file__).resolve().parents[1] / "build" / "virtio_gpu_auth_test.dll"
    crypto = HostCrypto(seed=TEST_SEED, library_path=library)
    try:
        if crypto.derive_public() != TEST_PUBLIC or not crypto.verify_public_pin():
            raise AssertionError("host fixture key differs from the test guest pin")

        # Preserve the exact 9G.5E single-output grant formats and operation scopes.
        legacy_init = default_claims(RUN_ID, CHALLENGE, iso_sha256=ISO_SHA256)
        legacy_init_frame = _require_accept(crypto, "legacy-9G5E-init-only", legacy_init)
        if int.from_bytes(legacy_init_frame[6:8], "big") != protocol.FRAME_BYTES:
            raise AssertionError("legacy 9G.5E frame length field changed from its 424-byte wire format")
        for name, operation in (("legacy-9G5E-resource-only", protocol.OPERATION_GPU_RESOURCE_2D),
                                ("legacy-9G5E-scanout", protocol.OPERATION_GPU_SCANOUT)):
            legacy = copy.deepcopy(legacy_init)
            legacy["protocol_version"] = protocol.VERSION_SCOPED
            legacy["operation"] = operation
            _require_accept(crypto, name, legacy)
            if "two_output" in legacy:
                raise AssertionError(f"{name} unexpectedly contains a v3 output claim")

        valid = _two_output_claims()
        scope = valid["two_output"]
        if (scope["max_outputs"], scope["output_count"], scope["scanout_ids"],
            scope["per_output_max_resources"], scope["per_output_max_bytes"],
            scope["per_output_max_pages"], scope["aggregate_max_resources"],
            scope["aggregate_max_bytes"], scope["aggregate_max_pages"],
            scope["command_mask"]) != (2, 2, [0, 1], [1, 1], [16384, 16384], [4, 4],
                                         2, 32768, 8, COMMAND_MASK):
            raise AssertionError("two-output claim fixture differs from the bounded grant")
        if scope["modes"] == [{"x": 0, "y": 0, "width": 64, "height": 64},
                              {"x": 64, "y": 0, "width": 64, "height": 64}]:
            raise AssertionError("observed output modes must remain distinct from the 64x64 test resources")
        if protocol.TWO_OUTPUT_FRAME_BYTES > protocol.MAX_FRAME_BYTES:
            raise AssertionError("two-output grant exceeds the fixed transport ceiling")
        valid_frame = _require_accept(crypto, "valid-two-output-mutation", valid)
        if int.from_bytes(valid_frame[6:8], "big") != protocol.TWO_OUTPUT_FRAME_BYTES:
            raise AssertionError("v3 frame length field does not bind the complete signed transport frame")
        _require_accept(crypto, "valid-two-output-within-age-window", valid, age_ms=MAX_AGE_MS - 1)
        _require_accept(crypto, "valid-two-output-at-age-boundary", valid, age_ms=MAX_AGE_MS)
        if valid_frame[184:216] != ISO_SHA256:
            raise AssertionError("signed grant omitted the exact production artifact identity")

        ack_evidence = hashlib.sha256(b"same-run two-output preflight evidence").hexdigest()
        start_ack = build_two_output_host_ack(
            crypto, TWO_OUTPUT_START_MAGIC, RUN_ID.hex(), CHALLENGE.hex(), ack_evidence)
        commit_ack = build_two_output_host_ack(
            crypto, TWO_OUTPUT_COMMIT_MAGIC, RUN_ID.hex(), CHALLENGE.hex(), ack_evidence)
        start_payload = two_output_host_ack_payload(
            TWO_OUTPUT_START_MAGIC, RUN_ID.hex(), CHALLENGE.hex(), ack_evidence)
        commit_payload = two_output_host_ack_payload(
            TWO_OUTPUT_COMMIT_MAGIC, RUN_ID.hex(), CHALLENGE.hex(), ack_evidence)
        if not crypto.verify_detached(start_payload, start_ack[8:]) or \
           not crypto.verify_detached(commit_payload, commit_ack[8:]) or \
           crypto.verify_detached(commit_payload, start_ack[8:]):
            raise AssertionError("host START/COMMIT acknowledgments are not signed with distinct phase domains")
        wrong_payloads = (
            two_output_host_ack_payload(TWO_OUTPUT_START_MAGIC, "ff" * 16,
                                        CHALLENGE.hex(), ack_evidence),
            two_output_host_ack_payload(TWO_OUTPUT_START_MAGIC, RUN_ID.hex(),
                                        "ee" * 32, ack_evidence),
            two_output_host_ack_payload(TWO_OUTPUT_START_MAGIC, RUN_ID.hex(),
                                        CHALLENGE.hex(), "aa" * 32),
        )
        if any(crypto.verify_detached(payload, start_ack[8:]) for payload in wrong_payloads) or \
           crypto.verify_detached(start_payload, bytes([start_ack[8] ^ 1]) + start_ack[9:]):
            raise AssertionError("forged, stale, mismatched, or altered host acknowledgment verified")
        print("PASS domain-separated START/COMMIT signatures bind the exact run, challenge, and evidence digest")

        discovery = _two_output_claims(
            operation=protocol.OPERATION_GPU_DISCOVERY_2_OUTPUTS)
        discovery_frame = _require_accept(crypto, "valid-two-output-read-only-discovery", discovery)
        _require_reject(crypto, "discovery-scope-cannot-authorize-mutation",
                        discovery_frame, valid, error=ERROR["scope"])

        # Forged grants: tampering with the signed frame or signing with another key.
        forged = bytearray(valid_frame)
        forged[-1] ^= 0x80
        _require_reject(crypto, "forged-signature", bytes(forged), valid,
                        error=ERROR["signature"])
        wrong_seed_frame = crypto.sign_frame(valid, bytes.fromhex("01" * 32))
        _require_reject(crypto, "untrusted-signing-key", wrong_seed_frame, valid,
                        error=ERROR["signature"])

        # A grant is single-use in a guest session; time is measured from the guest challenge.
        _require_reject(crypto, "expired-grant", valid_frame, valid,
                        age_ms=MAX_AGE_MS + 1, error=ERROR["expired"])
        replay_ok, replay_error = crypto.verify_frame(valid_frame, valid, second_attempt=True)
        if replay_ok or replay_error != ERROR["replay"]:
            raise AssertionError(f"same-session grant replay was accepted: {replay_ok}, {replay_error}")

        # Signed but mismatched identities and observations must not be accepted.
        mismatch_cases = [
            ("run-id-mismatch", lambda c: c.__setitem__("run_id", bytes.fromhex("fe" * 16)),
             ERROR["run-id"]),
            ("challenge-mismatch", lambda c: c.__setitem__("challenge", bytes.fromhex("a5" * 32)),
             ERROR["challenge"]),
            ("profile-mismatch", lambda c: c.__setitem__("profile_sha256", bytes.fromhex("5c" * 32)),
             ERROR["profile"]),
            ("qemu-binary-mismatch", lambda c: c.__setitem__("qemu_sha256", bytes.fromhex("42" * 32)),
             ERROR["qemu"]),
            ("bios-mismatch", lambda c: c.__setitem__("bios_sha256", bytes.fromhex("43" * 32)),
             ERROR["firmware"]),
            ("production-artifact-mismatch", lambda c: c.__setitem__("iso_sha256", bytes.fromhex("d4" * 32)),
             None),
            ("preflight-evidence-mismatch", lambda c: c.__setitem__("evidence_sha256", bytes.fromhex("e5" * 32)),
             None),
            ("pci-bdf-mismatch", lambda c: c["gpu"].__setitem__("device", 4),
             ERROR["device"]),
            ("observed-mode-mismatch", lambda c: c["two_output"]["modes"][0].__setitem__("width", 1290),
             None),
        ]
        for name, mutate, error in mismatch_cases:
            frame = _mutated_frame(crypto, valid, mutate)
            _require_reject(crypto, name, frame, valid, error=error)

        # Bounds and scope are checked even when the caller's expected body mirrors bad claims.
        oversized_cases = [
            ("max-outputs", lambda c: c["two_output"].__setitem__("max_outputs", 3)),
            ("output-count", lambda c: c["two_output"].__setitem__("output_count", 3)),
            ("unexpected-scanout-id", lambda c: c["two_output"].__setitem__("scanout_ids", [0, 2])),
            ("per-output-resource-count", lambda c: c["two_output"]["per_output_max_resources"].__setitem__(0, 2)),
            ("per-output-bytes", lambda c: c["two_output"]["per_output_max_bytes"].__setitem__(0, 16385)),
            ("per-output-pages", lambda c: c["two_output"]["per_output_max_pages"].__setitem__(0, 5)),
            ("aggregate-resource-count", lambda c: c["two_output"].__setitem__("aggregate_max_resources", 3)),
            ("aggregate-bytes", lambda c: c["two_output"].__setitem__("aggregate_max_bytes", 32769)),
            ("aggregate-pages", lambda c: c["two_output"].__setitem__("aggregate_max_pages", 9)),
            ("mode-byte-limit", lambda c: c["two_output"]["modes"][0].update(
                {"width": 8192, "height": 8192})),
        ]
        for name, mutate in oversized_cases:
            changed = copy.deepcopy(valid)
            mutate(changed)
            _require_reject(crypto, f"oversized-{name}", crypto.sign_frame(changed), changed)

        scope_cases = [
            ("one-head-grant", lambda c: c["two_output"].__setitem__("output_count", 1)),
            ("reordered-scanouts", lambda c: c["two_output"].__setitem__("scanout_ids", [1, 0])),
            ("wrong-command-mask", lambda c: c["two_output"].__setitem__("command_mask", COMMAND_MASK | 0x80)),
            ("wrong-edid-mask", lambda c: c["two_output"].__setitem__("edid_valid_mask", 1)),
            ("wrong-operation", lambda c: c.__setitem__("operation", protocol.OPERATION_GPU_SCANOUT)),
            ("wrong-format", lambda c: c["two_output"].__setitem__("resource_format", 1)),
        ]
        for name, mutate in scope_cases:
            changed = copy.deepcopy(valid)
            mutate(changed)
            _require_reject(crypto, f"incorrect-scope-{name}", crypto.sign_frame(changed), changed)

        crypto.close()
        print("PASS legacy 9G.5E v1 initialization and v2 single-output resource/scanout grants")
        print("PASS valid v3 read-only discovery and two-output mutation grant")
        print("PASS discovery scope rejected for mutation")
        print("PASS forged, replayed, mismatched, expired, oversized, and incorrectly scoped grants rejected")
        print(f"AUTH_V3_NEGATIVE_CASES={2 + 1 + 1 + len(mismatch_cases) + len(oversized_cases) + len(scope_cases)}")
        print("PASS v3 frame remains within the 512-byte transport ceiling")
        return 0
    finally:
        crypto.close()


if __name__ == "__main__":
    try:
        raise SystemExit(run())
    except Exception as error:
        print(f"FAIL {type(error).__name__}: {error}", file=sys.stderr)
        raise
