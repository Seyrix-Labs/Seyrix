#!/usr/bin/env python3
"""Create and verify fresh raw-file-backed USB write experiment fixtures."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
import secrets
import stat
from pathlib import Path

IMAGE_BYTES = 16 * 1024 * 1024
SCRATCH_LBA = 128
SCRATCH_BYTES = 4096
OWNER = "fresh-disposable-regular-file-backed-qemu-disk"


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def create_file(path: Path, data: bytes) -> None:
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb", closefd=False) as stream:
            stream.write(data)
            stream.flush()
            os.fsync(fd)
    finally:
        os.close(fd)
    info = path.stat()
    if not stat.S_ISREG(info.st_mode) or info.st_size != len(data) or info.st_nlink != 1:
        raise RuntimeError(f"fixture is not a regular file of the exact requested size: {path}")


def create(args: argparse.Namespace) -> None:
    case_dir = Path(args.directory).resolve()
    case_dir.mkdir(parents=True, exist_ok=False)
    run_id = secrets.token_hex(16)
    # QEMU exposes this property through a 20-character USB serial descriptor.
    serial = f"SYR-{run_id[:16]}"
    confirmation = f"write-{run_id}"
    sector = args.sector
    blocks = IMAGE_BYTES // sector
    count = SCRATCH_BYTES // sector
    if args.scenario == "out-of-bounds":
        lba = blocks
    elif args.scenario == "first-valid-lba":
        lba = 1
    elif args.scenario == "last-valid-lba":
        lba = blocks - count
    else:
        lba = SCRATCH_LBA
    snapshot = secrets.token_bytes(SCRATCH_BYTES)
    pattern = secrets.token_bytes(SCRATCH_BYTES)
    snapshot_path = case_dir / "snapshot.bin"
    pattern_path = case_dir / "pattern.bin"
    create_file(snapshot_path, snapshot)
    create_file(pattern_path, pattern)
    disk = bytearray(IMAGE_BYTES)
    physical_lba = SCRATCH_LBA if args.scenario == "out-of-bounds" else lba
    begin = physical_lba * sector
    disk[begin:begin + SCRATCH_BYTES] = snapshot
    target = case_dir / "target.img"
    create_file(target, bytes(disk))

    config = {
        "run_id": run_id,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "fixture_directory": str(case_dir),
        "manifest_path": str(case_dir / "manifest.json"),
        "target_path": str(target),
        "target_bytes": IMAGE_BYTES,
        "target_initial_sha256": sha(bytes(disk)),
        "physical_scratch_lba": physical_lba,
        "usb_serial": serial,
        "confirmation": confirmation,
        "owner_declaration": OWNER,
        "scenario": args.scenario,
        "sector_size": sector,
        "block_count": blocks,
        "scratch_lba": lba,
        "scratch_count": count,
        "write_opcode": 0x2A if args.opcode == "write10" else 0x8A,
        "snapshot_hex": snapshot.hex(),
        "pattern_hex": pattern.hex(),
        "snapshot_sha256": sha(snapshot),
        "pattern_sha256": sha(pattern),
    }
    config_path = case_dir / "run-config.json"
    config_path.write_text(json.dumps(config, indent=2) + "\n", encoding="ascii")

    actual_serial = serial
    if args.scenario == "missing-target":
        actual_serial = f"MIS-{run_id[:16]}"
    manifest = {
        "run_id": run_id,
        "scenario": args.scenario,
        "target_path": str(target),
        "target_regular_file": True,
        "target_bytes": IMAGE_BYTES,
        "target_initial_sha256": sha(bytes(disk)),
        "usb_serial_expected": serial,
        "usb_serial_attached": actual_serial,
        "confirmation": confirmation,
        "owner_declaration": OWNER,
        "sector_size": sector,
        "block_count": blocks,
        "scratch_lba_configured": lba,
        "scratch_lba_physical": physical_lba,
        "scratch_count": count,
        "scratch_bytes": SCRATCH_BYTES,
        "write_opcode": config["write_opcode"],
        "snapshot_sha256": config["snapshot_sha256"],
        "pattern_sha256": config["pattern_sha256"],
        "snapshot_path": str(snapshot_path),
        "pattern_path": str(pattern_path),
        "extra_target": None,
        "config_path": str(config_path),
    }
    if args.scenario in ("decoy-target", "duplicate-target"):
        decoy = case_dir / "second-target.img"
        decoy_data = bytes([0xA5]) * IMAGE_BYTES
        create_file(decoy, decoy_data)
        manifest["extra_target"] = {
            "path": str(decoy),
            "serial": serial if args.scenario == "duplicate-target" else f"DEC-{run_id[:16]}",
            "initial_sha256": sha(decoy_data),
        }
    (case_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="ascii")
    print(json.dumps({"config": str(config_path), "manifest": str(case_dir / "manifest.json"), "target": str(target)}))


def load_fixture(manifest_path: Path, check_initial: bool) -> tuple[dict, Path, bytes]:
    if manifest_path.is_symlink():
        raise RuntimeError("fixture manifest may not be a symlink")
    manifest_path = manifest_path.resolve(strict=True)
    manifest = json.loads(manifest_path.read_text(encoding="ascii"))
    target = Path(manifest["target_path"])
    case_dir = manifest_path.parent
    if not stat.S_ISREG(manifest_path.lstat().st_mode) or manifest_path.lstat().st_nlink != 1:
        raise RuntimeError("fixture manifest is not a single-link regular file")
    if target.parent.resolve(strict=True) != case_dir or target.is_symlink():
        raise RuntimeError("target path must be a direct, nonsymlink child of its unique fixture directory")
    info = target.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or info.st_size != manifest["target_bytes"]:
        raise RuntimeError("target backing image is not a single-link regular file of the exact size")
    raw = target.read_bytes()
    config_path = Path(manifest["config_path"])
    if config_path.parent.resolve(strict=True) != case_dir or config_path.is_symlink():
        raise RuntimeError("run config must remain in the unique fixture directory")
    config_info = config_path.lstat()
    if not stat.S_ISREG(config_info.st_mode) or config_info.st_nlink != 1:
        raise RuntimeError("run config is not a single-link regular file")
    config = json.loads(config_path.read_text(encoding="ascii"))
    if (config["run_id"] != manifest["run_id"] or config["target_path"] != str(target) or
            config["manifest_path"] != str(manifest_path) or config["fixture_directory"] != str(case_dir) or
            config["target_initial_sha256"] != manifest["target_initial_sha256"] or
            config["scenario"] != manifest["scenario"] or
            config["physical_scratch_lba"] != manifest["scratch_lba_physical"]):
        raise RuntimeError("fixture manifest and run config do not describe the same target and run")
    for key, path_key, hash_key in (("snapshot", "snapshot_path", "snapshot_sha256"),
                                    ("pattern", "pattern_path", "pattern_sha256")):
        payload_path = Path(manifest[path_key])
        if payload_path.parent.resolve(strict=True) != case_dir or payload_path.is_symlink():
            raise RuntimeError(f"external {key} file must remain in the unique fixture directory")
        payload_info = payload_path.lstat()
        payload = payload_path.read_bytes()
        expected_payload = bytes.fromhex(config[f"{key}_hex"])
        if (not stat.S_ISREG(payload_info.st_mode) or payload_info.st_nlink != 1 or
                payload_info.st_size != SCRATCH_BYTES or payload != expected_payload or sha(payload) != config[hash_key]):
            raise RuntimeError(f"external {key} bytes do not match the run config and hash")
    if check_initial and sha(raw) != manifest["target_initial_sha256"]:
        raise RuntimeError("target bytes changed after fixture creation")
    if manifest.get("extra_target"):
        extra_path = Path(manifest["extra_target"]["path"])
        if extra_path.parent.resolve(strict=True) != case_dir or extra_path.is_symlink():
            raise RuntimeError("decoy path must remain in the unique fixture directory")
        extra_info = extra_path.lstat()
        if not stat.S_ISREG(extra_info.st_mode) or extra_info.st_nlink != 1 or extra_info.st_size != IMAGE_BYTES:
            raise RuntimeError("decoy backing image is not a single-link regular file of the exact size")
        if check_initial and sha(extra_path.read_bytes()) != manifest["extra_target"]["initial_sha256"]:
            raise RuntimeError("decoy bytes changed after fixture creation")
    return manifest, target, raw


def preflight(args: argparse.Namespace) -> None:
    manifest, target, raw = load_fixture(Path(args.manifest), True)
    config = json.loads(Path(manifest["config_path"]).read_text(encoding="ascii"))
    sector = manifest["sector_size"]
    offset = manifest["scratch_lba_physical"] * sector
    snapshot = bytes.fromhex(config["snapshot_hex"])
    if raw[offset:offset + len(snapshot)] != snapshot:
        raise RuntimeError("target scratch interval does not contain the external snapshot")
    if sha(bytes.fromhex(config["pattern_hex"])) != config["pattern_sha256"]:
        raise RuntimeError("external write pattern hash does not match its bytes")
    print(json.dumps({"status": "PASS", "target_path": str(target), "regular_file": True,
                      "bytes": len(raw), "sha256": sha(raw), "run_id": manifest["run_id"]}))


def verify(args: argparse.Namespace) -> None:
    manifest_path = Path(args.manifest).resolve(strict=True)
    manifest, target, raw = load_fixture(manifest_path, False)
    sector = manifest["sector_size"]
    begin = manifest["scratch_lba_physical"] * sector
    expected_end = begin + manifest["scratch_bytes"]
    if any(raw[:begin]) or any(raw[expected_end:]):
        raise RuntimeError("bytes outside the one declared scratch interval changed")
    scenario = manifest["scenario"]
    should_write = scenario in ("success", "decoy-target", "first-valid-lba", "last-valid-lba")
    config = json.loads(Path(manifest["config_path"]).read_text(encoding="ascii"))
    expected = bytes.fromhex(config["pattern_hex"] if should_write else config["snapshot_hex"])
    observed = raw[begin:expected_end]
    if observed != expected:
        raise RuntimeError("scratch interval bytes do not match the expected pattern or untouched snapshot")
    if scenario == "readonly" and sha(raw) != manifest["target_initial_sha256"]:
        raise RuntimeError("read-only target changed despite rejected WRITE")
    extra_result = None
    if manifest["extra_target"]:
        extra = manifest["extra_target"]
        extra_path = Path(extra["path"])
        extra_raw = extra_path.read_bytes()
        if sha(extra_raw) != extra["initial_sha256"]:
            raise RuntimeError("second target changed")
        extra_result = {"path": str(extra_path), "sha256": sha(extra_raw), "unchanged": True}
    result = {
        "status": "PASS",
        "scenario": scenario,
        "run_id": manifest["run_id"],
        "target_path": str(target),
        "target_bytes": len(raw),
        "target_initial_sha256": manifest["target_initial_sha256"],
        "target_final_sha256": sha(raw),
        "target_changed": sha(raw) != manifest["target_initial_sha256"],
        "scratch_lba": manifest["scratch_lba_physical"],
        "scratch_count": manifest["scratch_count"],
        "scratch_bytes": manifest["scratch_bytes"],
        "observed_scratch_sha256": sha(observed),
        "expected_scratch_sha256": sha(expected),
        "only_declared_scratch_interval_changed": True,
        "second_target": extra_result,
        "usb_hardware": False,
    }
    output = manifest_path.with_name("result.json")
    output.write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    print(json.dumps(result))


def main() -> None:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(required=True)
    create_parser = sub.add_parser("create")
    create_parser.add_argument("--directory", required=True)
    create_parser.add_argument("--sector", type=int, choices=(512, 4096), required=True)
    create_parser.add_argument("--opcode", choices=("write10", "write16"), required=True)
    create_parser.add_argument("--scenario", choices=("success", "readonly", "missing-target", "duplicate-target", "decoy-target", "out-of-bounds", "first-valid-lba", "last-valid-lba"), required=True)
    create_parser.set_defaults(func=create)

    preflight_parser = sub.add_parser("preflight")
    preflight_parser.add_argument("--manifest", required=True)
    preflight_parser.set_defaults(func=preflight)
    verify_parser = sub.add_parser("verify")
    verify_parser.add_argument("--manifest", required=True)
    verify_parser.set_defaults(func=verify)
    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
