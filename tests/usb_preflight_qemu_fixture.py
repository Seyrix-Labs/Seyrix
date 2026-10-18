#!/usr/bin/env python3
"""Create small disposable regular-file QEMU media for USB preflight cases."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import zlib

IMAGE_BYTES = 16 * 1024 * 1024


def sha(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def put_file(path: Path, data: bytes) -> None:
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb", closefd=False) as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
    finally:
        os.close(fd)
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or info.st_size != len(data):
        raise RuntimeError(f"fixture is not a single-link regular file of the exact size: {path}")


def mbr(data: bytearray, sector: int, blocks: int, protective: bool = False, overlap: bool = False) -> None:
    data[510:512] = b"\x55\xaa"
    if protective:
        first, count, kind = 1, blocks - 1, 0xEE
    else:
        first, count, kind = 8, max(1, blocks - 16), 0x07
    e = 446
    data[e + 4] = kind
    data[e + 8:e + 12] = first.to_bytes(4, "little")
    data[e + 12:e + 16] = count.to_bytes(4, "little")
    if overlap:
        e = 462
        data[e + 4] = 0x83
        data[e + 8:e + 12] = (first + count // 2).to_bytes(4, "little")
        data[e + 12:e + 16] = max(1, count // 2).to_bytes(4, "little")


def make_gpt(data: bytearray, sector: int, blocks: int, bad_crc: bool = False) -> None:
    mbr(data, sector, blocks, protective=True)
    entries = bytearray(128)
    entries[0:16] = bytes.fromhex("28732ac11ff8d211ba4b00a0c93ec93b")
    entries[16:32] = bytes.fromhex("102030405060708090a0b0c0d0e0f001")
    entries[32:40] = (40).to_bytes(8, "little")
    entries[40:48] = (min(100, blocks - 34)).to_bytes(8, "little")
    entry_crc = zlib.crc32(entries) & 0xFFFFFFFF
    if bad_crc:
        entry_crc ^= 1
    primary_entries = 2 * sector
    backup_entries = (blocks - 2) * sector
    data[primary_entries:primary_entries + len(entries)] = entries
    data[backup_entries:backup_entries + len(entries)] = entries

    def header(current: int, backup: int, entries_lba: int) -> bytes:
        h = bytearray(sector)
        h[0:8] = b"EFI PART"
        h[8:12] = (0x00010000).to_bytes(4, "little")
        h[12:16] = (92).to_bytes(4, "little")
        h[24:32] = current.to_bytes(8, "little")
        h[32:40] = backup.to_bytes(8, "little")
        h[40:48] = (34).to_bytes(8, "little")
        h[48:56] = (blocks - 34).to_bytes(8, "little")
        h[56:72] = bytes.fromhex("abcdef0123456789abcdef0123456789")
        h[72:80] = entries_lba.to_bytes(8, "little")
        h[80:84] = (1).to_bytes(4, "little")
        h[84:88] = (128).to_bytes(4, "little")
        h[88:92] = entry_crc.to_bytes(4, "little")
        h[16:20] = (zlib.crc32(h[:92]) & 0xFFFFFFFF).to_bytes(4, "little")
        return bytes(h)

    data[sector:2 * sector] = header(1, blocks - 1, 2)
    data[(blocks - 1) * sector:blocks * sector] = header(blocks - 1, 1, blocks - 2)


def create(args: argparse.Namespace) -> None:
    root = Path(args.directory).resolve()
    root.mkdir(parents=True, exist_ok=False)
    blocks = IMAGE_BYTES // args.sector
    if IMAGE_BYTES % args.sector or blocks < 128:
        raise RuntimeError("fixture geometry is invalid")
    data = bytearray(IMAGE_BYTES)
    if args.layout == "mbr":
        mbr(data, args.sector, blocks)
    elif args.layout == "mbr-overlap":
        mbr(data, args.sector, blocks, overlap=True)
    elif args.layout == "gpt":
        make_gpt(data, args.sector, blocks)
    elif args.layout == "gpt-bad-crc":
        make_gpt(data, args.sector, blocks, bad_crc=True)
    target = root / "media.img"
    put_file(target, bytes(data))
    manifest = {
        "path": str(target), "bytes": IMAGE_BYTES, "sector_size": args.sector,
        "logical_blocks": blocks, "layout": args.layout, "sha256": sha(target),
        "owner": "fresh-disposable-regular-file-backed-qemu-media",
    }
    output = root / "fixture.json"
    output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="ascii")
    print(json.dumps(manifest))


def verify(args: argparse.Namespace) -> None:
    manifest = json.loads(Path(args.manifest).read_text(encoding="ascii"))
    path = Path(manifest["path"])
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or info.st_size != manifest["bytes"]:
        raise RuntimeError(f"QEMU media is not the original single-link regular file: {path}")
    actual = sha(path)
    if actual != manifest["sha256"]:
        raise RuntimeError(f"QEMU backing image changed: {path}")
    print(json.dumps({"status": "PASS", "path": str(path), "bytes": info.st_size,
                      "initial_sha256": manifest["sha256"], "final_sha256": actual,
                      "whole_image_unchanged": True}))


def main() -> None:
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="command", required=True)
    create_parser = sub.add_parser("create")
    create_parser.add_argument("--directory", required=True)
    create_parser.add_argument("--sector", type=int, choices=(512, 4096), required=True)
    create_parser.add_argument("--layout", choices=("blank", "mbr", "mbr-overlap", "gpt", "gpt-bad-crc"), required=True)
    create_parser.set_defaults(run=create)
    verify_parser = sub.add_parser("verify")
    verify_parser.add_argument("--manifest", required=True)
    verify_parser.set_defaults(run=verify)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
