import ctypes as C
import json
import struct as S
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
lib = C.CDLL(str(root / 'build/elf_host.dll'))
lib.elf_host_load.argtypes = [C.c_void_p, C.c_size_t, C.c_uint, C.c_uint, C.c_int]
lib.elf_host_byte.argtypes = lib.elf_host_permissions.argtypes = [C.c_uint64]
app = (root / 'build/nativehello.elf').read_bytes()
phoff = S.unpack_from('<Q', app, 32)[0]
phnum = S.unpack_from('<H', app, 56)[0]
headers = [S.unpack_from('<IIQQQQQQ', app, phoff + 56*i) for i in range(phnum)]
results = []
assert lib.startup_host_test() == 0, 'production startup bounded vector/alignment/pointers'
results.append({'case': 'production startup count/bytes/offset/terminator bounds and maximum vector', 'status': 'PASS'})
def run(name, data, expected, budget=64, fail=0):
    buf = C.create_string_buffer(bytes(data))
    for file in (0, 1):
        actual = lib.elf_host_load(buf, len(data), budget, fail if file else 0, file)
        target = expected if file or not fail else 1
        assert actual == target, (name, file, actual, target)
        if actual:
            for _, flags, off, va, _, filesz, memsz, _ in headers:
                assert lib.elf_host_permissions(va) == flags & 3
                for at in range(filesz):
                    assert lib.elf_host_byte(va+at) == data[off+at], (name, 'file byte', at)
                for at in range(filesz, memsz):
                    assert lib.elf_host_byte(va+at) == 0, (name, 'BSS', at)
        assert lib.elf_host_recovery() == 1
    results.append({'case': name, 'status': 'PASS'})
def mutate(name, offset, fmt, value):
    b = bytearray(app); S.pack_into(fmt, b, offset, value); run(name, b, 0)
run('independent app bytes/BSS/permissions/recovery', app, 1)
for n in (0, 63, phoff + 56*phnum - 1, len(app)//2):
    run(f'truncated-{n}', app[:n], 0)
for name, offset, fmt, value in (
    ('magic',0,'<I',0), ('class',4,'B',1), ('endian',5,'B',2),
    ('osabi',7,'B',3), ('PIE',16,'<H',3), ('machine',18,'<H',3),
    ('flags',48,'<I',1), ('header-size',52,'<H',63), ('ph-size',54,'<H',55),
    ('no-headers',56,'<H',0), ('header-count',56,'<H',129),
    ('header-offset-overflow',32,'<Q',2**64-1), ('entry-outside',24,'<Q',0x60000000),
    ('entry-data',24,'<Q',headers[1][3]),
    ('dynamic',phoff,'<I',2), ('interpreter',phoff,'<I',3), ('TLS',phoff,'<I',7),
    ('unknown-segment',phoff,'<I',0x6474e551),
    ('WX',phoff+4,'<I',7), ('no-read',phoff+4,'<I',1), ('unknown-flags',phoff+4,'<I',13),
    ('file-offset-overflow',phoff+8,'<Q',2**64-1),
    ('va-overflow',phoff+16,'<Q',2**64-1), ('kernel-va',phoff+16,'<Q',0xffffffff80000000),
    ('stack',phoff+16,'<Q',0x70000000), ('zero-mem',phoff+40,'<Q',0),
    ('filesz-memsz',phoff+32,'<Q',2**64-1), ('align',phoff+48,'<Q',3),
    ('overlap',phoff+56+16,'<Q',headers[0][3]),
    ('entry-BSS',24,'<Q',headers[0][3]+headers[0][5]),
):
    mutate(name, offset, fmt, value)
# Disjoint byte ranges sharing a page must fail before any allocation.
b = bytearray(app)
S.pack_into('<Q', b, phoff+56+16, headers[0][3]+headers[0][5])
S.pack_into('<Q', b, phoff+56+48, 1)
run('page overlap', b, 0)
for budget in (0,1,2): run(f'allocation rollback {budget}', app, 0, budget=budget)
for fail in (1,2,3,4): run(f'VFS short/error read {fail}', app, 0, fail=fail)
out = Path(sys.argv[1]); out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(json.dumps(results, indent=2))
print(f'PASS: {len(results)} production ELF host cases, image and VFS paths, exact mock frame recovery.')
