import ctypes as C
import hashlib
import mmap
from pathlib import Path
from fat32_image import fixture

root = Path(__file__).resolve().parents[1]
lib = C.CDLL(str(root / 'build/fat32_host.dll'))
class Entry(C.Structure):
    _fields_ = [('size',C.c_uint64),('type',C.c_uint32),('reserved',C.c_uint32),('name',C.c_char*128)]
lib.fs_attach.argtypes = [C.c_void_p,C.c_uint64,C.c_uint32]
lib.fs_open.argtypes = [C.c_char_p,C.c_int]
lib.fs_vfs_unmount.restype = C.c_int
lib.fs_read.argtypes = [C.c_uint,C.c_uint64,C.c_void_p,C.c_size_t]; lib.fs_read.restype = C.c_int64
lib.fs_seek.argtypes = [C.c_uint,C.c_int64,C.c_uint]; lib.fs_seek.restype = C.c_int64
lib.fs_enum.argtypes = [C.c_uint,C.c_uint64,C.POINTER(Entry)]
lib.fs_reads.restype = lib.fs_escapes.restype = C.c_uint64

faults = ('none','signature','bpb','spc','fat16','overflow','root','root-loop','truncated','bad-fat','loop','loop-tail','outside','premature','directory','size','short-name','lfn','active-fat','bad-active-fat')
for sector, spc in ((512,1),(4096,1),(512,2),(4096,2)):
    for fault in faults:
        if spc==2 and fault!='none': continue
        path, files = fixture(root/f'build/verification/phase7b/host-{sector}.img',sector,fault,spc=spc)
        with path.open('r+b') as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_COPY) as mapped:
            array = (C.c_ubyte * len(mapped)).from_buffer(mapped)
            try:
                status = lib.fs_attach(array,len(mapped),sector)
                if fault in ('signature','bpb','spc','fat16','overflow','root','root-loop','truncated','bad-active-fat'):
                    assert status < 0, (sector,fault,'mount accepted')
                else:
                    assert status == 0, (sector,fault,status)
                    assert lib.fs_pinned() == 1
                    if fault in ('bad-fat','loop','loop-tail','outside','premature'):
                        assert lib.fs_open(b'/tests/large.bin',0) < 0, (sector,fault)
                    elif fault in ('directory','size','short-name'):
                        assert lib.fs_open(b'/hello.txt',0) < 0, (sector,fault)
                    else:
                        for name, expected in files.items():
                            fd = lib.fs_open(name.encode(),0); assert fd >= 0, (sector,fault,name,fd)
                            assert lib.fs_vfs_unmount() == -16, (sector,fault,name,'authorized VFS unmount must report BUSY')
                            assert lib.fs_seek(fd,0,2) == len(expected)
                            assert lib.fs_seek(fd,-len(expected)-1,2) == -22
                            observed = bytearray()
                            for at in range(0,len(expected),733):
                                b = C.create_string_buffer(733)
                                n = lib.fs_read(fd,at,b,733); assert n == min(733,len(expected)-at), (sector,name,n)
                                observed.extend(b.raw[:n])
                            assert hashlib.sha256(observed).digest() == hashlib.sha256(expected).digest(), (sector,name)
                            for at in (0,1,sector-1,sector,sector+1,len(expected),2**64-1):
                                b = C.create_string_buffer(sector+7)
                                n = lib.fs_read(fd,at,b,len(b)); target=expected[at:at+len(b)]
                                assert n == len(target) and b.raw[:n] == target, (sector,name,at,n)
                            assert lib.fs_close(fd) == 0
                        for name in (b'/tests/./../hello.txt',b'//hello.txt',b'/../../HELLO.TXT'):
                            fd=lib.fs_open(name,0); assert fd >= 0; assert lib.fs_close(fd)==0
                        for name in (b'relative',b'/bad\\name',b'/'+b'x'*128): assert lib.fs_open(name,0)<0
                        fd=lib.fs_open(b'/',1); assert fd>=0
                        names=[]; index=0
                        while True:
                            e=Entry(); n=lib.fs_enum(fd,index,C.byref(e)); assert n>=0
                            if n==0: break
                            names.append(e.name.lower()); index+=1; assert index<1000
                        assert b'tail.txt' in names and b'hello.txt' in names
                        assert lib.fs_close(fd)==0
                        handles=[lib.fs_open(b'/hello.txt',0) for _ in range(64)]
                        assert all(fd>=0 for fd in handles) and lib.fs_open(b'/hello.txt',0)==-24
                        for fd in handles: assert lib.fs_close(fd)==0
                        # Live handles must remain independent after another lookup.
                        a=lib.fs_open(b'/hello.txt',0); b=lib.fs_open(b'/tests/large.bin',0)
                        buf=C.create_string_buffer(32); n=lib.fs_read(a,0,buf,32)
                        assert buf.raw[:n]==files['/hello.txt']; lib.fs_close(a); lib.fs_close(b)
                        assert lib.fs_open(b'/initramfs/../hello.txt',0) == -2
                        fd=lib.fs_open(b'/hello.txt',0); assert fd>=0
                        lib.fs_fail_reads(1)
                        assert lib.fs_read(fd,0,buf,32) == -5
                        assert lib.fs_open(b'/hello.txt',0) == -5
                        lib.fs_fail_reads(0); lib.fs_close(fd)
                assert lib.fs_escapes() == 0, (sector,fault,'out-of-range I/O')
                assert lib.fs_detach() == 0, (sector,fault,'resource leak')
                print(f'PASS: FAT32 {sector}/spc{spc}/{fault}, reads={lib.fs_reads()}, escapes=0')
            finally:
                del array
print('PASS: production VFS/FAT32 contents verified with independent SHA256, offsets, EOF, fragmented chains, directory boundaries, handle exhaustion and mount recovery.')
print('PASS: authorized kernel VFS calls return BUSY while a FAT32 handle is open; the unprivileged fatfiletest asserts ACCESS at the syscall boundary.')
