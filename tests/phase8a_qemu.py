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
disk=out/'sxfs-disposable.img'; disk.write_bytes(bytes(38*512))
protected=[]
for kind in ('sata','nvme','usb','alternate'):
    path=out/(kind+'-protected.img')
    path.write_bytes(bytes(38*512 if kind in ('sata','alternate') else 16*1024*1024))
    protected.append(path)
def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
protected_hashes=[digest(path) for path in protected]

class Guest:
    def __init__(self,tag,image=disk,serial='SEYRIX-SXFS-8A',extra=True):
        self.serial=out/(tag+'-serial.log'); self.errors=out/(tag+'-qemu.log')
        if self.serial.exists(): self.serial.unlink()
        sock=socket.socket(); sock.bind(('127.0.0.1',0)); port=sock.getsockname()[1]; sock.close()
        cmd=[a.qemu,'-machine','q35','-accel','tcg','-m','256M','-smp','1',
             '-display','none','-monitor','none','-no-reboot','-serial','file:'+str(self.serial),
             '-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-cdrom',a.iso,'-boot','d']
        if image is not None:
            cmd+=['-drive',f'if=none,id=sx,format=raw,cache=writeback,file={image}',
                  '-device',f'virtio-blk-pci,disable-legacy=on,drive=sx,addr=0x6,serial={serial},logical_block_size=512,physical_block_size=512']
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
        end=time.monotonic()+60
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

if a.production:
    before=digest(disk); g=Guest('ordinary')
    try:
        g.command('fsformat virtio0','Filesystem result: -30')
        g.command('fsmount virtio0','Filesystem result: -30')
        g.command('create /forbidden','Filesystem result: -30')
        g.command('put /test/readme.txt forbidden','Filesystem result: -30')
        g.command('cat /test/readme.txt','Read-only native file I/O works.')
        g.shutdown()
    finally:g.close()
    assert digest(disk)==before and [digest(path) for path in protected]==protected_hashes
    (out/'results.json').write_text(json.dumps({'status':'PASS','test':'ordinary-kernel-denies-all-SXFS-writes','diskSha256':before},indent=2))
    print('PASS: ordinary kernel denies SXFS format/mount/create/write; all five virtual disk hashes unchanged')
    raise SystemExit(0)

results=[]
g=Guest('writer')
try:
    g.command('fsmount absent','Filesystem result: -2')
    for name in ('sata0','nvme0n1','usb0','virtio1'):
        g.command('fsformat '+name,'Filesystem result: -30')
    g.command('fsformat virtio0','Filesystem result: 0')
    assert 'SXFS grant: VirtIO GET_ID' in g.text()
    g.command('fsmount virtio0','Filesystem result: 0')
    g.command('mkdir /acceptance','Filesystem result: 0')
    g.command('create /acceptance/file','Filesystem result: 0')
    g.command('put /acceptance/file sxfs-persist-20261011','Filesystem result: 21')
    g.command('cat /acceptance/file','sxfs-persist-20261011')
    g.command('ls /acceptance','file')
    g.command('info /acceptance/file','file bytes: 21')
    g.command('/initramfs/bin/sxfstest','PASS: SXFS native syscalls')
    g.command('shutdown','Power refused: unmount SXFS cleanly')
    g.command('fssync','Filesystem result: 0')
    g.command('umount','Initramfs root restored.')
    g.shutdown()
    results.append({'test':'writer-format-vfs-file-directory-flush-unmount-shutdown','status':'PASS','pid':g.proc.pid})
finally:g.close()
writer_hash=digest(disk)
g=Guest('reader')
try:
    g.command('fsmount virtio0','Filesystem result: 0')
    g.command('cat /acceptance/file','sxfs-persist-20261011')
    g.command('ls /acceptance','file')
    g.command('info /acceptance/file','file bytes: 21')
    for _ in range(3):
        g.command('umount','Initramfs root restored.')
        g.command('fsmount virtio0','Filesystem result: 0')
    g.command('create /temporary','Filesystem result: 0')
    g.command('put /temporary test','Filesystem result: 4')
    g.command('truncate /temporary 2','Filesystem result: 0')
    g.command('info /temporary','file bytes: 2')
    g.command('truncate /temporary 513','Filesystem result: -28')
    g.command('rm /temporary','Filesystem result: 0')
    g.command('cat /temporary','Cannot open file.')
    g.command('umount','Initramfs root restored.')
    g.shutdown()
    results.append({'test':'separate-reader-persistence-remount-truncate-remove-shutdown','status':'PASS','pid':g.proc.pid})
finally:g.close()
assert results[0]['pid']!=results[1]['pid']
for scenario in ('missing','wrong-id','wrong-capacity','corrupt-header','corrupt-payload','interrupted-commit'):
    image=None if scenario=='missing' else out/(scenario+'.img')
    if image:
        blob=bytearray(disk.read_bytes())
        if scenario=='wrong-capacity':blob+=bytes(512)
        if scenario=='corrupt-header':blob[0]^=1
        if scenario=='corrupt-payload':blob[512]^=1
        if scenario=='interrupted-commit':blob[19*512:20*512]=bytes(512)
        image.write_bytes(blob); before=digest(image)
    g=Guest(scenario,image=image,serial='WRONG' if scenario=='wrong-id' else 'SEYRIX-SXFS-8A',extra=False)
    try:
        expected=-2 if scenario=='missing' else -5 if scenario.startswith('corrupt') or scenario=='interrupted-commit' else -30
        g.command('fsmount virtio0',f'Filesystem result: {expected}')
        g.shutdown()
        if image:assert digest(image)==before,(scenario,'unexpected image modification')
        results.append({'test':scenario,'status':'PASS','pid':g.proc.pid})
    finally:g.close()
assert [digest(path) for path in protected]==protected_hashes,'protected disk modified'
report={'status':'PASS','results':results,'writerSha256':writer_hash,'finalSha256':digest(disk),
        'protectedSha256':dict(zip([str(path) for path in protected],protected_hashes))}
(out/'results.json').write_text(json.dumps(report,indent=2))
print('PASS: kernel/VFS/syscalls/shell SXFS, distinct QEMU writer/reader shutdown, negative identity/geometry/corruption, protected SHA256 unchanged')
