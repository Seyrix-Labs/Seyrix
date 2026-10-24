"""Canonical Phase 9G.5D grant encoding and host-only Monocypher wrapper."""

from __future__ import annotations

import ctypes
import hashlib
import os
import struct
from pathlib import Path
from typing import Any


PROFILE_ID = "bios-pc-q35-9.2-tcg-rdrand-v2"
PROFILE_SHA256 = hashlib.sha256(PROFILE_ID.encode("ascii")).digest()
QEMU_SHA256 = bytes.fromhex("b396eb9b669f6282ec60f0d46e6addca8c669992e67a34365be44cd3cb97c9a7")
BIOS_SHA256 = bytes.fromhex("ae6f6aa973aaccc143f57aa960fb035fd9de4daee4ad0cd713322f8c259e7650")
VGA_ROM_SHA256 = bytes.fromhex("e8fc9e55790dbe3cb31f019a3deb57206ba6c54f5e581adb2ab2677a9d391472")
MANIFEST_BYTES = 360
SIGNATURE_BYTES = 64
FRAME_BYTES = MANIFEST_BYTES + SIGNATURE_BYTES
MAX_FRAME_BYTES = 512
RESULT_VERIFIED = 1
VERSION_INIT_ONLY = 1
VERSION_SCOPED = 2
VERSION_TWO_OUTPUT = 3
OPERATION_GPU_INIT_2D = 1
OPERATION_GPU_RESOURCE_2D = 2
OPERATION_GPU_SCANOUT = 3
OPERATION_GPU_DISCOVERY_2_OUTPUTS = 4
OPERATION_GPU_TWO_OUTPUTS = 5
TWO_OUTPUT_MAX_AGE_MS = 30_000
TWO_OUTPUT_COMMAND_MASK = 0x7F
TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888 = 2
TWO_OUTPUT_MANIFEST_BYTES = 445
TWO_OUTPUT_FRAME_BYTES = TWO_OUTPUT_MANIFEST_BYTES + SIGNATURE_BYTES
HOST_ACK_DOMAIN = b"SEYRIX_GPU_TWO_OUTPUT_HOST_ACK_V1\x00"
TWO_OUTPUT_START_MAGIC = b"SYX2ST01"
TWO_OUTPUT_COMMIT_MAGIC = b"SYX2CM01"
TWO_OUTPUT_HOST_ACK_BYTES = 8 + SIGNATURE_BYTES

BYTE_P = ctypes.POINTER(ctypes.c_uint8)


def _buffer(value: bytes | bytearray) -> tuple[Any, BYTE_P]:
    if isinstance(value, bytearray):
        holder = (ctypes.c_uint8 * len(value)).from_buffer(value)
    else:
        holder = ctypes.create_string_buffer(value, len(value))
    return holder, ctypes.cast(holder, BYTE_P)


def _binary(value: Any, size: int) -> bytes:
    return bytes((ctypes.c_uint8 * size).from_address(ctypes.addressof(value)))


def default_claims(run_id: bytes, challenge: bytes, *,
                   iso_sha256: bytes | None = None,
                   evidence_sha256: bytes | None = None) -> dict[str, Any]:
    if len(run_id) != 16 or len(challenge) != 32:
        raise ValueError("run id and guest challenge must be exactly 16 and 32 bytes")
    return {
        "run_id": run_id,
        "challenge": challenge,
        "profile_sha256": PROFILE_SHA256,
        "qemu_sha256": QEMU_SHA256,
        "bios_sha256": BIOS_SHA256,
        "vga_rom_sha256": VGA_ROM_SHA256,
        "iso_sha256": iso_sha256 or hashlib.sha256(b"test-iso").digest(),
        "evidence_sha256": evidence_sha256 or hashlib.sha256(b"test-evidence").digest(),
        "gpu": {
            "segment": 0, "bus": 0, "device": 3, "function": 0,
            "vendor_id": 0x1AF4, "device_id": 0x1050,
            "class_code": 3, "subclass": 0x80, "prog_if": 0, "command": 0x0103,
            "bar1_base": 0xFEBF1000, "bar1_size": 0x1000,
            "bar4_base": 0xFE000000, "bar4_size": 0x4000,
        },
        "vga": {
            "segment": 0, "bus": 0, "device": 2, "function": 0,
            "vendor_id": 0x1234, "device_id": 0x1111,
            "class_code": 3, "subclass": 0, "prog_if": 0, "command": 0x0103,
            "bar0_base": 0xFD000000, "bar0_size": 0x01000000,
        },
        "framebuffer": {
            "physical": 0xFD000000, "bytes": 4096000,
            "width": 1280, "height": 800, "pitch": 5120, "bpp": 32,
            "selected_index": 0, "framebuffer_count": 1, "mapping_stable": 1,
        },
        "verifier_result": RESULT_VERIFIED,
        "protocol_version": VERSION_INIT_ONLY,
        "operation": OPERATION_GPU_INIT_2D,
    }


def two_output_claims(base: dict[str, Any], *,
                      mode0: dict[str, int] | None = None,
                      mode1: dict[str, int] | None = None,
                      discovery: bool = False) -> dict[str, Any]:
    """Return claims for the read-only discovery or bounded mutation stage."""
    if not discovery and (mode0 is None or mode1 is None):
        raise ValueError("the mutation-stage grant requires both observed output modes")
    claims = dict(base)
    claims["protocol_version"] = VERSION_TWO_OUTPUT
    claims["operation"] = (OPERATION_GPU_DISCOVERY_2_OUTPUTS if discovery
                           else OPERATION_GPU_TWO_OUTPUTS)
    zero_mode = {"x": 0, "y": 0, "width": 0, "height": 0}
    claims["two_output"] = {
        "max_age_ms": TWO_OUTPUT_MAX_AGE_MS,
        "max_outputs": 2,
        "output_count": 2,
        "scanout_ids": [0, 1],
        "modes": [dict(mode0 or zero_mode), dict(mode1 or zero_mode)],
        "edid_valid_mask": 0 if discovery else 3,
        "resource_format": 0 if discovery else TWO_OUTPUT_RESOURCE_FORMAT_XRGB8888,
        "per_output_max_resources": [0, 0] if discovery else [1, 1],
        "per_output_max_bytes": [0, 0] if discovery else [16_384, 16_384],
        "per_output_max_pages": [0, 0] if discovery else [4, 4],
        "aggregate_max_resources": 0 if discovery else 2,
        "aggregate_max_bytes": 0 if discovery else 32_768,
        "aggregate_max_pages": 0 if discovery else 8,
        "command_mask": 0 if discovery else TWO_OUTPUT_COMMAND_MASK,
    }
    return claims


def encode_manifest(claims: dict[str, Any]) -> bytes:
    gpu, vga, fb = claims["gpu"], claims["vga"], claims["framebuffer"]
    protocol_version = claims.get("protocol_version", VERSION_INIT_ONLY)
    if protocol_version == VERSION_TWO_OUTPUT:
        manifest_bytes = TWO_OUTPUT_MANIFEST_BYTES
    elif protocol_version in (VERSION_INIT_ONLY, VERSION_SCOPED):
        manifest_bytes = MANIFEST_BYTES
    else:
        raise ValueError("unsupported authorization protocol version")
    frame_bytes = manifest_bytes + SIGNATURE_BYTES
    body = bytearray(b"SYRA" + struct.pack(">HH", protocol_version, frame_bytes))
    for field in ("run_id", "challenge", "profile_sha256", "qemu_sha256",
                  "bios_sha256", "vga_rom_sha256", "iso_sha256", "evidence_sha256"):
        value = claims[field]
        expected = 16 if field == "run_id" else 32
        if len(value) != expected:
            raise ValueError(f"{field} must contain exactly {expected} bytes")
        body.extend(value)
    body.extend(struct.pack(">HBBBHHBBBHQQQQ",
        gpu["segment"], gpu["bus"], gpu["device"], gpu["function"],
        gpu["vendor_id"], gpu["device_id"], gpu["class_code"], gpu["subclass"],
        gpu["prog_if"], gpu["command"], gpu["bar1_base"], gpu["bar1_size"],
        gpu["bar4_base"], gpu["bar4_size"]))
    body.extend(struct.pack(">HBBBHHBBBHQQ",
        vga["segment"], vga["bus"], vga["device"], vga["function"],
        vga["vendor_id"], vga["device_id"], vga["class_code"], vga["subclass"],
        vga["prog_if"], vga["command"], vga["bar0_base"], vga["bar0_size"]))
    body.extend(struct.pack(">QQIIIHBBB",
        fb["physical"], fb["bytes"], fb["width"], fb["height"], fb["pitch"],
        fb["bpp"], fb["selected_index"], fb["framebuffer_count"], fb["mapping_stable"]))
    body.extend(bytes((0, claims["verifier_result"], claims["operation"])))
    if protocol_version == VERSION_TWO_OUTPUT:
        scope = claims["two_output"]
        if scope["max_age_ms"] != TWO_OUTPUT_MAX_AGE_MS or len(scope["scanout_ids"]) != 2 or \
           len(scope["modes"]) != 2 or len(scope["per_output_max_resources"]) != 2 or \
           len(scope["per_output_max_bytes"]) != 2 or len(scope["per_output_max_pages"]) != 2:
            raise ValueError("two-output claims have malformed fixed-size fields")
        body.extend(struct.pack(">IBB2B", scope["max_age_ms"], scope["max_outputs"],
                               scope["output_count"], *scope["scanout_ids"]))
        for mode in scope["modes"]:
            body.extend(struct.pack(">IIII", mode["x"], mode["y"],
                                    mode["width"], mode["height"]))
        body.extend(struct.pack(">BI2H2Q2H H Q H I",
            scope["edid_valid_mask"], scope["resource_format"],
            *scope["per_output_max_resources"], *scope["per_output_max_bytes"],
            *scope["per_output_max_pages"], scope["aggregate_max_resources"],
            scope["aggregate_max_bytes"], scope["aggregate_max_pages"],
            scope["command_mask"]))
    if len(body) != manifest_bytes:
        raise AssertionError(f"manifest layout is {len(body)} bytes, expected {manifest_bytes}")
    return bytes(body)


def claims_record(claims: dict[str, Any]) -> dict[str, Any]:
    """JSON-safe claims for the run record; binary fields are lowercase hex."""
    record = {key: value.hex() if isinstance(value, bytes) else value
              for key, value in claims.items() if key not in {"gpu", "vga", "framebuffer"}}
    record.update({key: dict(value) for key, value in
                   (("gpu", claims["gpu"]), ("vga", claims["vga"]),
                    ("framebuffer", claims["framebuffer"]))})
    if "two_output" in claims:
        record["two_output"] = {
            **claims["two_output"],
            "scanout_ids": list(claims["two_output"]["scanout_ids"]),
            "modes": [dict(mode) for mode in claims["two_output"]["modes"]],
            "per_output_max_resources": list(claims["two_output"]["per_output_max_resources"]),
            "per_output_max_bytes": list(claims["two_output"]["per_output_max_bytes"]),
            "per_output_max_pages": list(claims["two_output"]["per_output_max_pages"]),
        }
    return record


class HostCrypto:
    def __init__(self, *, seed: bytes | None = None, library_path: Path | None = None):
        path = library_path or (Path(__file__).resolve().parents[1] / "build" /
                                "virtio_gpu_auth_signer.dll")
        self.library = ctypes.CDLL(str(path))
        self.library.vgpu_auth_host_derive_public.argtypes = [BYTE_P, BYTE_P]
        self.library.vgpu_auth_host_derive_public.restype = None
        self.library.vgpu_auth_host_sign.argtypes = [BYTE_P, BYTE_P, ctypes.c_size_t, BYTE_P]
        self.library.vgpu_auth_host_sign.restype = None
        self.library.vgpu_auth_host_trusted_public_key.argtypes = [BYTE_P]
        self.library.vgpu_auth_host_trusted_public_key.restype = None
        if hasattr(self.library, "vgpu_auth_host_verify_detached"):
            self.library.vgpu_auth_host_verify_detached.argtypes = [BYTE_P, ctypes.c_size_t, BYTE_P]
            self.library.vgpu_auth_host_verify_detached.restype = ctypes.c_int
        if hasattr(self.library, "vgpu_auth_host_verify_frame"):
            self.library.vgpu_auth_host_verify_frame.argtypes = [
                BYTE_P, ctypes.c_size_t, BYTE_P, ctypes.c_int, ctypes.c_uint32,
                ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int)]
            self.library.vgpu_auth_host_verify_frame.restype = ctypes.c_int
        if hasattr(self.library, "vgpu_auth_host_rfc8032_test"):
            self.library.vgpu_auth_host_rfc8032_test.argtypes = []
            self.library.vgpu_auth_host_rfc8032_test.restype = ctypes.c_int
        if seed is not None and len(seed) != 32:
            raise ValueError("host signing seed must be exactly 32 bytes")
        self.seed = (seed if isinstance(seed, bytearray) else bytearray(seed)) if seed is not None else None

    def derive_public(self, seed: bytes | None = None) -> bytes:
        key = (seed if isinstance(seed, bytearray) else bytearray(seed)) if seed is not None else self.seed
        if key is None or len(key) != 32:
            raise ValueError("host signing seed is unavailable")
        _, key_ptr = _buffer(key)
        output = (ctypes.c_uint8 * 32)()
        self.library.vgpu_auth_host_derive_public(key_ptr, output)
        return bytes(output)

    def trusted_public_key(self) -> bytes:
        output = (ctypes.c_uint8 * 32)()
        self.library.vgpu_auth_host_trusted_public_key(output)
        return bytes(output)

    def sign(self, message: bytes, seed: bytes | None = None) -> bytes:
        key = (seed if isinstance(seed, bytearray) else bytearray(seed)) if seed is not None else self.seed
        if key is None or len(key) != 32:
            raise ValueError("host signing seed is unavailable")
        _, key_ptr = _buffer(key)
        _, message_ptr = _buffer(message)
        signature = (ctypes.c_uint8 * SIGNATURE_BYTES)()
        self.library.vgpu_auth_host_sign(key_ptr, message_ptr, len(message), signature)
        return bytes(signature)

    def verify_detached(self, message: bytes, signature: bytes) -> bool:
        if not hasattr(self.library, "vgpu_auth_host_verify_detached"):
            raise RuntimeError("this host library does not include detached Ed25519 verification")
        if len(signature) != SIGNATURE_BYTES:
            return False
        _, message_ptr = _buffer(message)
        _, signature_ptr = _buffer(signature)
        return self.library.vgpu_auth_host_verify_detached(
            message_ptr, len(message), signature_ptr) == 1

    def sign_frame(self, claims: dict[str, Any], seed: bytes | None = None) -> bytes:
        body = encode_manifest(claims)
        return body + self.sign(body, seed)

    def verify_frame(self, frame: bytes, expected_claims: dict[str, Any], *,
                     second_attempt: bool = False,
                     age_ms: int = 0) -> tuple[bool, int]:
        if not hasattr(self.library, "vgpu_auth_host_verify_frame"):
            raise RuntimeError("this host library does not include the Ed25519 grant verification wrapper")
        body = encode_manifest(expected_claims)
        _, frame_ptr = _buffer(frame)
        _, expected_ptr = _buffer(body)
        accepted, error = ctypes.c_int(), ctypes.c_int()
        result = self.library.vgpu_auth_host_verify_frame(
            frame_ptr, len(frame), expected_ptr, int(second_attempt), age_ms,
            ctypes.byref(accepted), ctypes.byref(error))
        if result != 0:
            raise RuntimeError("host C verifier wrapper failed")
        return bool(accepted.value), error.value

    def verify_public_pin(self) -> bool:
        return self.seed is not None and self.derive_public() == self.trusted_public_key()

    def rfc8032_test(self) -> bool:
        return (hasattr(self.library, "vgpu_auth_host_rfc8032_test") and
                self.library.vgpu_auth_host_rfc8032_test() == 0)

    def close(self) -> None:
        if self.seed is not None:
            for index in range(len(self.seed)):
                self.seed[index] = 0
            self.seed = None


def two_output_host_ack_payload(magic: bytes, run_id: str, challenge: str,
                                evidence_sha256: str) -> bytes:
    if magic not in (TWO_OUTPUT_START_MAGIC, TWO_OUTPUT_COMMIT_MAGIC):
        raise ValueError("unknown two-output host acknowledgment phase")
    if (not isinstance(run_id, str) or len(run_id) != 32 or
            not isinstance(challenge, str) or len(challenge) != 64 or
            not isinstance(evidence_sha256, str) or len(evidence_sha256) != 64):
        raise ValueError("host acknowledgment run, challenge, and evidence digest must be fixed-width hex")
    try:
        run_bytes = bytes.fromhex(run_id)
        challenge_bytes = bytes.fromhex(challenge)
        evidence_bytes = bytes.fromhex(evidence_sha256)
    except ValueError as error:
        raise ValueError("host acknowledgment identifiers must be lowercase hexadecimal") from error
    if run_id != run_bytes.hex() or challenge != challenge_bytes.hex() or evidence_sha256 != evidence_bytes.hex():
        raise ValueError("host acknowledgment identifiers must use canonical lowercase hexadecimal")
    return HOST_ACK_DOMAIN + magic + run_bytes + challenge_bytes + evidence_bytes


def build_two_output_host_ack(signer: HostCrypto, magic: bytes, run_id: str,
                              challenge: str, evidence_sha256: str) -> bytes:
    payload = two_output_host_ack_payload(magic, run_id, challenge, evidence_sha256)
    token = magic + signer.sign(payload)
    if len(token) != TWO_OUTPUT_HOST_ACK_BYTES:
        raise ValueError("two-output host acknowledgment has an invalid fixed frame length")
    return token


def require_signing_key() -> bytearray:
    path_text = os.environ.get("SEYRIX_GPU_AUTH_KEY")
    if not path_text:
        raise RuntimeError("SEYRIX_GPU_AUTH_KEY must point outside the repository to the host-only 32-byte signing seed")
    path = Path(path_text).resolve(strict=True)
    repository = Path(__file__).resolve().parents[1]
    if path == repository or repository in path.parents:
        raise RuntimeError("the host signing seed must remain outside the repository")
    if not path.is_file():
        raise RuntimeError("the configured host signing key is not a regular file")
    seed = bytearray(32)
    with path.open("rb") as stream:
        count = stream.readinto(seed)
        trailing = stream.read(1)
    if count != 32 or trailing:
        for index in range(len(seed)):
            seed[index] = 0
        raise RuntimeError("host signing seed must be exactly 32 bytes")
    return seed
