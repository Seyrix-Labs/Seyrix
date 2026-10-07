"""Deterministic raw GPT fixture; never mounts the image on the host."""
import argparse
import struct
import uuid
import zlib
from pathlib import Path

def image(path, sector=512, fault='none'):
    blocks = 8192
    entries = bytearray(16384)
    kind = uuid.UUID('0fc63daf-8483-4772-8e79-3d69d8477de4').bytes_le
    for i, (first, last) in enumerate(((64, 1023), (2048, blocks-65))):
        name = f'Seyrix test {i+1}'.encode('utf-16le')
        record = struct.pack('<16s16sQQQ72s', kind, uuid.UUID(int=i+1).bytes_le, first, last, 0, name)
        entries[i*128:(i+1)*128] = record
    if fault == 'outside':
        struct.pack_into('<Q', entries, 40, blocks)
    if fault == 'overlap':
        struct.pack_into('<Q', entries, 128+32, 1000)
    if fault == 'utf16':
        struct.pack_into('<H', entries, 56, 0xd800)
    disk_guid = uuid.UUID('11223344-5566-7788-99aa-bbccddeeff00').bytes_le
    array_sectors = len(entries)//sector
    def header(here, there, array):
        h = bytearray(sector)
        struct.pack_into('<8sIIIIQQQQ16sQIII', h, 0, b'EFI PART', 0x10000, 92, 0, 0,
                         here, there, 2+array_sectors, blocks-array_sectors-2, disk_guid,
                         array, 128, 128, zlib.crc32(entries))
        struct.pack_into('<I', h, 16, zlib.crc32(h[:92]))
        return h
    primary = header(1, blocks-1, 2)
    secondary = header(blocks-1, 1, blocks-array_sectors-1)
    if fault == 'signature': primary[0] ^= 1
    if fault == 'header-crc': primary[16] ^= 1
    if fault == 'array-crc': entries[0] ^= 1
    if fault == 'overflow':
        struct.pack_into('<Q', primary, 72, 0xffffffffffffffff)
        struct.pack_into('<I', primary, 16, 0)
        struct.pack_into('<I', primary, 16, zlib.crc32(primary[:92]))
    mbr = bytearray(sector)
    struct.pack_into('<B3sB3sII', mbr, 446, 0, bytes(3), 0xee, bytes(3), 1, blocks-1)
    mbr[510:512] = b'\x55\xaa'
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('wb') as f:
        for lba in range(blocks):
            # Repetition reduces fixture generation cost without changing bytes.
            pattern = bytes((lba*17+i*13+0x53)&255 for i in range(256))
            f.write(pattern*(sector//256))
        f.seek(0); f.write(mbr)
        f.seek(sector); f.write(primary)
        f.seek(2*sector); f.write(entries)
        f.seek((blocks-array_sectors-1)*sector); f.write(entries)
        f.seek((blocks-1)*sector); f.write(secondary)
        f.seek(500*sector); f.write(b'Seyrix Phase 7A read-only NVMe fixture\n')
    return path

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('path'); p.add_argument('--sector', type=int, choices=(512,4096), default=512)
    p.add_argument('--fault', default='none', choices=('none','signature','header-crc','array-crc','outside','overlap','utf16','overflow'))
    args = p.parse_args(); image(args.path, args.sector, args.fault)
