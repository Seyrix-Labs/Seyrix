import ctypes as C
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
lib = C.CDLL(str(ROOT / 'build/snapshotfs_host.dll'))
lib.sx_attach.argtypes = [C.c_void_p, C.c_int]
lib.sx_call.argtypes = [C.c_uint, C.c_uint, C.c_uint, C.c_char_p, C.c_size_t,
                        C.c_void_p, C.c_size_t, C.POINTER(C.c_uint), C.POINTER(C.c_size_t)]
disk = (C.c_ubyte * (38 * 512))()

def attach(blob=None, authorized=True):
    if blob is not None:
        C.memmove(disk, blob, len(disk))
    lib.sx_attach(disk, authorized)

def call(op, node=0, parent=0, name=None, offset=0, payload=None, size=0, expected=0):
    buffer = C.create_string_buffer(payload) if payload is not None else C.create_string_buffer(512)
    if payload is not None:
        size = len(payload)
    out, count = C.c_uint(), C.c_size_t()
    result = lib.sx_call(op, node, parent, name.encode() if name else None,
                         offset, buffer, size, C.byref(out), C.byref(count))
    assert result == expected, (op, result, expected)
    return out.value, buffer.raw[:count.value]

def fresh():
    attach(bytes(len(disk)))
    call(0)
    call(1)

def hash32(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xffffffff
    return h

def resign(blob, bank):
    base = bank * 19 * 512
    struct.pack_into('<I', blob, base + 12, hash32(blob[base+512:base+19*512]))
    struct.pack_into('<I', blob, base + 24, 0)
    struct.pack_into('<I', blob, base + 24, hash32(blob[base:base+512]))

if len(sys.argv) == 3:
    path = Path(sys.argv[2])
    if sys.argv[1] == 'write':
        fresh()
        directory, _ = call(3, name='persist')
        node, _ = call(2, parent=directory, name='file')
        call(6, node=node, payload=b'separate host process persistence')
        call(10)
        path.write_bytes(bytes(disk))
    else:
        attach(path.read_bytes())
        call(1)
        directory, _ = call(4, name='persist')
        node, _ = call(4, parent=directory, name='file')
        assert call(5, node=node, size=512)[1] == b'separate host process persistence'
    sys.exit(0)

attach(bytes(len(disk)), authorized=False)
call(0, expected=-2)
call(1, expected=-2)
assert lib.sx_events() == 0 and lib.sx_reads() == 0
print('PASS: unauthorized fixture rejected before any I/O')
fresh()
assert lib.sx_busy_contract() == -8
directory, _ = call(3, name='dir')
node, _ = call(2, parent=directory, name='file')
call(2, parent=directory, name='file', expected=-7)
call(2, name='../bad', expected=-1)
call(2, name='x'*32, expected=-1)
call(6, node=node, payload=b'abc')
call(6, node=node, offset=8, payload=b'XYZ')
assert call(5, node=node, size=512)[1] == b'abc'+bytes(5)+b'XYZ'
call(7, node=node, size=2)
call(7, node=node, size=11)
assert call(5, node=node, size=512)[1] == b'ab'+bytes(9)
call(6, node=node, offset=511, payload=b'xx', expected=-5)
call(8, node=directory, expected=-8)
call(10)
attach(bytes(disk)); call(1)
assert call(5, node=node, size=512)[1] == b'ab'+bytes(9)
call(8, node=node); call(8, node=directory)
for i in range(15):
    call(2, name=f'n{i}')
call(2, name='full', expected=-5)
call(8, node=1)
call(2, name='reused')
print('PASS: create/read/write/sparse zeroing/truncate/remount/directories/full/reclamation/busy')

fresh()
parent = 0
for i in range(14):
    parent, _ = call(3, parent=parent, name=f'd{i}')
node, _ = call(2, parent=parent, name='binary')
binary = bytes(range(256))*2
call(6, node=node, payload=binary)
call(10); attach(bytes(disk)); call(1)
assert call(5, node=node, size=512)[1] == binary
assert call(5, node=node, offset=2**64-1, size=512)[1] == b''
call(6, node=node, offset=2**64-1, payload=b'x', expected=-5)
print('PASS: maximum directory depth, 512-byte binary file, huge offset bounds, remount')

fresh(); node, _ = call(2, name='file'); call(6, node=node, payload=b'old')
baseline = bytes(disk)
for event in range(1, 5):
    attach(baseline); lib.sx_read_fault(event); call(1, expected=-3)
    assert lib.sx_reads() == event
    call(1, expected=-3); assert lib.sx_reads() == event
for op in (9, 10):
    attach(baseline); call(1); lib.sx_fault(1, 0)
    call(op, expected=-3); call(op, expected=-3)
    assert lib.sx_events() == 1
print('PASS: 4 mount read failures and sync/unmount flush failures poison session')
cases = 0
for event in range(1, 7):
    for mode in range(3):
        attach(baseline); call(1); lib.sx_fault(event, mode)
        call(6, node=node, payload=b'new', expected=-3)
        assert lib.sx_events() == event
        call(9, expected=-3)
        assert lib.sx_events() == event  # Poisoned session never retries.
        saved = bytes(disk); attach(saved)
        out, count = C.c_uint(), C.c_size_t()
        result = lib.sx_call(1, 0, 0, None, 0, None, 0, C.byref(out), C.byref(count))
        assert result in (0, -4), (event, mode, result)
        if result == 0:
            contents = call(5, node=node, size=512)[1]
            assert contents in (b'old', b'new'), (event, mode, contents)
        cases += 1
print(f'PASS: {cases} write/flush failure cuts, before/after/torn completion; no unsafe retry')

for offset in (0, 8, 12, 16, 24, 28, 512, 19*512, 20*512, len(disk)-1):
    damaged = bytearray(baseline); damaged[offset] ^= 1
    attach(bytes(damaged)); call(1, expected=-4)
print('PASS: 10 superblock/payload corruption locations rejected')

# Checksummed but structurally invalid metadata: parent cycle, bad type, size,
# dirty free space, duplicate names, reserved bytes. Both banks tested separately.
for bank in range(2):
    for kind in range(6):
        damaged = bytearray(baseline); base = bank*19*512+512
        if kind == 0: damaged[base+64+1] = 1
        if kind == 1: damaged[base+64] = 3
        if kind == 2: struct.pack_into('<H', damaged, base+64+34, 513)
        if kind == 3: damaged[base+1024+15*512] = 1
        if kind == 4:
            damaged[base+128:base+192] = damaged[base+64:base+128]
        if kind == 5: damaged[base+64+36] = 1
        resign(damaged, bank); attach(bytes(damaged)); call(1, expected=-4)
print('PASS: 12 checksummed invalid allocation/parent/name/size/reserved structures rejected')

for bank in range(2):
    for generation in (0, 9, 10):
        damaged = bytearray(baseline)
        struct.pack_into('<Q', damaged, bank*19*512+16, generation)
        resign(damaged, bank); attach(bytes(damaged)); call(1, expected=-4)
print('PASS: 6 invalid generation/order structures rejected')

damaged = bytearray(baseline)
for bank, generation in ((0, 2**64-1), (1, 2**64-2)):
    struct.pack_into('<Q', damaged, bank*19*512+16, generation)
    resign(damaged, bank)
attach(bytes(damaged)); call(1)
lib.sx_fault(0, 0); call(6, node=node, payload=b'new', expected=-5)
assert lib.sx_events() == 0
print('PASS: generation exhaustion rejects mutation before I/O')

for bank in range(2):
    damaged = bytearray(baseline); base = bank*19*512+512
    for index, parent in ((1, 2), (2, 1)):
        entry = base+index*64
        damaged[entry:entry+64] = bytes(64)
        damaged[entry:entry+4] = bytes((2, parent, ord('a')+index, 0))
        damaged[base+1024+index*512:base+1024+(index+1)*512] = bytes(512)
    resign(damaged, bank); attach(bytes(damaged)); call(1, expected=-4)
print('PASS: 2 checksummed directory cycles rejected')

for event in range(1, 13):
    attach(bytes(len(disk))); lib.sx_fault(event, 0); call(0, expected=-3)
    assert lib.sx_events() == event
    attach(bytes(disk)); call(1, expected=-4)
print('PASS: 12 interrupted format cuts rejected')

# Simulated process death after each successfully completed commit event.
# Failure-before-next-event preserves the same durable state at the cut.
for cut in range(7):
    attach(baseline); call(1)
    if cut < 6: lib.sx_fault(cut+1, 0)
    call(6, node=node, payload=b'new', expected=-3 if cut < 6 else 0)
    attach(bytes(disk))
    out, count = C.c_uint(), C.c_size_t()
    result = lib.sx_call(1, 0, 0, None, 0, None, 0, C.byref(out), C.byref(count))
    assert result in (0, -4)
    if result == 0: assert call(5, node=node, size=512)[1] in (b'old', b'new')
print('PASS: 7 crash cuts discard volatile cache; only valid old/new or mount rejection')

path = ROOT / 'build/snapshotfs-disposable.img'
subprocess.run([sys.executable, __file__, 'write', str(path)], check=True)
subprocess.run([sys.executable, __file__, 'read', str(path)], check=True)
print('PASS: separate host processes persist file-backed fixture; QEMU evidence belongs to the separate guest suite')
