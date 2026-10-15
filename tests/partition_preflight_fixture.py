"""Populate only disposable QEMU qcow2 fixtures; never opens physical disks."""
import argparse
from pathlib import Path
import struct
import subprocess
import uuid
import zlib

p = argparse.ArgumentParser()
p.add_argument('--qemu-io')
p.add_argument('--raw', action='store_true', help='Sparse regular-file QEMU fixture only')
p.add_argument('--disk', required=True)
p.add_argument('--layout', choices=('Clear', 'Overlap', 'Corrupt', 'Mismatch', 'Unknown', 'Signatures', 'GptSignature', 'CrossSignature'), required=True)
a = p.parse_args()
disk = Path(a.disk).resolve()
if disk.name != ('patriot.raw' if a.raw else 'patriot.qcow2') or not disk.is_file() or Path(a.disk).is_symlink():
    raise SystemExit('Disposable patriot.qcow2 fixture required')
blocks = 468862128
entries = bytearray(16384)
for index, (first, last) in enumerate(((2048, 2099199), (2099200, 468861010 if a.layout == 'Overlap' else 468858879))):
    struct.pack_into('<16s16sQQQ72s', entries, index*128,
                     uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7').bytes_le,
                     uuid.UUID(int=index+1).bytes_le, first, last, 0, bytes(72))

def header(here, there, array):
    h = bytearray(512)
    struct.pack_into('<8sIIIIQQQQ16sQIII', h, 0, b'EFI PART', 0x10000, 92, 0, 0,
                     here, there, 34, blocks-34, uuid.UUID(int=123).bytes_le,
                     array, 128, 128, zlib.crc32(entries))
    struct.pack_into('<I', h, 16, zlib.crc32(h[:92]))
    return h

mbr = bytearray(512)
struct.pack_into('<B3sB3sII', mbr, 446, 0, bytes(3), 0xee, bytes(3), 1, blocks-1)
mbr[510:] = b'\x55\xaa'
backup = header(blocks-1, 1, blocks-33)
if a.layout == 'Corrupt':
    backup[16] ^= 1
if a.layout == 'Mismatch':
    backup[56] ^= 1
    struct.pack_into('<I', backup, 16, 0)
    struct.pack_into('<I', backup, 16, zlib.crc32(backup[:92]))
extra = []
if a.layout in ('GptSignature', 'CrossSignature'):
    scratch = bytearray(1024)
    scratch[508:516] = b'EFI PART' if a.layout == 'GptSignature' else b'NTFS    '
    extra.append(('scratch', 468861000, scratch))
if a.layout in ('Unknown', 'Signatures'):
    scratch = bytearray(512)
    scratch[:13] = b'unknown-owner'
    if a.layout == 'Signatures':
        scratch[32:40] = b'NTFS    '
        scratch[48:52] = b'\xfc\x4e\x2b\xa9'
        scratch[64:72] = b'LABELONE'
    extra.append(('scratch', 468861000, scratch))
for label, lba, data in (('mbr', 0, mbr), ('primary', 1, header(1, blocks-1, 2)),
                         ('entries', 2, entries), ('backup-entries', blocks-33, entries),
                         ('backup', blocks-1, backup), *extra):
    source = disk.parent / (label+'.bin')
    source.write_bytes(data)
    if a.raw:
        if disk.stat().st_size != blocks*512: raise SystemExit('Exact disposable fixture size required')
        with disk.open('r+b') as f:
            f.seek(lba*512); f.write(data)
    else:
        if not a.qemu_io: raise SystemExit('--qemu-io required for qcow2')
        subprocess.run([a.qemu_io, '-f', 'qcow2', '-c',
                        f'write -q -s {source.name} {lba*512} {len(data)}', str(disk)],
                       cwd=disk.parent, check=True)
