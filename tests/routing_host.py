"""Bounded AML fixtures generated as AML bytes, without requiring iasl.
The same encoding helpers write supplemental SSDTs for live QEMU tests.
"""
import ctypes as C
from pathlib import Path
import json
ROOT = Path(__file__).resolve().parents[1]

def integer(n):
    if n in (0, 1): return bytes([n])
    width = next(w for w in (1, 2, 4, 8) if n < 1 << (8*w))
    return bytes([{1:10,2:11,4:12,8:14}[width]]) + n.to_bytes(width, 'little')

def package_op(op, body):
    for extra in range(4):
        total = len(body) + 1 + extra
        if total < (64 if extra == 0 else 1 << (4+8*extra)):
            enc = bytes([total]) if extra == 0 else bytes([(extra << 6) | (total & 15)]) + (total >> 4).to_bytes(extra, 'little')
            return bytes(op) + enc + body
    raise ValueError('package exceeds bound')

def namepath(s):
    prefix = b''
    if s.startswith('\\'): prefix, s = b'\\', s[1:]
    while s.startswith('^'): prefix += b'^'; s = s[1:]
    parts = [p.ljust(4, '_').encode() for p in s.split('.') if p]
    assert all(len(p) == 4 for p in parts)
    return prefix + (b'\0' if not parts else b'' if len(parts)==1 else b'\x2e' if len(parts)==2 else b'\x2f'+bytes([len(parts)])) + b''.join(parts)

def name(s, v): return b'\x08' + namepath(s) + v
def string(s): return b'\x0d' + s.encode() + b'\0'
def package(values): return package_op([0x12], bytes([len(values)]) + b''.join(values))
def device(s, body): return package_op([0x5b,0x82], namepath(s)+body)
def scope(s, body): return package_op([0x10], namepath(s)+body)
def method(s, body, args=0): return package_op([0x14], namepath(s)+bytes([args])+body)
def buffer(data): return package_op([0x11], integer(len(data))+data)
def endtag(): return b'\x79\0'
def irq_resource(gsi, flags=9): return b'\x89\x06\0'+bytes([flags,1])+gsi.to_bytes(4,'little')+endtag()
def bus_resource(first=0,last=255):
    return b'\x88\x0d\0\x02\x0c\0' + b'\0\0' + first.to_bytes(2,'little')+last.to_bytes(2,'little')+b'\0\0'+(last-first+1).to_bytes(2,'little')+endtag()
def row(dev=3,pin=0,source=b'\0',gsi=23,fn=65535): return package([integer((dev<<16)|fn),integer(pin),source,integer(gsi)])
def root(body,seg=0,bus=0,last=255,hid='PNP0A08',s='PCI0'):
    return device(s,name('_HID',string(hid))+name('_SEG',integer(seg))+name('_BBN',integer(bus))+name('_CRS',buffer(bus_resource(bus,last)))+body)
def fixture(rows,links=b'',extra=b''):
    return scope('\\_SB',root(name('_PRT',package(rows)))+links)+extra

def write_table(path, aml, signature=b'SSDT'):
    import struct
    header=bytearray(struct.pack('<4sIBB6s8sI4sI',signature,36+len(aml),2,0,b'SEYRIX',b'INTXTEST',1,b'SXRT',1))
    data=header+aml; data[9]=(-sum(data)) & 255
    Path(path).write_bytes(data)

def run():
    dll=C.CDLL(str(ROOT/'build/routing_host.dll'))
    dll.routing_load.argtypes=[C.c_void_p,C.c_uint]
    dll.routing_resource.argtypes=[C.c_void_p,C.c_uint,C.c_uint]
    results=[]
    def load(label,aml,expected=True):
        data=C.create_string_buffer(aml); actual=bool(dll.routing_load(data,len(aml)))
        assert actual==expected,(label,actual,expected)
        if not expected: assert dll.routing_roots()==0, label+' published failed roots'
        results.append({'test':label,'status':'PASS'})
    def get(dev,pin,gsi,flags=7,fn=0):
        g=C.c_uint32(); f=C.c_uint()
        assert dll.routing_get(dev,fn,pin,C.byref(g),C.byref(f)) and g.value==gsi and f.value==flags,(dev,pin,g.value,f.value)
    load('direct GSI',fixture([row()])); get(3,0,23)
    load('Alias routing package',scope('\\_SB',root(name('RTBL',package([row()]))+b'\x06RTBL_PRT'))); get(3,0,23)
    load('empty string direct source',fixture([row(source=string(''))])); get(3,0,23)
    links=device('LNK0',name('_HID',integer(0x0f0cd041))+name('_CRS',buffer(irq_resource(19,13))))
    load('relative string link path',fixture([row(source=string('LNK0'),gsi=0)],links)); get(3,0,19)
    load('absolute padded string link path',fixture([row(source=string('\\_SB.LNK0'),gsi=0)],links)); get(3,0,19)
    load('assigned extended IRQ link',fixture([row(source=namepath('LNK0'),gsi=0)],links)); get(3,0,19)
    links=device('LNK0',name('_HID',string('PNP0C0F'))+name('RES0',buffer(b'\x23\x00\x08\x18'+endtag()))+method('_CRS',b'\xa4RES0'))
    io_descriptor=b'\x47\x01\xf8\x03\xf8\x03\x01\x08'
    indexed_link=device('LNK1',name('_HID',string('PNP0C0F'))+name('_CRS',buffer(io_descriptor+irq_resource(19,13))))
    load('link SourceIndex descriptor selection',fixture([row(source=namepath('LNK1'),gsi=1)],indexed_link)); get(3,0,19)
    load('bad link SourceIndex',fixture([row(source=namepath('LNK1'),gsi=0)],indexed_link),False)
    load('assigned small IRQ link and return method',fixture([row(source=namepath('LNK0'),gsi=0)],links)); get(3,0,11)
    prtp=name('PRTP',package([row(gsi=11)])); prta=name('PRTA',package([row(gsi=23)]))
    select=package_op([0xa0],b'\x93PICF\0\xa4PRTP')+package_op([0xa1],b'\xa4PRTA')
    aml=name('PICF',integer(0))+method('_PIC',b'\x70\x68PICF',1)+scope('\\_SB',root(prtp+prta+method('_PRT',select)))
    load('_PIC APIC mode and conditional _PRT',aml); get(3,0,23)
    load('nonzero segment/bus and multiple roots',scope('\\_SB',root(name('_PRT',package([row()])),7,64,95)+root(name('_PRT',package([row()])),9,96,127,s='PCIX')))
    assert dll.routing_roots()==2
    for pin in range(1,5):
        for dev in range(32):
            assert dll.routing_swizzle(pin,dev)==(pin-1+dev)%4+1
            actual=dll.routing_swizzle(dll.routing_swizzle(pin,dev),7)
            assert actual==(pin-1+dev+7)%4+1
    assert dll.routing_swizzle(0,0)==0 and dll.routing_swizzle(5,0)==0 and dll.routing_swizzle(1,32)==0
    results.append({'test':'one/multiple bridge rotation all pins/devices','status':'PASS'})
    # Exercise production topology traversal, nearest bridge _PRT and cache.
    root_rows=[row(dev=4,pin=i,gsi=20+i) for i in range(4)]
    for depth in (1,2):
        load(f'production topology {depth} bridges',fixture(root_rows))
        dll.routing_bridge(0,0,0,4,1)
        if depth==2: dll.routing_bridge(1,0,1,3,2)
        for pin in range(1,5):
            g=C.c_uint32()
            assert dll.routing_resolve(0,depth,5,0,pin,C.byref(g))
            assert g.value==20+(pin-1+5+(3 if depth==2 else 0))%4
            assert dll.routing_resolve(0,depth,5,0,pin,C.byref(g)), 'cache lookup'
    bridge_node=device('BRG0',name('_ADR',integer(4<<16))+name('_PRT',package([row(dev=5,pin=i,gsi=30+i) for i in range(4)])))
    load('nearest bridge routing table',scope('\\_SB',root(name('_PRT',package(root_rows))+bridge_node)))
    dll.routing_bridge(0,0,0,4,1)
    g=C.c_uint32(); assert dll.routing_resolve(0,1,5,0,1,C.byref(g)) and g.value==30
    load('ambiguous parent bridge rejected',fixture(root_rows)); dll.routing_bridge(0,0,0,4,1); dll.routing_bridge(1,0,0,6,1)
    assert not dll.routing_resolve(0,1,5,0,1,C.byref(g))
    load('missing bridge parent rejected',fixture(root_rows)); assert not dll.routing_resolve(0,2,5,0,1,C.byref(g))
    load('nonzero segment and root bus resolution',scope('\\_SB',root(name('_PRT',package([row()])),7,64,95)))
    assert dll.routing_resolve(7,64,3,0,1,C.byref(g)) and g.value==23
    assert not dll.routing_resolve(0,64,3,0,1,C.byref(g))
    all_rows=[row(dev=d,pin=p,gsi=16+p) for d in range(32) for p in range(4)]
    load('bounded route cache capacity',fixture(all_rows))
    for device_number in range(16):
        for fn in range(8): assert dll.routing_resolve(0,0,device_number,fn,1,C.byref(g))
    assert not dll.routing_resolve(0,0,16,0,1,C.byref(g)), 'cache exhaustion must fail'
    assert dll.routing_resolve(0,0,0,0,1,C.byref(g)), 'full cache retains existing route'
    huge=fixture([row()]); load('aggregate AML byte bound',huge+b'\xa3'*(131073-len(huge)),False)
    many=b''.join(name(f'N{i:03X}',integer(0)) for i in range(2048))
    load('namespace object bound',fixture([row()])+many,False)
    load('segment integer bound',scope('\\_SB',root(name('_PRT',package([row()])),65536)),False)
    load('malformed package length',b'\x10\x40',False)
    load('invalid _PRT row shape',fixture([package([integer(1)])]),False)
    load('bad link source',fixture([row(source=namepath('BAD0'),gsi=0)]),False)
    load('invalid GSI',fixture([row(gsi=0xffffffff)]),False)
    load('invalid pin',fixture([row(pin=4)]),False)
    load('invalid function',fixture([row(fn=8)]),False)
    load('invalid device',fixture([row(dev=32)]),False)
    load('namespace reference cycle',fixture([row()])+name('CYCA',namepath('CYCB'))+name('CYCB',namepath('CYCA'))+scope('\\_SB.PCI0',name('FAIL',integer(0))),False)
    # Static Name/Alias cycles are rejected even when unused.
    load('evaluated namespace cycle',scope('\\_SB',root(name('_PRT',namepath('CYCA'))))+name('CYCA',namepath('CYCB'))+name('CYCB',namepath('CYCA')),False)
    load('unsupported routing opcode',scope('\\_SB',root(method('_PRT',b'\xa4\x72\0\x01\0'))),False)
    load('conflicting duplicate routes',fixture([row(),row(gsi=22)]),False)
    load('wildcard/exact function overlap',fixture([row(),row(fn=1)]),False)
    load('missing _PRT',scope('\\_SB',root(b''))); assert not dll.routing_get(3,0,0,C.byref(C.c_uint32()),C.byref(C.c_uint()))
    load('unsafe _PIC hardware store',name('PICF',integer(0))+method('_PIC',b'\x70\x68PICF\x5b\x80',1)+fixture([row()]),False)
    # _SRS is never executed; a link lacking assigned _CRS is rejected.
    load('unsafe _SRS cannot repair missing _CRS',fixture([row(source=namepath('LNK0'),gsi=0)],device('LNK0',name('_HID',string('PNP0C0F'))+method('_SRS',b'\x70\x68BAD0',1))),False)
    for label,res in [('truncated descriptor',irq_resource(19)[:-3]),('conflicting IRQ resources',irq_resource(19)[:-2]+irq_resource(20)),('multi IRQ selection',b'\x89\x0a\0\x09\x02'+integer(19)[1:].ljust(4,b'\0')+integer(20)[1:].ljust(4,b'\0')+endtag()),('dependent resources',b'\x30'+irq_resource(19)),('missing end tag',irq_resource(19)[:-2]),('bad resource checksum',irq_resource(19)[:-1]+b'\x01'),('invalid extended IRQ GSI',irq_resource(0xffffffff))]:
        data=C.create_string_buffer(res); assert not dll.routing_resource(data,len(res),0),label
        results.append({'test':label,'status':'PASS'})
    (ROOT/'build/verification').mkdir(exist_ok=True)
    (ROOT/'build/verification/phase6b3-host.json').write_text(json.dumps(results,indent=2))
    print(f'PASS: {len(results)} bounded ACPI routing fixtures and exhaustive bridge pin rotations.')
if __name__=='__main__': run()
