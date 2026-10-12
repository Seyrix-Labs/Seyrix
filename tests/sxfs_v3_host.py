"""SXFS v3 disposable cached/durable host fixture; no device handles."""
import ctypes as c
import json, struct, hashlib, time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
d=c.CDLL(str(root/'build/sxfs_v3_host.dll'))
d.sx3_disk.restype=c.POINTER(c.c_ubyte)
d.sx3_call.argtypes=[c.c_uint,c.c_uint,c.c_uint,c.c_char_p,c.c_void_p,c.c_size_t,c.c_size_t]
d.sx3_transferred.restype=c.c_size_t
d.sx3_memory.restype=c.c_size_t
d.sx3_generation.argtypes=[c.c_uint64]
N=256*1024*1024
disk=(c.c_ubyte*N).from_address(c.addressof(d.sx3_disk().contents))
FORMAT,MOUNT,CREATE,MKDIR,LOOKUP,READ,WRITE,TRUNCATE,REMOVE,SYNC,UNMOUNT=range(11)
results=[]; measurements=[]
def call(op,node=0,parent=0,name=None,data=None,offset=0,size=0,expect=0):
    buf=c.create_string_buffer(data) if isinstance(data,bytes) else data
    r=d.sx3_call(op,node,parent,name.encode() if name is not None else None,buf,offset,size)
    assert r==expect,(op,node,offset,size,r,expect)
    return d.sx3_node()
def read(node,size,offset=0):
    b=c.create_string_buffer(size); call(READ,node,data=b,offset=offset,size=size); return b.raw[:d.sx3_transferred()]
def fresh():
    d.sx3_fresh(); call(FORMAT); call(MOUNT)
def restart(): d.sx3_restart(); call(MOUNT)
def record(name): results.append({'test':name,'status':'PASS'}); print('PASS:',name,flush=True)
def counts(label):
    item={'operation':label,'metadata_sectors':d.sx3_metadata(),'data_sectors':d.sx3_data(),'flushes':d.sx3_flushes()}
    assert item['metadata_sectors']<=32,item
    measurements.append(item)
def fnv(p):
    h=2166136261
    for b in p: h=((h^b)*16777619)&0xffffffff
    return h
def u32(at): return int.from_bytes(bytes(disk[at:at+4]),'little')
def set32(at,n): disk[at:at+4]=n.to_bytes(4,'little')
def header_sum(bank):
    at=bank*512; set32(at+12,0); set32(at+12,fnv(disk[at:at+512]))
def new_bank(): return 0 if int.from_bytes(bytes(disk[16:24]),'little')>int.from_bytes(bytes(disk[528:536]),'little') else 1
fresh(); f=call(CREATE,name='large')
d.sx3_counts(); small=call(CREATE,name='measurement'); counts('empty-file create'); call(REMOVE,small)
start=time.monotonic(); sha=hashlib.sha256()
for i in range(16384):
    data=bytes(((j*17+(i>>8)+(i&255)*31)&255) for j in range(4096))
    sha.update(data); d.sx3_counts(); call(WRITE,f,data=data,offset=i*4096,size=4096)
    if i in (0,7,449,16383): counts('4096-byte append at '+str(i*4096)); d.sx3_counts()
expected_hash=sha.hexdigest(); restart(); sha=hashlib.sha256()
for i in range(16384):
    data=read(f,4096,i*4096); expected=bytes(((j*17+(i>>8)+(i&255)*31)&255) for j in range(4096))
    assert data==expected,(i,len(data)); sha.update(data)
assert sha.hexdigest()==expected_hash and read(f,1,64*1024*1024)==b''
large_seconds=time.monotonic()-start
record('exact 64 MiB deterministic file bytes and SHA256 after remount')
parent=0
for i in range(16): parent=call(MKDIR,parent=parent,name='d'+str(i))
child=call(CREATE,parent=parent,name='leaf'); call(WRITE,child,data=b'deep',size=4)
for i in range(4096): call(CREATE,name='n'+str(i))
restart(); assert read(child,4)==b'deep'
for i in range(4096): call(LOOKUP,name='n'+str(i))
record('4096 additional objects, sixteen nested directories and persisted lookup')
sparse=call(CREATE,name='sparse'); call(TRUNCATE,sparse,size=64*1024*1024)
assert read(sparse,4096,32*1024*1024)==bytes(4096)
d.sx3_counts(); call(WRITE,sparse,data=b'xyz',offset=60*512-1,size=3); counts('cross-leaf sparse write')
assert read(sparse,7,60*512-3)==b'\0\0xyz\0\0'
call(TRUNCATE,sparse,size=60*512); call(TRUNCATE,sparse,size=64*1024*1024)
assert read(sparse,7,60*512-3)==b'\0\0x\0\0\0\0'
d.sx3_counts(); call(WRITE,sparse,data=b'uvw',offset=3600*512-1,size=3); counts('cross-middle-map write')
assert read(sparse,7,3600*512-3)==b'\0\0uvw\0\0'
call(TRUNCATE,sparse,size=0); call(TRUNCATE,sparse,size=64*1024*1024)
assert read(sparse,4096,0)==bytes(4096)
call(WRITE,sparse,data=b'edge',offset=64*1024*1024-4,size=4); restart(); assert read(sparse,4,64*1024*1024-4)==b'edge'
for off,size in ((2**64-1,1),(64*1024*1024,1),(0,4097)):
    d.sx3_counts(); call(WRITE,sparse,offset=off,size=size,expect=-5); assert d.sx3_events()==0
call(TRUNCATE,sparse,size=2**64-1,expect=-5)
call(CREATE,name='../bad',expect=-1); call(WRITE,sparse,size=1,expect=-1)
record('cross-map I/O, sparse extension, shrink/extend zeroing, EOF and invalid requests')
call(REMOVE,f); call(REMOVE,sparse); call(CREATE,name='reused')
restart(); record('delete and subsequent allocation/remount')
# Fault each actual write or flush event, before/after/partial completion.
def old_file():
    fresh(); n=call(CREATE,name='fault'); call(WRITE,n,data=b'A'*1537,size=1537); return n
n=old_file(); d.sx3_counts(); call(WRITE,n,data=b'B'*1537,size=1537); events=d.sx3_events(); assert events>0
for event in range(1,events+1):
    for kind in range(3):
        n=old_file(); d.sx3_fault(event,kind); call(WRITE,n,data=b'B'*1537,size=1537,expect=-3)
        before=d.sx3_events(); call(WRITE,n,data=b'C',size=1,expect=-3); call(SYNC,expect=-3); call(UNMOUNT,expect=-3); assert d.sx3_events()==before
        restart(); assert read(n,1537) in (b'A'*1537,b'B'*1537),(event,kind)
record(str(events*3)+' before/after/partial write/flush cuts recover exact old/new; poisoned exclusion')
for event in range(1,12):
    n=old_file(); d.sx3_restart(); d.sx3_read_fault(event); call(MOUNT,expect=-3)
    before=d.sx3_events(); call(FORMAT,expect=-3); assert d.sx3_events()==before
record('eleven independent mount-read failures poison without mutation retry')
for op in (SYNC,UNMOUNT):
    n=old_file(); d.sx3_fault(1,0); call(op,expect=-3); call(op,expect=-3)
record('sync and unmount flush failure poison the session')
n=old_file(); call(WRITE,n,data=b'B'*1537,size=1537); bank=new_bank(); disk[bank*512]^=1; restart(); assert read(n,1537)==b'A'*1537
record('damaged newest commit falls back to previous exact committed bytes')
def data_sector(bank):
    at=bank*512+48
    for level in (2,1,0): at=u32(at)*512+32
    inode=u32(at+8)*512
    at=inode+48
    for level in (2,1,0): at=u32(at)*512+32
    return u32(at)
n=old_file(); call(WRITE,n,data=b'B'*1537,size=1537); disk[data_sector(new_bank())*512]^=0x80
restart(); assert read(n,1537)==b'A'*1537
record('newest private data corruption recovers older snapshot')
n=old_file(); call(WRITE,n,data=b'Z',offset=1536,size=1); disk[data_sector(new_bank())*512]^=0x80
before=hashlib.sha256(bytes(disk)).hexdigest(); d.sx3_restart(); call(MOUNT,expect=-4)
assert hashlib.sha256(bytes(disk)).hexdigest()==before and not d.sx3_events()
record('shared data corruption invalidates both snapshots without repair or writes')
n=old_file()
for bank,generation in ((0,7),(1,4)):
    disk[bank*512+16:bank*512+24]=generation.to_bytes(8,'little'); header_sum(bank)
d.sx3_restart(); call(MOUNT,expect=-4)
record('valid but nonconsecutive commit generations rejected')
d.sx3_fresh(); call(FORMAT); format_events=d.sx3_events()
for event in range(1,format_events+1):
    for kind in range(3):
        d.sx3_fresh(); d.sx3_fault(event,kind); call(FORMAT,expect=-3)
        before=d.sx3_events(); call(FORMAT,expect=-3); assert d.sx3_events()==before
        d.sx3_restart(); status=d.sx3_call(MOUNT,0,0,None,None,0,0); assert status in (0,-4),status
        if status==0: call(LOOKUP,name='uncommitted',expect=-6)
record(str(format_events*3)+' interrupted-format cuts recover valid empty volume or reject')
for field,value in ((8,2),(24,32768),(28,4096),(32,512),(36,61),(56,4),(60,1)):
    n=old_file()
    for bank in range(2): set32(bank*512+field,value); header_sum(bank)
    d.sx3_restart(); call(MOUNT,expect=-4)
record('independently checksummed version, geometry, fanout, depth and reserved-byte corruption rejected')
for mode in ('duplicate-inode','bad-map-pointer','bad-map-owner','duplicate-data'):
    n=old_file()
    for bank in range(2):
        chain=[]; parent_at=bank*512+48
        for level in (2,1,0):
            sector=u32(parent_at); chain.append((sector,parent_at)); parent_at=sector*512+32 # inode keys 0,1 use first leaf
        if mode=='duplicate-inode':
            leaf=chain[-1][0]*512; disk[leaf+48:leaf+56]=disk[leaf+40:leaf+48]
        elif mode=='bad-map-pointer': set32(chain[-1][0]*512+40,524288)
        elif mode=='bad-map-owner': set32(chain[-1][0]*512+12,999)
        else:
            inode_sector=u32(chain[-1][0]*512+40); inode_at=inode_sector*512
            path=[]; at=inode_at+48
            for level in (2,1,0):
                sector=u32(at); path.append((sector,at)); at=sector*512+32
            leaf=path[-1][0]*512; disk[leaf+40:leaf+48]=disk[leaf+32:leaf+40]
            for sector,at in reversed(path): set32(at+4,fnv(disk[sector*512:sector*512+512]))
            set32(chain[-1][0]*512+44,fnv(disk[inode_at:inode_at+512]))
        for sector,at in reversed(chain): set32(at+4,fnv(disk[sector*512:sector*512+512]))
        header_sum(bank)
    d.sx3_restart(); call(MOUNT,expect=-4)
record('duplicate inode/data ownership, invalid pointer and wrong map owner rejected')
for mode in ('bad-parent','parent-cycle','duplicate-name','bad-name','inode-reserved','nonzero-eof'):
    n=old_file(); other=call(CREATE,name='other'); call(TRUNCATE,n,size=1537)
    for bank in range(2):
        chain=[]; at=bank*512+48
        for level in (2,1,0):
            sector=u32(at); chain.append((sector,at)); at=sector*512+32
        leaf=chain[-1][0]*512; inode_ref=leaf+32+8*n; inode=u32(inode_ref)*512
        if mode=='bad-parent': set32(inode+4,8192)
        elif mode=='parent-cycle': set32(inode,2); set32(inode+4,n); disk[inode+40:inode+56]=bytes(16)
        elif mode=='duplicate-name':
            # Both retained snapshots contain the named first file; compare
            # with root's name is invalid independently if older lacks other.
            target=u32(leaf+32+other*8)
            if target: disk[target*512+8:target*512+40]=disk[inode+8:inode+40]; set32(leaf+36+other*8,fnv(disk[target*512:target*512+512]))
            else: disk[inode+8:inode+40]=bytes(32)
        elif mode=='bad-name': disk[inode+8]=ord('/')
        elif mode=='inode-reserved': disk[inode+511]=1
        else:
            # Write beyond EOF with matching data and ancestor checksums.
            path=[]; ptr=inode+48
            for level in (2,1,0):
                sector=u32(ptr); path.append((sector,ptr)); ptr=sector*512+32
            ptr+=3*8; sector=u32(ptr); disk[sector*512+1]=1; set32(ptr+4,fnv(disk[sector*512:sector*512+512]))
            for sector,ptr in reversed(path): set32(ptr+4,fnv(disk[sector*512:sector*512+512]))
        set32(inode_ref+4,fnv(disk[inode:inode+512]))
        for sector,ptr in reversed(chain): set32(ptr+4,fnv(disk[sector*512:sector*512+512]))
        header_sum(bank)
    d.sx3_restart(); call(MOUNT,expect=-4)
record('checksummed invalid parent/cycle/name/duplicate/reserved/EOF-tail structures rejected')
for magic in (b'SXFS8A01',b'SXFS8B02'):
    n=old_file()
    for bank in range(2): disk[bank*512:bank*512+8]=magic; header_sum(bank)
    d.sx3_restart(); call(MOUNT,expect=-4); assert not d.sx3_events()
record('v1/v2 format magic rejected without migration, formatting or writes')
n=old_file(); d.sx3_generation(2**64-1); d.sx3_counts(); call(WRITE,n,data=b'x',size=1,expect=-5); assert not d.sx3_events()
record('generation exhaustion fails before any callback')
# Full-volume allocation and recovery; maintenance/reclamation checks.
fresh(); files=[]; block=bytes((j*13)&255 for j in range(4096)); full=False
for index in range(4):
    n=call(CREATE,name='full'+str(index)); files.append(n)
    for offset in range(0,64*1024*1024,4096):
        d.sx3_counts(); r=d.sx3_call(WRITE,n,0,None,c.create_string_buffer(block),offset,4096)
        if r==-5:
            assert not d.sx3_events(); full=True; break
        assert r==0,r
    if full: break
assert full and len(files)==4
d.sx3_restart(); start=time.monotonic(); call(MOUNT)
recovery_seconds=time.monotonic()-start; recovery_reads=d.sx3_reads()
assert recovery_reads<=1048576,recovery_reads
assert read(files[0],4096,64*1024*1024-4096)==block
call(REMOVE,files[0]); call(REMOVE,files[1]); reclaimed=call(CREATE,name='reclaimed'); call(WRITE,reclaimed,data=block,size=4096)
restart(); assert read(reclaimed,4096)==block
record('256 MiB full-volume ENOSPC, recovery, deletion and reclaimed-sector reuse')
out=root/'build/verification/phase8c'; out.mkdir(parents=True,exist_ok=True)
(out/'host-results.json').write_text(json.dumps({'checks':results,'measurements':measurements,'volume_memory_bytes':d.sx3_memory(),'large_file_sha256':expected_hash,'large_file_seconds':large_seconds,'fault_cuts':events*3,'format_cuts':format_events*3,'full_recovery_seconds':recovery_seconds,'full_recovery_reads':recovery_reads},indent=2))
print('Memory bytes:',d.sx3_memory(),'measurements:',measurements,flush=True)


