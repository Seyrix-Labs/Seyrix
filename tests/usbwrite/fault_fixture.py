#!/usr/bin/env python3
"""Create disposable regular-file fixtures for Phase 8B.4 QEMU fault runs."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import secrets
import stat

IMAGE_BYTES = 16 * 1024 * 1024
SCRATCH_BYTES = 4096
SCRATCH_LBA = 128
OWNER = "fresh-disposable-regular-file-backed-qemu-disk"
FAULTS = {
    "disconnect-after-write-data": (1, 9, "after_write_data_before_csw", 0, "qmp-usb-device-del"),
    "disconnect-before-readback": (2, 10, "before_readback_cbw", 0, "qmp-usb-device-del"),
    "lose-xhci-write-data-completion": (3, 2, "write_data_out", 0, "guest-xhci-event-consumer"),
    "delay-xhci-write-data-completion": (4, 2, "write_data_out", 50, "guest-xhci-event-consumer"),
    "lose-xhci-flush-csw-completion": (5, 5, "flush_csw", 0, "guest-xhci-event-consumer"),
    "backend-write-error": (6, 3, "write_csw", 0, "qemu-blkdebug-write_aio"),
    "backend-flush-error": (7, 5, "flush_csw", 0, "qemu-blkdebug-flush_to_disk"),
    "backend-readback-error": (8, 7, "readback_data_in", 0, "qemu-blkdebug-read_aio"),
}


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
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_size != len(data) or info.st_nlink != 1:
        raise RuntimeError(f"fixture is not a single-link regular file of the exact size: {path}")


def blkdebug_config(kind: str, sector: int) -> str:
    if kind == "backend-write-error":
        return f"[inject-error]\nevent = \"write_aio\"\nsector = \"{sector}\"\nerrno = \"5\"\nonce = \"on\"\n"
    if kind == "backend-flush-error":
        return '[inject-error]\nevent = "flush_to_disk"\nerrno = "5"\nonce = "on"\n'
    if kind == "backend-readback-error":
        return (
            '[set-state]\nevent = "write_aio"\nstate = "1"\nnew_state = "2"\n'
            '[inject-error]\nevent = "read_aio"\nstate = "2"\n'
            f'sector = "{sector}"\nerrno = "5"\nonce = "on"\n'
        )
    return ""


def create(args: argparse.Namespace) -> None:
    if args.fault not in FAULTS:
        raise RuntimeError(f"unsupported fault: {args.fault}")
    case_dir = Path(args.directory).resolve()
    case_dir.mkdir(parents=True, exist_ok=False)
    run_id = secrets.token_hex(16)
    serial = f"SYR-{run_id[:16]}"
    sector = args.sector
    lba = SCRATCH_LBA
    count = SCRATCH_BYTES // sector
    blocks = IMAGE_BYTES // sector
    snapshot = secrets.token_bytes(SCRATCH_BYTES)
    pattern = secrets.token_bytes(SCRATCH_BYTES)
    disk = bytearray(IMAGE_BYTES)
    begin = lba * sector
    disk[begin:begin + SCRATCH_BYTES] = snapshot
    original = bytes(disk)
    target = case_dir / "target.img"
    create_file(target, original)
    original_path = case_dir / "original.img"
    create_file(original_path, original)
    decoy_data = bytes([0xA5]) * IMAGE_BYTES
    decoy = case_dir / "decoy.img"
    create_file(decoy, decoy_data)

    fault_kind, point_code, point, delay, boundary = FAULTS[args.fault]
    fault_id = f"{args.fault}-{run_id[:12]}"
    config = {
        "run_id": run_id,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "fixture_directory": str(case_dir),
        "manifest_path": str(case_dir / "manifest.json"),
        "target_path": str(target),
        "target_bytes": IMAGE_BYTES,
        "target_initial_sha256": sha(original),
        "physical_scratch_lba": lba,
        "usb_serial": serial,
        "confirmation": f"write-{run_id}",
        "owner_declaration": OWNER,
        "scenario": "fault-injection",
        "sector_size": sector,
        "block_count": blocks,
        "scratch_lba": lba,
        "scratch_count": count,
        "write_opcode": 0x2A if args.opcode == "write10" else 0x8A,
        "snapshot_hex": snapshot.hex(),
        "pattern_hex": pattern.hex(),
        "snapshot_sha256": sha(snapshot),
        "pattern_sha256": sha(pattern),
        "fault_id": fault_id,
        "fault_type": args.fault,
        "fault_point": point,
        "fault_kind": fault_kind,
        "fault_point_code": point_code,
        "fault_delay_ticks": delay,
        "fault_injection_boundary": boundary,
    }
    config_path = case_dir / "run-config.json"
    config_path.write_text(json.dumps(config, indent=2) + "\n", encoding="ascii")
    blockdebug_path = case_dir / "blkdebug.ini"
    blockdebug_path.write_text(blkdebug_config(args.fault, begin // 512), encoding="ascii")
    manifest = {
        "run_id": run_id,
        "scenario": "fault-injection",
        "target_path": str(target),
        "target_regular_file": True,
        "target_bytes": IMAGE_BYTES,
        "target_initial_sha256": sha(original),
        "target_original_path": str(original_path),
        "target_original_sha256": sha(original),
        "usb_serial_expected": serial,
        "usb_serial_attached": serial,
        "confirmation": config["confirmation"],
        "owner_declaration": OWNER,
        "sector_size": sector,
        "block_count": blocks,
        "scratch_lba_configured": lba,
        "scratch_lba_physical": lba,
        "scratch_count": count,
        "scratch_bytes": SCRATCH_BYTES,
        "write_opcode": config["write_opcode"],
        "snapshot_sha256": config["snapshot_sha256"],
        "pattern_sha256": config["pattern_sha256"],
        "snapshot_path": str(case_dir / "snapshot.bin"),
        "pattern_path": str(case_dir / "pattern.bin"),
        "extra_target": {
            "path": str(decoy),
            "serial": f"DEC-{run_id[:16]}",
            "initial_sha256": sha(decoy_data),
        },
        "config_path": str(config_path),
        "fault_id": fault_id,
        "fault_type": args.fault,
        "fault_point": point,
        "fault_injection_boundary": boundary,
        "blkdebug_config": str(blockdebug_path),
    }
    create_file(case_dir / "snapshot.bin", snapshot)
    create_file(case_dir / "pattern.bin", pattern)
    (case_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="ascii")
    print(json.dumps({"config": str(config_path), "manifest": str(case_dir / "manifest.json"),
                      "target": str(target), "original": str(original_path), "decoy": str(decoy),
                      "blkdebug": str(blockdebug_path), "fault_id": fault_id}))


def main() -> None:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(required=True)
    create_parser = sub.add_parser("create")
    create_parser.add_argument("--directory", required=True)
    create_parser.add_argument("--sector", type=int, choices=(512, 4096), required=True)
    create_parser.add_argument("--opcode", choices=("write10", "write16"), required=True)
    create_parser.add_argument("--fault", choices=tuple(FAULTS), required=True)
    create_parser.set_defaults(func=create)
    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
