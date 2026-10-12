"""Kill a live disposable QEMU process at a kernel-observed held commit stage."""
import argparse, hashlib, json, shutil, socket, subprocess, time
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument('--qemu',required=True); p.add_argument('--iso',required=True)
p.add_argument('--recover-iso'); p.add_argument('--seed',required=True)
p.add_argument('--out',required=True); p.add_argument('--stage',type=int,choices=range(4),required=True)
a=p.parse_args(); out=Path(a.out).resolve(); out.mkdir(parents=True,exist_ok=True)
disk=out/'live-disposable.img'; shutil.copyfile(a.seed,disk); protected=[]
def digest(path): return hashlib.sha256(path.read_bytes()).hexdigest()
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


if a.stage==0:
    g=Guest('baseline',extra=False)
    try:
        g.command('fsmount virtio0','Filesystem result: 0')
        g.command('create /live','Filesystem result: 0')
        g.command('put /live old-live','Filesystem result: 8')
        g.command('fssync','Filesystem result: 0')
        g.command('umount','Initramfs root restored.'); g.shutdown()
    finally: g.close()
    result={'status':'PASS','stage':0,'pid':g.proc.pid,'diskSha256':digest(disk)}
else:
    g=Guest('interrupted',extra=False); writer_pid=g.proc.pid
    try:
        g.command('fsmount virtio0','Filesystem result: 0')
        g.send('put /live new-live')
        text=g.wait(lambda text:'SXFS8C live interruption HOLD:' in text)
        assert 'SXFS8C live interruption stage:' in text
        # Kernel holds before the next write/flush, so process termination occurs
        # at the observed stage, without relying on host polling latency.
        g.proc.kill(); g.proc.wait(timeout=15)
        interrupted_hash=digest(disk)
    finally: g.close()
    assert a.recover_iso
    a.iso=a.recover_iso
    r=Guest('recovery',extra=False)
    try:
        r.command('fsmount virtio0','Filesystem result: 0')
        content=r.command('cat /live')
        assert 'old-live' in content or a.stage==3 and 'new-live' in content,content
        r.command('info /live','file bytes: 8')
        r.command('info /a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/large','file bytes: 67108864')
        r.command('umount','Initramfs root restored.'); r.shutdown()
    finally: r.close()
    assert digest(disk)==interrupted_hash,'recovery changed image'
    result={'status':'PASS','stage':a.stage,'writerPid':writer_pid,'readerPid':r.proc.pid,
            'observedHold':True,'content':content,'diskSha256':digest(disk),
            'interruption':'forced live QEMU process termination at held kernel commit milestone'}
(out/'results.json').write_text(json.dumps(result,indent=2))
print('PASS: live QEMU interruption stage',a.stage,flush=True)
