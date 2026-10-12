"""Disposable files only. Preserve every image, serial log and QEMU stderr."""
import argparse
import hashlib
import json
from pathlib import Path
import socket
import subprocess
import time

p=argparse.ArgumentParser()
p.add_argument('--qemu',required=True); p.add_argument('--iso',required=True)
p.add_argument('--out',required=True); p.add_argument('--production',action='store_true')
a=p.parse_args(); out=Path(a.out).resolve(); out.mkdir(parents=True,exist_ok=True)
disk=out/'sxfs-disposable.img'; disk.write_bytes(bytes(524288*512))
protected=[]
for kind in ('sata','nvme','usb','alternate'):
    path=out/(kind+'-protected.img')
    path.write_bytes(bytes(524288*512 if kind in ('sata','alternate') else 16*1024*1024))
    protected.append(path)
def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
protected_hashes=[digest(path) for path in protected]

class Guest:
    def __init__(self,tag,image=disk,serial='SEYRIX-SXFS-8C',extra=True,address='0x6',sector=512):
        self.serial=out/(tag+'-serial.log'); self.errors=out/(tag+'-qemu.log')
        if self.serial.exists(): self.serial.unlink()
        sock=socket.socket(); sock.bind(('127.0.0.1',0)); port=sock.getsockname()[1]; sock.close()
        cmd=[a.qemu,'-machine','q35','-accel','tcg','-m','256M','-smp','1',
             '-display','none','-monitor','none','-no-reboot','-serial','file:'+str(self.serial),
             '-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-cdrom',a.iso,'-boot','d']
        if image is not None:
            cmd+=['-drive',f'if=none,id=sx,format=raw,cache=writeback,file={image}',
                  '-device',f'virtio-blk-pci,disable-legacy=on,drive=sx,addr={address},serial={serial},logical_block_size={sector},physical_block_size={sector}']
        if extra:
            cmd+=['-drive',f'if=none,id=sd,format=raw,file={protected[0]}','-device','ide-hd,drive=sd,bus=ide.1',
                  '-drive',f'if=none,id=nd,format=raw,file={protected[1]}','-device','nvme,drive=nd,serial=PROTECTED',
                  '-device','qemu-xhci,id=xhci','-drive',f'if=none,id=ud,format=raw,file={protected[2]}',
                  '-device','usb-storage,drive=ud,bus=xhci.0,port=2',
                  '-drive',f'if=none,id=alt,format=raw,file={protected[3]}','-device','virtio-blk-pci,disable-legacy=on,drive=alt,addr=0x7,serial=OTHER']
        (out/(tag+'-command.json')).write_text(json.dumps(cmd,indent=2))
        self.error_file=self.errors.open('wb'); self.proc=subprocess.Popen(cmd,stderr=self.error_file)
        self.sock=None
        end=time.monotonic()+60
        while time.monotonic()<end:
            try: self.sock=socket.create_connection(('127.0.0.1',port),.2); break
            except OSError:
                if self.proc.poll() is not None: raise AssertionError(self.errors.read_text())
                time.sleep(.1)
        assert self.sock is not None,'QMP unavailable'
        self.sock.settimeout(3); self.stream=self.sock.makefile('rwb',buffering=0)
        json.loads(self.stream.readline()); self.qmp('qmp_capabilities')
        self.wait(lambda text:'$ ' in text)
    def text(self): return self.serial.read_text(errors='replace') if self.serial.exists() else ''
    def wait(self,predicate):
        end=time.monotonic()+3600
        while time.monotonic()<end:
            text=self.text()
            assert 'PANIC' not in text and 'Unhandled kernel exception' not in text,text
            if predicate(text): return text
            assert self.proc.poll() is None,(self.errors.read_text(),text)
            time.sleep(.05)
        raise AssertionError(('timeout',self.text()))
    def qmp(self,command,arguments=None):
        message={'execute':command}
        if arguments is not None: message['arguments']=arguments
        self.stream.write((json.dumps(message)+'\n').encode())
        while True:
            reply=json.loads(self.stream.readline())
            if 'return' in reply: return reply['return']
            assert 'error' not in reply,reply
    def send(self,line):
        mapping={' ':'spc','/':'slash','.':'dot','-':'minus','\n':'ret'}
        for char in line+'\n':
            self.qmp('send-key',{'keys':[{'type':'qcode','data':mapping.get(char,char)}],'hold-time':10})
            time.sleep(.025)
    def command(self,line,expect=None):
        before=self.text(); prompts=before.count('$ '); self.send(line)
        text=self.wait(lambda text:text.count('$ ')>prompts)
        result=text[len(before):]
        if expect is not None: assert expect in result,(line,expect,result)
        return result
    def shutdown(self):
        self.send('shutdown'); self.proc.wait(timeout=30)
        assert self.proc.returncode==0,self.errors.read_text()
        assert 'Power: storage synchronized; quiescing devices.' in self.text(),self.text()
    def close(self):
        if self.proc.poll() is None:
            try: self.qmp('quit')
            except (OSError,ValueError): self.proc.kill()
            self.proc.wait(timeout=10)
        self.stream.close(); self.sock.close(); self.error_file.close()

results=[]
if a.production:
    g=Guest('ordinary'); before=digest(disk)
    try:
        for line in ('fsformat virtio0','fsmount virtio0','create /forbidden','put /test/readme.txt forbidden'):
            g.command(line,'Filesystem result: -30')
        g.command('cat /test/readme.txt','Read-only native file I/O works.'); g.shutdown()
    finally: g.close()
    assert digest(disk)==before and [digest(p) for p in protected]==protected_hashes
    results.append({'test':'ordinary-kernel-write-protection','status':'PASS'})
else:
    for role in ('writer','reader'):
        g=Guest(role)
        try:
            if role=='writer':
                for name in ('sata0','nvme0n1','usb0','virtio1'):
                    g.command('fsformat '+name,'Filesystem result: -30')
                g.command('fsformat virtio0','Filesystem result: 0')
            g.command('fsmount virtio0','Filesystem result: 0')
            if role=='writer':
                g.command('create /shell','Filesystem result: 0')
                g.command('truncate /shell 1537','Filesystem result: 0')
                g.command('info /shell','file bytes: 1537')
                h=14695981039346656037
                for _ in range(1537): h=(h*1099511628211)&0xffffffffffffffff
                g.command('checksum /shell',f'FNV1a64 {h:016x} bytes 1537')
                g.command('truncate /shell 7','Filesystem result: 0')
                g.command('put /shell shell','Filesystem result: 5')
                g.command('cat /shell','shell')
                g.command('rm /shell','Filesystem result: 0')
            result=g.command('/initramfs/bin/sxfstest','PASS: SXFS8C '+role)
            assert '67108864 exact bytes, 4096 objects, depth 16, checksum ' in result
            checksum=result.split('checksum ')[-1].splitlines()[0].strip()
            g.command('shutdown','Power refused: unmount SXFS cleanly')
            g.command('umount','Initramfs root restored.'); g.shutdown()
            results.append({'test':role,'status':'PASS','pid':g.proc.pid,'checksum':checksum,'diskSha256':digest(disk)})
        finally: g.close()
    assert results[0]['pid']!=results[1]['pid'] and results[0]['checksum']==results[1]['checksum']
    assert results[0]['diskSha256']==results[1]['diskSha256'],'reader unexpectedly modified filesystem'
    for scenario in ('missing','wrong-id','old-id','old-8b-id','wrong-slot','wrong-sector','wrong-capacity','v1','both-corrupt','interrupted-latest','corrupt-latest-metadata'):
        image=None if scenario=='missing' else out/(scenario+'.img')
        if image:
            blob=bytearray(disk.read_bytes())
            if scenario=='wrong-capacity': blob+=bytes(512)
            if scenario=='v1': blob[:8]=b'SXFS8A01'; blob[512:512+8]=b'SXFS8A01'
            if scenario=='both-corrupt': blob[0]^=1; blob[512]^=1
            if scenario in ('interrupted-latest','corrupt-latest-metadata'):
                generations=[int.from_bytes(blob[k*512+16:k*512+24],'little') for k in range(2)]
                newest=generations.index(max(generations)); at=newest*512
                if scenario=='interrupted-latest': blob[at:at+512]=bytes(512)
                else:
                    # Last writer transaction deleted /temporary. Corrupt metadata
                    # checksum in this bank; the prior bank remains independently valid.
                    metadata=int.from_bytes(blob[at+48:at+52],'little'); blob[metadata*512]^=1
            image.write_bytes(blob); before=digest(image)
        serial='WRONG' if scenario=='wrong-id' else 'SEYRIX-SXFS-8A' if scenario=='old-id' else 'SEYRIX-SXFS-8B' if scenario=='old-8b-id' else 'SEYRIX-SXFS-8C'
        g=Guest(scenario,image=image,serial=serial,extra=False,address='0x7' if scenario=='wrong-slot' else '0x6',sector=4096 if scenario=='wrong-sector' else 512)
        try:
            recovered=scenario in ('interrupted-latest','corrupt-latest-metadata')
            expected=0 if recovered else -2 if scenario=='missing' else -30 if scenario in ('wrong-id','old-id','old-8b-id','wrong-slot','wrong-sector','wrong-capacity') else -5
            g.command('fsmount virtio0',f'Filesystem result: {expected}')
            if recovered:
                g.command('info /a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/large','file bytes: 67108864')
                g.command('/initramfs/bin/sxfstest','PASS: SXFS8C reader')
                g.command('umount','Initramfs root restored.')
            g.shutdown()
            if image: assert digest(image)==before,(scenario,'unexpected image change')
            results.append({'test':scenario,'status':'PASS','pid':g.proc.pid,'diskSha256':before if image else None})
        finally: g.close()
assert [digest(p) for p in protected]==protected_hashes,'protected virtual disk modified'
(out/'results.json').write_text(json.dumps({'status':'PASS','results':results,'finalSha256':digest(disk),
    'isoSha256':digest(Path(a.iso)),'protectedSha256':dict(zip(map(str,protected),protected_hashes))},indent=2))
print('PASS: SXFS8C kernel/native/VFS distinct-process persistence, recovery, identity/geometry and protected disk hashes')

