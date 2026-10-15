"""Independent deterministic FAT32/GPT writer. Fixtures only; no OS mounting."""
import argparse
import hashlib
import json
import struct
import uuid
import zlib
from pathlib import Path

def fnv(data):
    h = 14695981039346656037
    for b in data:
        h = ((h ^ b) * 1099511628211) & ((1 << 64) - 1)
    return f'{h:016x}'

def fixture(path, sector=512, fault='none', gpt=False, spc=1, mbr=False):
    if gpt and mbr:
        raise ValueError('Choose GPT or MBR, not both.')
    clusters = 65530
    reserved = 32
    fatsz = ((clusters + 2) * 4 + sector - 1) // sector
    fats = 2 if fault in ('active-fat','bad-active-fat') else 1
    data = reserved + fats * fatsz
    total = data + clusters * spc
    cluster_bytes = sector * spc
    base = 64 if gpt or mbr else 0
    blocks = base + total + (64 if gpt else 0)
    boot = bytearray(sector)
    boot[:3] = b'\xeb\x58\x90'
    boot[3:11] = b'SEYRIX7B'
    struct.pack_into('<HBHBHHBHHHII', boot, 11, sector, spc, reserved, fats, 0, 0, 0xf8, 0, 63, 255, base, total)
    struct.pack_into('<IHHIHH', boot, 36, fatsz, 0x81 if fats == 2 else 0, 0, 2, 1, 6)
    boot[64:66] = b'\x80\x00'
    boot[66] = 0x29
    boot[71:82] = b'SEYRIX7B   '
    boot[82:90] = b'FAT32   '
    boot[510:512] = b'\x55\xaa'
    fat = bytearray(fatsz * sector)
    def link(chain):
        for i, c in enumerate(chain):
            struct.pack_into('<I', fat, c * 4, chain[i + 1] if i + 1 < len(chain) else 0x0fffffff)
    struct.pack_into('<II', fat, 0, 0x0ffffff8, 0xffffffff)
    root_chain = [2, 20, 21, 22]
    link(root_chain)
    link([3]); link([4]); link([5]); link([6]); link([7, 14, 8, 16, 9])
    link([10]); link([11, 12]); link([30, 31, 32])
    def entry(name, cluster=0, size=0, directory=False):
        stem, _, ext = name.partition('.')
        e = bytearray(32)
        e[:11] = (stem.upper().ljust(8) + ext.upper().ljust(3)).encode('ascii')
        e[11] = 16 if directory else 32
        struct.pack_into('<H', e, 20, cluster >> 16)
        struct.pack_into('<HI', e, 26, cluster & 65535, size)
        return e
    large = bytes((i * 37 + i // 251 + 19) & 255 for i in range(cluster_bytes * 5 - 17))
    files = {
        '/hello.txt': b'Seyrix Phase 7B FAT32 hello\n',
        '/system/version.txt': b'Seyrix Phase 7B read-only VFS\n',
        '/tests/large.bin': large,
        '/empty.txt': b'',
        '/exact.bin': bytes((i * 11) & 255 for i in range(cluster_bytes)),
        '/multi.bin': bytes((i * 7) & 255 for i in range(cluster_bytes * 2)),
        '/longna~1.txt': b'Validated short alias\n',
        '/tail.txt': b'Directory crosses clusters\n',
    }
    entries = [entry('HELLO.TXT', 3, len(files['/hello.txt'])), entry('SYSTEM', 4, directory=True),
               entry('TESTS', 5, directory=True), entry('EMPTY.TXT'), entry('EXACT.BIN', 10, cluster_bytes),
               entry('MULTI.BIN', 11, cluster_bytes * 2)]
    # Deliberately ignored LFN preceding a safe alias. Corruption cannot make a
    # name or cluster pointer appear through this unsupported feature.
    lfn = bytearray(32); lfn[0] = 0x41; lfn[11] = 15
    entries += [lfn, entry('LONGNA~1.TXT', 6, len(files['/longna~1.txt']))]
    for i in range(cluster_bytes // 32 + 3):
        entries.append(entry(f'F{i:07}.TXT'))
    entries.append(entry('TAIL.TXT', 13, len(files['/tail.txt'])))
    link([13])
    root = bytearray(cluster_bytes * 4)
    for i, e in enumerate(entries): root[i * 32:(i + 1) * 32] = e
    system = entry('VERSION.TXT', 15, len(files['/system/version.txt']))
    link([15])
    tests = entry('LARGE.BIN', 7, len(large))
    # Faults use the same valid baseline and alter one invariant.
    if fault == 'signature': boot[510] = 0
    if fault == 'bpb': struct.pack_into('<H', boot, 11, 1024)
    if fault == 'spc': boot[13] = 3
    if fault == 'fat16': struct.pack_into('<I', boot, 32, data + 100)
    if fault == 'overflow': struct.pack_into('<I', boot, 36, 0xffffffff)
    if fault == 'root': struct.pack_into('<I', boot, 44, clusters + 2)
    if fault == 'root-loop': struct.pack_into('<I', fat, 2 * 4, 2)
    if fault == 'loop-tail': struct.pack_into('<I', fat, 9 * 4, 14)
    if fault == 'bad-active-fat': struct.pack_into('<H', boot, 40, 0x82)
    if fault in ('bad-fat', 'loop', 'outside', 'premature'):
        value = {'bad-fat': 0x0ffffff7, 'loop': 7, 'outside': clusters + 2, 'premature': 0x0fffffff}[fault]
        struct.pack_into('<I', fat, 7 * 4, value)
    if fault == 'directory': root[11] = 0xc0
    if fault == 'size': struct.pack_into('<I', root, 28, 0xffffffff)
    if fault == 'short-name': root[0] = ord('/')
    if fault == 'lfn': root[6 * 32:7 * 32] = bytes([0xff, *([0] * 10), 15, *([0xff] * 20)])
    path = Path(path); path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('wb') as f:
        f.truncate(blocks * sector)
        def put(lba, value): f.seek(lba * sector); f.write(value)
        put(base, boot)
        for i in range(fats): put(base + reserved + i * fatsz, fat if i == fats - 1 else bytes(len(fat)))
        for i, c in enumerate(root_chain): put(base + data + (c - 2) * spc, root[i * cluster_bytes:(i + 1) * cluster_bytes])
        put(base + data + (4 - 2) * spc, system)
        put(base + data + (5 - 2) * spc, tests)
        for name, chain in (('/hello.txt', [3]), ('/system/version.txt', [15]), ('/tests/large.bin', [7,14,8,16,9]),
                            ('/exact.bin', [10]), ('/multi.bin', [11,12]), ('/longna~1.txt', [6]), ('/tail.txt', [13])):
            for i, c in enumerate(chain): put(base + data + (c - 2) * spc, files[name][i * cluster_bytes:(i + 1) * cluster_bytes])
        if gpt:
            entries_gpt = bytearray(16384)
            kind = uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7').bytes_le
            struct.pack_into('<16s16sQQQ72s', entries_gpt, 0, kind, uuid.UUID(int=7).bytes_le, base, base + total - 1, 0, 'Seyrix FAT32'.encode('utf-16le'))
            arr = len(entries_gpt) // sector
            guid = uuid.UUID('11223344-5566-7788-99aa-bbccddeeff00').bytes_le
            def header(here, there, location):
                h = bytearray(sector)
                struct.pack_into('<8sIIIIQQQQ16sQIII', h, 0, b'EFI PART', 0x10000, 92, 0, 0, here, there, 2 + arr, blocks - arr - 2, guid, location, 128, 128, zlib.crc32(entries_gpt))
                struct.pack_into('<I', h, 16, zlib.crc32(h[:92])); return h
            mbr = bytearray(sector); mbr[510:512] = b'\x55\xaa'
            struct.pack_into('<B3sB3sII', mbr, 446, 0, bytes(3), 0xee, bytes(3), 1, blocks - 1)
            put(0, mbr); put(1, header(1, blocks - 1, 2)); put(2, entries_gpt)
            put(blocks - arr - 1, entries_gpt); put(blocks - 1, header(blocks - 1, 1, blocks - arr - 1))
        elif mbr:
            mbr_sector = bytearray(sector)
            struct.pack_into('<B3sB3sII', mbr_sector, 446, 0, bytes(3), 0x0c, bytes(3),
                             base * (sector // 512), total * (sector // 512))
            mbr_sector[510:512] = b'\x55\xaa'
            put(0, mbr_sector)
        if fault == 'truncated': f.truncate((total - 1) * sector)
    manifest = {name: {'size':len(b), 'sha256':hashlib.sha256(b).hexdigest(), 'fnv1a64':fnv(b)} for name,b in files.items()}
    path.with_suffix('.json').write_text(json.dumps(manifest, indent=2))
    return path, files

if __name__ == '__main__':
    p = argparse.ArgumentParser(); p.add_argument('path'); p.add_argument('--sector', type=int, default=512); p.add_argument('--gpt', action='store_true'); p.add_argument('--mbr', action='store_true'); p.add_argument('--fault', default='none'); p.add_argument('--inject', action='store_true')
    a = p.parse_args()
    if a.inject:
        assert a.gpt and a.fault in ('root-loop','premature')
        # Corrupt only our generated fixture after bootloader probing has ended.
        # QEMU's namespace stays readonly; Seyrix never issues a storage write.
        with Path(a.path).open('r+b') as f:
            f.seek(64 * a.sector); b = f.read(a.sector)
            assert b[3:11] == b'SEYRIX7B' and struct.unpack_from('<H', b, 11)[0] == a.sector
            reserved = struct.unpack_from('<H', b, 14)[0]
            f.seek((64 + reserved) * a.sector + (2 if a.fault == 'root-loop' else 7) * 4)
            f.write(struct.pack('<I', 2 if a.fault == 'root-loop' else 0x0fffffff))
    else:
        fixture(a.path, a.sector, a.fault, a.gpt, mbr=a.mbr)
