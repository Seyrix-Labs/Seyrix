"""Replace QEMU guest DSDT at acpi_init entry; no kernel/device IRQ mutation.
Only a loopback TCG GDB stub is used. Verify signatures, checksums, allocation
size and readback, then detach/resume. This supplies real firmware fixtures to
the production loader without adding any fixture branch to the kernel.
"""
import socket, struct, sys, time, json
from pathlib import Path

def symbols(path):
    data=Path(path).read_bytes()
    assert data[:6]==b'\x7fELF\x02\x01'
    off=struct.unpack_from('<Q',data,40)[0]; size,count=struct.unpack_from('<HH',data,58)
    sections=[struct.unpack_from('<IIQQQQIIQQ',data,off+i*size) for i in range(count)]
    result={}
    for s in sections:
        if s[1]!=2: continue
        strings=sections[s[6]]; names=data[strings[4]:strings[4]+strings[5]]
        for at in range(s[4],s[4]+s[5],s[9]):
            n,_,_,_,value,_=struct.unpack_from('<IBBHQQ',data,at)
            label=names[n:names.find(b'\0',n)].decode()
            if label in ('acpi_init','boot_rsdp'): result[label]=value
    assert len(result)==2
    return result

class Remote:
    def __init__(self,port):
        deadline=time.monotonic()+10
        while True:
            try: self.s=socket.create_connection(('127.0.0.1',port),timeout=1); break
            except OSError:
                if time.monotonic()>deadline: raise
                time.sleep(.1)
        self.s.settimeout(45)
    def one(self):
        b=self.s.recv(1)
        if not b: raise RuntimeError('GDB disconnected')
        return b
    def command(self,text):
        body=text.encode(); self.s.sendall(b'$'+body+b'#'+f'{sum(body)&255:02x}'.encode())
        while self.one()!=b'$': pass
        packet=bytearray()
        while True:
            b=self.one()
            if b==b'#': break
            packet+=b
        checksum=self.one()+self.one(); assert sum(packet)&255==int(checksum,16)
        self.s.sendall(b'+')
        decoded=bytearray(); i=0
        while i<len(packet):
            b=packet[i]; i+=1
            if b==125: decoded.append(packet[i]^32); i+=1
            elif b==42: decoded.extend(bytes([decoded[-1]])*(packet[i]-29)); i+=1
            else: decoded.append(b)
        return decoded.decode()
    def read(self,address,n):
        data=bytearray()
        for offset in range(0,n,512):
            count=min(512,n-offset); packet=self.command(f'm{address+offset:x},{count:x}')
            assert not packet.startswith('E'),packet
            part=bytes.fromhex(packet); assert len(part)==count; data+=part
        return bytes(data)
    def write(self,address,data):
        for offset in range(0,len(data),256):
            part=data[offset:offset+256]
            assert self.command(f'M{address+offset:x},{len(part):x}:'+part.hex())=='OK'

def inject(port,elf,fixture,evidence):
    sym=symbols(elf); r=Remote(port)
    assert r.command('?').startswith(('T','S'))
    bp=f'{sym["acpi_init"]:x},1'
    assert r.command('Z1,'+bp)=='OK'
    stop=r.command('c'); assert stop.startswith('T05'), stop
    rsdp=int.from_bytes(r.read(sym['boot_rsdp'],8),'little')
    assert r.command('Qqemu.PhyMemMode:1')=='OK'
    data=r.read(rsdp,36)
    assert data[:8]==b'RSD PTR ' and sum(data[:20])%256==0
    root=int.from_bytes(data[16:20],'little'); stride=4
    if data[15]>=2 and int.from_bytes(data[24:32],'little'):
        root=int.from_bytes(data[24:32],'little'); stride=8
    header=r.read(root,36); table=r.read(root,int.from_bytes(header[4:8],'little'))
    assert sum(table)%256==0 and table[:4] in (b'RSDT',b'XSDT')
    fadt=None
    for at in range(36,len(table),stride):
        address=int.from_bytes(table[at:at+stride],'little'); h=r.read(address,36)
        if h[:4]==b'FACP':
            assert fadt is None
            fadt=r.read(address,int.from_bytes(h[4:8],'little'))
    assert fadt and sum(fadt)%256==0
    dsdt=int.from_bytes(fadt[40:44],'little')
    if len(fadt)>=148 and int.from_bytes(fadt[140:148],'little'): dsdt=int.from_bytes(fadt[140:148],'little')
    h=r.read(dsdt,36); original_length=int.from_bytes(h[4:8],'little')
    assert h[:4]==b'DSDT' and original_length<=1024*1024
    original=r.read(dsdt,original_length); assert sum(original)%256==0
    replacement=Path(fixture).read_bytes()
    assert replacement[:4]==b'DSDT' and len(replacement)==int.from_bytes(replacement[4:8],'little') and sum(replacement)%256==0
    assert len(replacement)<=original_length, 'fixture exceeds firmware allocation'
    r.write(dsdt,replacement); assert r.read(dsdt,len(replacement))==replacement
    Path(evidence).write_text(json.dumps({'status':'injected and verified','rsdp':rsdp,'dsdt':dsdt,'originalLength':original_length,'fixtureLength':len(replacement),'fixture':str(fixture)},indent=2))
    assert r.command('Qqemu.PhyMemMode:0')=='OK'
    assert r.command('z1,'+bp)=='OK'
    assert r.command('D')=='OK'; r.s.close()
    print('Firmware fixture loaded and verified before production ACPI discovery.')
if __name__=='__main__': inject(int(sys.argv[1]),*sys.argv[2:])
