#!/usr/bin/env python3
"""Build verifier boot manifests, validate freshness, and consume local run IDs."""
from __future__ import annotations

import argparse
from datetime import datetime, timedelta, timezone
import hashlib
import json
import os
from pathlib import Path
import secrets
import stat
import struct
import sys
import time
import zlib

IMAGE_BYTES = 16 * 1024 * 1024
SCRATCH_BYTES = 4096
RUN_ID = 32
SERIAL = 64
VPD = 255
PACK = struct.Struct(
    "<8sIIQQI32s"       # header, timestamps, flags, run ID
    "HHHBBB"            # PCI identity
    "HHHBBI"            # USB identity and route; serial length follows
    "B64s9s17s5s"       # serial and INQUIRY
    "BBBBHHBBB"         # storage interface and endpoint facts
    "H255sH255s"        # VPD 80/83 pages
    "IQQQI"             # geometry and scratch interval
    "4096s4096sI"       # snapshot, expected pattern, CRC32
)


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def regular_single_link(path: Path, expected_size: int | None = None) -> bytes:
    if path.is_symlink():
        raise RuntimeError(f"refusing linked artifact: {path}")
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
        raise RuntimeError(f"artifact must be a single-link regular file: {path}")
    data = path.read_bytes()
    if expected_size is not None and len(data) != expected_size:
        raise RuntimeError(f"artifact has an unexpected size: {path}")
    return data


def load_fixture(path: Path) -> tuple[dict, dict, bytes, bytes]:
    raw = regular_single_link(path)
    manifest = json.loads(raw.decode("ascii"))
    config_path = Path(manifest["config_path"])
    if config_path.parent.resolve(strict=True) != path.resolve(strict=True).parent:
        raise RuntimeError("run config is outside the fixture directory")
    config = json.loads(regular_single_link(config_path).decode("ascii"))
    target = Path(manifest["target_path"])
    if target.parent.resolve(strict=True) != path.resolve(strict=True).parent:
        raise RuntimeError("target backing image is outside the fixture directory")
    disk = regular_single_link(target, manifest["target_bytes"])
    snapshot = bytes.fromhex(config["snapshot_hex"])
    pattern = bytes.fromhex(config["pattern_hex"])
    if len(snapshot) != SCRATCH_BYTES or len(pattern) != SCRATCH_BYTES:
        raise RuntimeError("fixture snapshot/pattern must each be exactly 4096 bytes")
    if sha(disk) != manifest["target_initial_sha256"]:
        raise RuntimeError("fixture target changed before the verifier manifest was generated")
    begin = manifest["scratch_lba_physical"] * config["sector_size"]
    if disk[begin:begin + SCRATCH_BYTES] != snapshot:
        raise RuntimeError("fixture target scratch bytes do not match the external snapshot")
    if sha(snapshot) != config["snapshot_sha256"] or sha(pattern) != config["pattern_sha256"]:
        raise RuntimeError("snapshot/pattern bytes do not match their recorded digests")
    if config["run_id"] != manifest["run_id"] or config["usb_serial"] != manifest["usb_serial_expected"]:
        raise RuntimeError("fixture JSON records disagree on run identity")
    return manifest, config, snapshot, pattern


def pack_manifest(args: argparse.Namespace) -> None:
    manifest_path = Path(args.manifest).resolve(strict=True)
    manifest, config, snapshot, pattern = load_fixture(manifest_path)
    if args.created_unix is None:
        now = int(time.time())
        created, expires = now, now + 1800
    else:
        created = args.created_unix
        expires = args.expires_unix if args.expires_unix is not None else created + 1800
    serial = config["usb_serial"].encode("ascii")
    vpd80 = b"\x00\x80\x00\x14" + serial
    vpd83 = b"\x00\x83\x00\x18\x02\x00\x00\x14" + serial
    run_id = config["run_id"].encode("ascii")
    record = PACK.pack(
        b"SYR8BVFY", 1, PACK.size, created, expires, 0, run_id,
        0x1B36, 0x000D, 0, 0, 3, 0,
        0x46F4, 0x0001, 0, 1, 0, 0,
        len(serial), serial.ljust(SERIAL, b"\0"),
        b"QEMU\0".ljust(9, b"\0"), b"QEMU HARDDISK\0".ljust(17, b"\0"), b"2.5+\0".ljust(5, b"\0"),
        1, 0, 0x81, 0x02, 1024, 1024, 15, 15, 3,
        len(vpd80), vpd80.ljust(VPD, b"\0"), len(vpd83), vpd83.ljust(VPD, b"\0"),
        config["sector_size"], config["block_count"], IMAGE_BYTES,
        config["scratch_lba"], config["scratch_count"], snapshot, pattern, 0,
    )
    crc = zlib.crc32(record[:-4]) & 0xFFFFFFFF
    record = record[:-4] + struct.pack("<I", crc)
    out = Path(args.output)
    if out.is_symlink() or out.exists():
        raise RuntimeError(f"refusing to overwrite verifier manifest: {out}")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb", closefd=False) as stream:
            stream.write(record)
            stream.flush()
            os.fsync(fd)
    finally:
        os.close(fd)
    print(json.dumps({"status": "PASS", "manifest": str(out.resolve()), "bytes": len(record),
                      "run_id": config["run_id"], "sha256": sha(record), "crc32": f"{crc:08x}"}))


def inspect_binary(data: bytes) -> dict:
    if len(data) != PACK.size:
        raise RuntimeError("manifest length does not match verifier ABI")
    values = PACK.unpack(data)
    if values[0] != b"SYR8BVFY" or values[1] != 1 or values[2] != PACK.size:
        raise RuntimeError("manifest magic, schema, or size is invalid")
    if (zlib.crc32(data[:-4]) & 0xFFFFFFFF) != values[-1]:
        raise RuntimeError("manifest CRC32 is invalid")
    return {"created_unix": values[3], "expires_unix": values[4], "run_id": values[6].decode("ascii"),
            "sector_size": values[37], "block_count": values[38], "target_bytes": values[39],
            "scratch_lba": values[40], "scratch_count": values[41]}


def validate_manifest(args: argparse.Namespace) -> None:
    data = regular_single_link(Path(args.binary))
    fields = inspect_binary(data)
    now = int(time.time())
    if fields["expires_unix"] <= fields["created_unix"] or fields["expires_unix"] - fields["created_unix"] > 1800:
        raise RuntimeError("manifest validity window is malformed")
    if fields["created_unix"] > now + 60 or fields["expires_unix"] <= now:
        raise RuntimeError("manifest is stale or future dated")
    print(json.dumps({"status": "PASS", **fields, "now_unix": now, "sha256": sha(data)}))


def mutate_manifest(args: argparse.Namespace) -> None:
    source = regular_single_link(Path(args.binary), PACK.size)
    values = list(PACK.unpack(source))
    if args.kind == "invalid-crc":
        data = source[:-1] + bytes([source[-1] ^ 0x80])
    elif args.kind == "malformed-run-id":
        values[6] = b'"bad\n'.ljust(RUN_ID, b"x")
        values[-1] = 0
        changed = PACK.pack(*values)
        values[-1] = zlib.crc32(changed[:-4]) & 0xFFFFFFFF
        data = PACK.pack(*values)
    else:
        now = int(time.time())
        values[3] = now - 3600
        values[4] = now - 1800
        values[-1] = 0
        changed = PACK.pack(*values)
        values[-1] = zlib.crc32(changed[:-4]) & 0xFFFFFFFF
        data = PACK.pack(*values)
    out = Path(args.output)
    if out.is_symlink() or out.exists():
        raise RuntimeError(f"refusing to overwrite verifier manifest: {out}")
    out.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb", closefd=False) as stream:
            stream.write(data)
            stream.flush()
            os.fsync(fd)
    finally:
        os.close(fd)
    print(json.dumps({"status": "PASS", "kind": args.kind, "manifest": str(out.resolve()),
                      "bytes": len(data), "sha256": sha(data)}))


def verify_whole_image(args: argparse.Namespace) -> None:
    manifest_path = Path(args.manifest).resolve(strict=True)
    manifest = json.loads(regular_single_link(manifest_path).decode("ascii"))
    config_path = Path(manifest["config_path"])
    config = json.loads(regular_single_link(config_path).decode("ascii"))
    target = Path(manifest["target_path"])
    if target.parent.resolve(strict=True) != manifest_path.parent:
        raise RuntimeError("target backing image escaped its fixture directory")
    actual = regular_single_link(target)
    sector = int(config["sector_size"])
    begin = int(config["physical_scratch_lba"]) * sector
    snapshot = bytes.fromhex(config["snapshot_hex"])
    expected = bytearray(int(manifest["target_bytes"]))
    expected[begin:begin + SCRATCH_BYTES] = snapshot
    if args.state == "pattern":
        expected[begin:begin + SCRATCH_BYTES] = bytes.fromhex(config["pattern_hex"])
    elif args.state == "unknown-mixed":
        expected[begin:begin + SCRATCH_BYTES] = bytes.fromhex(config["pattern_hex"])
        if args.mutation_offset is None or args.mutation_byte is None or not begin <= args.mutation_offset < begin + SCRATCH_BYTES:
            raise RuntimeError("unknown-mixed requires one mutation offset inside the exact scratch interval")
        if not 0 <= args.mutation_byte <= 255:
            raise RuntimeError("mutation byte is outside 0..255")
        expected[args.mutation_offset] = args.mutation_byte
    elif args.state != "original":
        raise RuntimeError("unknown image expectation")
    if args.truncate_to is not None:
        if not begin + SCRATCH_BYTES <= args.truncate_to <= len(expected):
            raise RuntimeError("test truncation would intersect scratch data or expand the image")
        del expected[args.truncate_to:]
    expected_bytes = bytes(expected)
    matches = actual == expected_bytes
    initial = bytearray(int(manifest["target_bytes"]))
    initial[begin:begin + SCRATCH_BYTES] = snapshot
    expected_scratch_end = begin + SCRATCH_BYTES
    outside_changed = any(actual[i] != initial[i] for i in range(min(len(actual), len(initial)))
                          if i < begin or i >= expected_scratch_end)
    if len(actual) != len(initial):
        outside_changed = True
    result = {
        "status": "PASS" if matches else "FAIL",
        "state": args.state,
        "target_path": str(target),
        "actual_bytes": len(actual),
        "expected_bytes": len(expected_bytes),
        "actual_sha256": sha(actual),
        "expected_sha256": sha(expected_bytes),
        "whole_image_byte_for_byte_match": matches,
        "only_declared_scratch_interval_changed": not outside_changed,
        "scratch_offset": begin,
        "scratch_bytes": SCRATCH_BYTES,
        "mutation_offset": args.mutation_offset,
        "mutation_byte": args.mutation_byte,
        "expected_truncate_to": args.truncate_to,
    }
    output = manifest_path.with_name("whole-image-result-" + args.phase + ".json")
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    print(json.dumps(result))
    if not matches:
        raise RuntimeError("full backing image differs from the expected exact-byte model")


def ensure_ledger(ledger: Path, sentinel: Path) -> None:
    if ledger.parent != sentinel.parent:
        raise RuntimeError("ledger and initialization sentinel must share a directory")
    ledger.parent.mkdir(parents=True, exist_ok=True)
    present = (ledger.exists() or ledger.is_symlink(), sentinel.exists() or sentinel.is_symlink())
    if present == (False, False):
        token = json.dumps({"schema": 1, "created_utc": datetime.now(timezone.utc).isoformat()}, separators=(",", ":")).encode("ascii") + b"\n"
        sfd = os.open(sentinel, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(sfd, "wb") as stream:
            stream.write(token)
            stream.flush()
            os.fsync(stream.fileno())
        empty = {"schema": 1, "consumed_run_ids": []}
        write_atomic(ledger, empty)
    elif present != (True, True):
        raise RuntimeError("run-consumption state is incomplete; refusing to initialize or authorize a run")
    sentinel_data = regular_single_link(sentinel)
    try:
        sentinel_json = json.loads(sentinel_data.decode("ascii"))
    except Exception as exc:
        raise RuntimeError("run-consumption initialization sentinel is corrupt") from exc
    if sentinel_json.get("schema") != 1:
        raise RuntimeError("run-consumption initialization sentinel has an unknown schema")
    raw = regular_single_link(ledger)
    try:
        state = json.loads(raw.decode("ascii"))
    except Exception as exc:
        raise RuntimeError("run-consumption ledger is corrupt") from exc
    ids = state.get("consumed_run_ids") if isinstance(state, dict) else None
    if not isinstance(state, dict) or state.get("schema") != 1 or not isinstance(ids, list) or any(not isinstance(x, str) or len(x) != RUN_ID or any(c not in "0123456789abcdef" for c in x) for x in ids) or len(set(ids)) != len(ids):
        raise RuntimeError("run-consumption ledger schema or records are invalid")


def write_atomic(path: Path, payload: dict) -> None:
    data = json.dumps(payload, sort_keys=True, separators=(",", ":")).encode("ascii") + b"\n"
    temp = path.with_name(path.name + ".tmp-" + secrets.token_hex(8))
    fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(fd)
        fd = -1
        os.replace(temp, path)
        try:
            dirfd = os.open(path.parent, os.O_RDONLY)
            try:
                os.fsync(dirfd)
            finally:
                os.close(dirfd)
        except OSError:
            # Windows does not provide directory fsync; the atomic replace is
            # still the persistence boundary used by this local harness.
            pass
    finally:
        if fd >= 0:
            os.close(fd)
        if temp.exists():
            temp.unlink()


def consume_run(args: argparse.Namespace) -> None:
    ledger = Path(args.ledger).resolve()
    sentinel = ledger.with_name(ledger.name + ".initialized")
    if len(args.run_id) != RUN_ID or any(c not in "0123456789abcdef" for c in args.run_id):
        raise RuntimeError("run ID is malformed")
    lock = ledger.with_name(ledger.name + ".lock")
    try:
        lockfd = os.open(lock, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except FileExistsError as exc:
        raise RuntimeError("run-consumption ledger is locked; refusing concurrent or stale authorization") from exc
    try:
        with os.fdopen(lockfd, "w", encoding="ascii") as stream:
            stream.write(f"pid={os.getpid()}\n")
            stream.flush()
            os.fsync(stream.fileno())
        ensure_ledger(ledger, sentinel)
        state = json.loads(regular_single_link(ledger).decode("ascii"))
        if args.run_id in state["consumed_run_ids"]:
            raise RuntimeError("run ID was already consumed by this host harness")
        state["consumed_run_ids"].append(args.run_id)
        state["consumed_run_ids"].sort()
        write_atomic(ledger, state)
        print(json.dumps({"status": "PASS", "run_id": args.run_id, "consumed": True,
                          "records": len(state["consumed_run_ids"]), "ledger": str(ledger)}))
    finally:
        try:
            lock.unlink()
        except FileNotFoundError:
            pass


def main() -> None:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(required=True)
    pack = sub.add_parser("pack-manifest")
    pack.add_argument("--manifest", required=True)
    pack.add_argument("--output", required=True)
    pack.add_argument("--created-unix", type=int)
    pack.add_argument("--expires-unix", type=int)
    pack.set_defaults(func=pack_manifest)
    validate = sub.add_parser("validate-manifest")
    validate.add_argument("--binary", required=True)
    validate.set_defaults(func=validate_manifest)
    mutate = sub.add_parser("mutate-manifest")
    mutate.add_argument("--binary", required=True)
    mutate.add_argument("--output", required=True)
    mutate.add_argument("--kind", choices=("invalid-crc", "malformed-run-id", "stale"), required=True)
    mutate.set_defaults(func=mutate_manifest)
    whole = sub.add_parser("verify-whole-image")
    whole.add_argument("--manifest", required=True)
    whole.add_argument("--phase", choices=("after-boot-a", "after-boot-b"), required=True)
    whole.add_argument("--state", choices=("pattern", "original", "unknown-mixed"), required=True)
    whole.add_argument("--mutation-offset", type=int)
    whole.add_argument("--mutation-byte", type=int)
    whole.add_argument("--truncate-to", type=int)
    whole.set_defaults(func=verify_whole_image)
    consume = sub.add_parser("consume-run")
    consume.add_argument("--ledger", required=True)
    consume.add_argument("--run-id", required=True)
    consume.set_defaults(func=consume_run)
    size = sub.add_parser("manifest-size")
    size.set_defaults(func=lambda _: print(PACK.size))
    args = parser.parse_args()
    try:
        args.func(args)
    except Exception as exc:
        print(json.dumps({"status": "REJECTED", "reason": str(exc)}), file=sys.stderr)
        raise SystemExit(2)


if __name__ == "__main__":
    main()
