import json
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[1])
state = struct.unpack('<512Q', (directory / 'state.bin').read_bytes())
assert state[0] == 0x5345583656310001 and state[1] == 1
assert state[511] == state[0]
assert state[9] == 159 and 8 <= state[10] <= 64
assert state[10] == state[12] and state[11] == state[22]
assert state[10] <= state[22] <= state[10]+2 and state[13] == state[14]
assert state[15] == 0x50 and state[16] in (0, 1) and state[17] <= 255
assert state[20] >= state[21]
assert state[25] == 1
rsdp = (directory / 'rsdp.bin').read_bytes()
assert rsdp[:8] == b'RSD PTR ' and sum(rsdp[:20]) % 256 == 0
if rsdp[15] >= 2:
    assert struct.unpack_from('<I', rsdp, 20)[0] == 36 and sum(rsdp) % 256 == 0
root = (directory / 'root.bin').read_bytes()
length = struct.unpack_from('<I', root, 4)[0]
assert root[:4] == (b'XSDT' if state[6] else b'RSDT')
assert sum(root[:length]) % 256 == 0
assert state[3] == struct.unpack_from('<Q' if state[6] else '<I', rsdp, 24 if state[6] else 16)[0]
stride = 8 if state[6] else 4
ioapics, overrides, ecam = [], {}, []
for offset in range(36, length, stride):
    data = (directory / f'table-{offset}.bin').read_bytes()
    size = struct.unpack_from('<I', data, 4)[0]
    # Only tables consumed here need to fit this independently dumped window.
    if data[:4] not in (b'APIC', b'MCFG'):
        continue
    assert 44 <= size <= len(data) and sum(data[:size]) % 256 == 0
    if data[:4] == b'APIC':
        lapic = struct.unpack_from('<I', data, 36)[0]
        at = 44
        while at < size:
            kind, n = data[at:at+2]
            assert n >= 2 and at+n <= size
            if kind == 1:
                ioapics.append((data[at+2], *struct.unpack_from('<II', data, at+4)))
            elif kind == 2:
                source = data[at+3]
                gsi, flags = struct.unpack_from('<IH', data, at+4)
                overrides[source] = (gsi, int(flags & 3 == 3), int(flags >> 2 & 3 == 3))
            elif kind == 5:
                lapic = struct.unpack_from('<Q', data, at+4)[0]
            at += n
        assert state[4] == lapic
    else:
        for at in range(44, size, 16):
            ecam.append(struct.unpack_from('<QHBB', data, at))
assert len(ioapics) == state[7] and len(overrides) == state[8]
for i, (identity, address, base) in enumerate(ioapics):
    record = state[32+i*8:40+i*8]
    assert tuple(record[:3]) == (identity, address, base)
    assert record[3] == (record[4] >> 16 & 255)+1 and 1 <= record[3] <= 120
for irq in range(16):
    record = state[128+irq*4:132+irq*4]
    assert bool(record[0]) == (irq in overrides)
    if irq in overrides:
        assert tuple(record[1:]) == overrides[irq]
assert state[18] == overrides.get(0, (0, 0, 0))[0]
assert bool(state[5]) == bool(ecam) and state[19] == len(ecam)
for i, allocation in enumerate(ecam):
    assert tuple(state[192+i*4:196+i*4]) == allocation
result = dict(rsdp=hex(state[2]), root=hex(state[3]), root_type=root[:4].decode(),
              lapic=hex(state[4]), mode='x2APIC' if state[16] else 'xAPIC', destination=state[17],
              ioapics=ioapics, overrides=overrides, mcfg=ecam, vector=state[15],
              deliveries=state[10], dispatched_vectors=state[22], eois=state[11], pmm_before=state[13], pmm_after=state[14],
              apic_page_table_frames=state[20]-state[21])
(directory / 'results.json').write_text(json.dumps(result, indent=2)+'\n')
print('PASS: independently dumped firmware agrees with kernel state; repeated IOAPIC delivery, EOI and exact PMM recovery.')
