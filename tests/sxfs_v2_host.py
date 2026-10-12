"""Bounded cached/durable fixture; no device handles or physical writes."""
import ctypes as c
import hashlib
import json
from pathlib import Path
import struct

root=Path(__file__).resolve().parents[1]
d=c.CDLL(str(root/'build/sxfs_v2_host.dll'))
d.sx2_disk.restype=c.POINTER(c.c_ubyte)
d.sx2_call.argtypes=[c.c_uint,c.c_uint,c.c_uint,c.c_char_p,c.c_void_p,c.c_size_t,c.c_size_t]
d.sx2_transferred.restype=c.c_size_t
disk=(c.c_ubyte*(16*1024*1024)).from_address(c.addressof(d.sx2_disk().contents))
FORMAT,MOUNT,CREATE,MKDIR,LOOKUP,READ,WRITE,TRUNCATE,REMOVE,SYNC,UNMOUNT=range(11)
checks=[]
def call(op,node=0,parent=0,name=None,data=None,offset=0,size=0,expect=0):
    buffer=c.create_string_buffer(data) if isinstance(data,bytes) else data
    result=d.sx2_call(op,node,parent,name.encode() if name is not None else None,buffer,offset,size)
    assert result==expect,(op,node,result,expect)
    return d.sx2_node()
def read(node,size,offset=0):
    b=c.create_string_buffer(size); call(READ,node,data=b,offset=offset,size=size)
    return b.raw[:d.sx2_transferred()]
def restart(): d.sx2_restart()
def fresh(): disk[:]=bytes(len(disk)); restart(); call(FORMAT); call(MOUNT)
def record(name): checks.append({'test':name,'status':'PASS'}); print('PASS:',name,flush=True)
def fnv(data):
    h=2166136261
    for b in data: h=((h^b)*16777619)&0xffffffff
    return h
def seal(blob,bank):
    at=bank*449*512; payload=blob[at+512:at+449*512]
    struct.pack_into('<I',blob,at+12,fnv(payload)); struct.pack_into('<I',blob,at+24,0)
    struct.pack_into('<I',blob,at+24,fnv(blob[at:at+512]))

fresh(); d.sx2_fault(0,0); assert d.sx2_denied()==-2 and not d.sx2_events()
parent=0
for name in ('a','b','c','d'): parent=call(MKDIR,parent=parent,name=name)
node=call(CREATE,parent=parent,name='large')
pattern=bytes((i*37+i//512)%256 for i in range(1048576))
call(WRITE,node,data=pattern,size=len(pattern)); assert read(node,len(pattern))==pattern
call(WRITE,node,data=b'cross-sector',offset=507,size=12)
expected=pattern[:507]+b'cross-sector'+pattern[519:]
assert read(node,len(pattern))==expected
call(TRUNCATE,node,size=777); call(TRUNCATE,node,size=2000)
assert read(node,3000)==expected[:777]+bytes(1223)
call(WRITE,node,data=b'append',offset=2000,size=6)
call(WRITE,node,data=b'z',offset=3000,size=1)
assert read(node,4000)==expected[:777]+bytes(1223)+b'append'+bytes(994)+b'z'
for _ in range(3): call(UNMOUNT); restart(); call(MOUNT); assert read(node,4000)[-1:]==b'z'
call(READ,node,data=c.create_string_buffer(1),offset=2**64-1,size=1); assert not d.sx2_transferred()
call(WRITE,node,data=b'x',offset=2**64-1,size=1,expect=-5)
call(TRUNCATE,node,size=1048577,expect=-5)
for bad in ('','..','bad/name','x'*32): call(CREATE,name=bad,expect=-1)
call(REMOVE,parent,expect=-8)
record('1 MiB exact bytes, cross-sector writes, four levels, append, zero extension, truncate, remount and bounds')
for i in range(506): call(CREATE,name=f'n{i:03d}')
call(CREATE,name='full',expect=-5)
call(REMOVE,node); reused=call(CREATE,parent=parent,name='reused'); assert reused==node
record('511 non-root objects, exhaustion and inode reclamation')

fresh(); node=call(CREATE,name='file'); call(WRITE,node,data=b'old-state',size=9)
baseline=bytes(disk)
call(WRITE,node,data=b'new-state'*150,offset=0,size=1350)
events=d.sx2_events() # Set below relative to a clean event counter.
disk[:]=baseline; restart(); call(MOUNT); d.sx2_fault(0,0)
call(WRITE,node,data=b'new-state'*150,size=1350); events=d.sx2_events()
for event in range(1,events+1):
    for kind in (1,2,3):
        disk[:]=baseline; restart(); call(MOUNT); d.sx2_fault(event,kind)
        call(WRITE,node,data=b'new-state'*150,size=1350,expect=-3)
        assert d.sx2_events()==event
        call(SYNC,expect=-3); call(WRITE,node,data=b'retry',size=5,expect=-3)
        assert d.sx2_events()==event
        restart(); call(MOUNT); assert read(node,2000) in (b'old-state',b'new-state'*150)
record(f'{events*3} write/flush/partial failure cuts recover exactly old/new without retries')
disk[:]=baseline; restart(); call(MOUNT); mount_reads=d.sx2_reads()
for event in range(1,mount_reads+1):
    disk[:]=baseline; restart(); d.sx2_fail_read(event); call(MOUNT,expect=-3)
    assert d.sx2_reads()==event; call(MOUNT,expect=-3); assert d.sx2_reads()==event
for op in (SYNC,UNMOUNT):
    disk[:]=baseline; restart(); call(MOUNT); d.sx2_fault(1,2)
    call(op,expect=-3); call(op,expect=-3); assert d.sx2_events()==1
record(f'{mount_reads} independent mount-read failures and sync/unmount failures poison without retry')

# Both banks are independently corrupted and rechecksummed where applicable.
disk[:]=baseline; restart(); call(MOUNT); call(WRITE,node,data=b'latest',size=6)
valid=bytes(disk)
def corrupt(mutator,sealed=True,result=-4):
    blob=bytearray(valid)
    for bank in range(2):
        at=bank*449*512; mutator(blob,at,bank)
        if sealed: seal(blob,bank)
    disk[:]=blob; before=bytes(disk); restart(); call(MOUNT,expect=result); assert bytes(disk)==before
corrupt(lambda b,a,k: b.__setitem__(a,0),False)
corrupt(lambda b,a,k: struct.pack_into('<I',b,a+8,1))
corrupt(lambda b,a,k: struct.pack_into('<Q',b,a+16,9 if not k else 4))
corrupt(lambda b,a,k: struct.pack_into('<H',b,a+512+64+40,32768))
corrupt(lambda b,a,k: struct.pack_into('<H',b,a+512+64+42,99))
corrupt(lambda b,a,k: struct.pack_into('<H',b,a+512+32768+32000*2,65535))
corrupt(lambda b,a,k: struct.pack_into('<H',b,a+512+64+2,1))
def duplicate(b,a,k):
    e=a+512+64; other=e+64; b[other:other+64]=b[e:e+64]; b[other+4:other+36]=b'alias'+bytes(27)
corrupt(duplicate)
def cycle(b,a,k):
    e=a+512+64; first=struct.unpack_from('<H',b,e+40)[0]
    struct.pack_into('<H',b,a+512+32768+first*2,first)
corrupt(cycle)
corrupt(lambda b,a,k: struct.pack_into('<I',b,a+36,1))
record('corrupt headers/version/generation/geometry, out-of-range links, ownership aliases, orphans and cycles rejected')
blob=bytearray(valid)
generations=[struct.unpack_from('<Q',blob,k*449*512+16)[0] for k in range(2)]
newest=generations.index(max(generations)); blob[newest*449*512:(newest*449+1)*512]=bytes(512)
disk[:]=blob; restart(); call(MOUNT); assert read(node,100)==b'old-state'
record('incomplete latest transaction falls back to previous committed bank')
blob=bytearray(valid); newest=generations.index(max(generations))
first=struct.unpack_from('<H',blob,newest*449*512+512+64+40)[0]; blob[first*512]^=1
disk[:]=blob; restart(); call(MOUNT); assert read(node,100)==b'old-state'
record('newest data checksum failure falls back to previous committed bank')
blob=bytearray(valid)
for bank in range(2):
    at=bank*449*512
    struct.pack_into('<Q',blob,at+16,2**64-1 if not bank else 2**64-2); seal(blob,bank)
disk[:]=blob; restart(); call(MOUNT); d.sx2_fault(0,0)
call(WRITE,node,data=b'x',size=1,expect=-5); assert not d.sx2_events()
record('generation exhaustion rejects before write/flush')

fresh(); nodes=[]
for i in range(16): nodes.append(call(CREATE,name=f'fill{i}'))
for node in nodes[:15]: call(TRUNCATE,node,size=1048576)
call(TRUNCATE,nodes[15],size=1048576,expect=-5)
call(REMOVE,nodes[0]); call(TRUNCATE,nodes[15],size=1048576)
call(TRUNCATE,nodes[1],size=0); new=call(CREATE,name='reclaim'); call(TRUNCATE,new,size=1048576)
restart(); call(MOUNT); assert read(new,1048576)==bytes(1048576)
record('16 MiB allocation exhaustion, delete/truncate reclamation and zero-filled reused sectors')
out=root/'build/verification/phase8b'; out.mkdir(parents=True,exist_ok=True)
(out/'host-results.json').write_text(json.dumps({'status':'PASS','checks':checks,'fixtureSha256':hashlib.sha256(bytes(disk)).hexdigest()},indent=2))
