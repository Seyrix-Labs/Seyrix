"""Exact packaged candidate: disposable sparse regular-file virtual disks only; never physical I/O."""
import argparse, hashlib, json, pathlib, re, shutil, socket, subprocess, time, zlib
p=argparse.ArgumentParser()
for name in ('qemu','image','code','vars','out'): p.add_argument('--'+name,required=True)
p.add_argument('--mode',choices=('candidate','verifier'),required=True)
p.add_argument('--cases',default='clear,serial,wwn,port,controller,capacity,model,duplicate,absent,overlap,corrupt,mismatch,signatures,gpt-signature,cross-signature,unknown,pattern,last-mismatch,usb')
a=p.parse_args(); root=pathlib.Path(a.out).resolve();root.mkdir(parents=True,exist_ok=True)
qdir=pathlib.Path(a.qemu).parent; image=pathlib.Path(a.image).resolve()
assert image.is_file() and image.name=='seyrix-usb.img'
def sha(path):
    # Hash allocated data and holes through SEEK_DATA/SEEK_HOLE on huge fixtures.
    # Hash extent offsets too, so new writes or changed allocations are detected.
    if path.stat().st_size < 200000000: return hashlib.sha256(path.read_bytes()).hexdigest()
    import os, struct
    h=hashlib.sha256(); h.update(struct.pack('<Q',path.stat().st_size))
    with path.open('rb') as f:
        offset=0
        while offset<path.stat().st_size:
            try: start=os.lseek(f.fileno(),offset,os.SEEK_DATA)
            except OSError as e:
                if e.errno==6: break
                raise
            end=os.lseek(f.fileno(),start,os.SEEK_HOLE)
            h.update(struct.pack('<QQ',start,end));f.seek(start)
            remaining=end-start
            while remaining:
                data=f.read(min(remaining,1048576));h.update(data);remaining-=len(data)
            offset=end
    return h.hexdigest()
def tool(name,*args):
    assert name=='qemu-img' and args[:3]==('create','-f','raw')
    path=pathlib.Path(args[3]); assert path.parent.is_relative_to(root) and not path.exists()
    with path.open('xb') as f: f.truncate(int(args[4]))
def pattern():
    state=2166136261
    for b in b'PATRIOT-4K-20261013-PREP:v1': state=((state^b)*16777619)&0xffffffff
    data=bytearray()
    for _ in range(4096):
        state^=(state<<13)&0xffffffff;state^=state>>17;state^=(state<<5)&0xffffffff
        data.append(b'0123456789abcdef'[state&15])
    return bytes(data)
expected=pattern(); image_hash=sha(image)
results=[]
for case in a.cases.split(','):
    out=root/case;out.mkdir(parents=True,exist_ok=True)
    target=out/'patriot.raw';protected=out/'protected.raw'
    tool('qemu-img','create','-f','raw',target,468862128*512+(512 if case=='capacity' else 0))
    tool('qemu-img','create','-f','raw',protected,4194304)
    layout={'overlap':'Overlap','corrupt':'Corrupt','mismatch':'Mismatch','signatures':'Signatures','unknown':'Unknown','gpt-signature':'GptSignature','cross-signature':'CrossSignature'}.get(case,'Clear')
    if case not in ('absent','capacity'):
        subprocess.run([__import__('sys').executable,str(pathlib.Path(__file__).with_name('partition_preflight_fixture.py')),'--raw','--disk',str(target),'--layout',layout],check=True,capture_output=True)
    if case in ('pattern','last-mismatch'):
        with target.open('r+b') as f:
            f.seek(468861000*512); f.write(expected[:-1]+bytes([expected[-1]^1]) if case=='last-mismatch' else expected)
    if case=='duplicate':
        duplicate=out/'duplicate.raw';tool('qemu-img','create','-f','raw',duplicate,468862128*512)
    windows=out/'windows.raw';shutil.copyfile(protected,windows);windows_hash=sha(windows)
    protected_hash=sha(protected);target_hash=sha(target);duplicate_hash=sha(duplicate) if case=='duplicate' else None
    def boot(label):
        serial=out/(label+'-serial.log');shutil.copyfile(a.vars,out/(label+'-vars.fd'))
        cmd=[a.qemu,'-machine','q35,i8042=off' if case=='usb' else 'q35','-accel','tcg','-m','512M','-display','none','-monitor','none','-no-reboot','-no-shutdown','-qmp','stdio','-serial','file:'+str(serial),
             '-drive',f'if=pflash,format=raw,readonly=on,file={a.code}','-drive',f'if=pflash,format=raw,file={out/(label+"-vars.fd")}',
             '-device','pci-bridge,id=bridge1,chassis_nr=1,bus=pcie.0,addr=4','-device','pci-bridge,id=bridge2,chassis_nr=2,bus=bridge1,addr=1','-device','pci-testdev,bus=bridge2,addr=0,multifunction=on','-device','ich9-ahci,id=targetahci,bus=bridge2,addr=0.1',
             '-device','qemu-xhci,id=bootusb','-device','usb-kbd,bus=bootusb.0','-drive',f'if=none,id=boot,format=raw,readonly=on,file={image}','-device','usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
             '-drive',f'if=none,id=toshiba,format=raw,file={protected}','-device','ide-hd,drive=toshiba,bus=targetahci.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED',
             '-drive',f'if=none,id=windows,format=raw,readonly=on,file={windows}','-device','nvme,drive=windows,serial=WINDOWS-PROTECTED']
        drive=f'if=none,id=target,format=raw,file={target}'
        if case in ('write-error','flush-error'):
            event='write_aio' if case=='write-error' else 'flush_to_disk'
            drive=f'if=none,id=target,format=raw,file.driver=blkdebug,file.image.driver=file,file.image.filename={target},file.inject-error.0.event={event},file.inject-error.0.errno=5,file.inject-error.0.once=on,file.inject-error.0.immediately=on'
        bus='ide.4' if case=='controller' else 'targetahci.'+('3' if case=='port' else '4')
        model='TOSHIBA HDWD120' if case=='model' else 'Patriot Burst'
        serial_id='OTHER-SERIAL' if case=='serial' else '7FEF070A0C0800285881'
        cmd+=['-drive',drive,'-device',f'ide-hd,drive=target,bus={bus},model={model},serial={serial_id},wwn='+('0x500123456789abcd' if case=='wwn' else '0')]
        if case=='duplicate':cmd+=['-drive',f'if=none,id=duplicate,format=raw,file={duplicate}','-device','ide-hd,drive=duplicate,bus=targetahci.1,model=Patriot Burst,serial=7FEF070A0C0800285881,wwn=0']
        log=open(out/(label+'-qemu.log'),'w'); proc=subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=log,bufsize=0)
        class QmpStream:
            def write(self,data): proc.stdin.write(data)
            def flush(self): proc.stdin.flush()
            def readline(self):
                import select
                if not select.select([proc.stdout],[],[],15)[0]: raise AssertionError('QMP timeout')
                line=proc.stdout.readline()
                if not line: raise AssertionError((out/(label+'-qemu.log')).read_text())
                return line
            def close(self): proc.stdin.close();proc.stdout.close()
        stream=QmpStream();stream.readline();sock=stream
        def qmp(name,args=None):
            stream.write((json.dumps({'execute':name,'arguments':args or {}})+'\n').encode());stream.flush()
            while True:
                r=json.loads(stream.readline())
                if 'error' in r:raise AssertionError(r)
                if 'return' in r:return r['return']
        qmp('qmp_capabilities')
        def output():return serial.read_text(errors='replace') if serial.exists() else ''
        def wait(marker):
            deadline=time.monotonic()+60
            while time.monotonic()<deadline:
                text=output()
                if marker in text:return text
                assert proc.poll() is None and 'PANIC' not in text,text
                time.sleep(.1)
            raise AssertionError('Timeout '+marker+'\n'+output())
        def type_text(text):
            for ch in text:
                key='ret' if ch=='\n' else 'spc' if ch==' ' else 'minus' if ch=='-' else 'shift-'+ch.lower() if ch.isupper() else ch
                qmp('human-monitor-command',{'command-line':f'sendkey {key} 10'});time.sleep(.03)
        def stats(zero=True):
            data=qmp('query-blockstats')
            for item in data:
                if item.get('device') in ('boot','toshiba','windows','duplicate') or (zero and item.get('device')=='target'):
                    assert item['stats']['wr_bytes']==0 and item['stats']['flush_operations']==0,item
                if item.get('device') in ('toshiba','windows','duplicate'):assert item['stats']['rd_bytes']==0,item
            return data
        return proc,log,sock,qmp,output,wait,type_text,stats
    proc=log=sock=None
    try:
        proc,log,sock,qmp,output,wait,type_text,stats=boot('first')
        text=wait('ACCEPTANCE DISARMED; REVIEW READY' if a.mode=='candidate' else 'AUTHORIZATION REPORT COMPLETE')
        rejected=case in ('serial','wwn','port','controller','capacity','model','duplicate','absent','overlap','corrupt','mismatch','signatures','gpt-signature','cross-signature')
        if a.mode=='candidate':
            assert ('4 KiB CANDIDATE BLOCKED' in text)==(not rejected),text
            assert '\n> ' not in text and 'IMMEDIATE WRITE/FLUSH/READBACK PASS' not in text,text
        else:
            if case=='pattern': assert '4K READ-ONLY BYTE MATCH; PERSISTENCE INCONCLUSIVE' in text,text
            elif not rejected: assert '4K READ-ONLY BYTE MISMATCH' in text,text
            assert 'PERSISTENCE PASS' not in text and 'IMMEDIATE WRITE' not in text,text
        if a.mode=='verifier' and rejected: assert '4K VERIFIER REJECTED' in text,text
        type_text('OVERWRITE DISPOSABLE 7D-20261014-4K-PREP1 0000000000000000\n')
        data=stats()
        if case in ('serial','wwn','port','controller','capacity','model','duplicate'):
            t=next(item['stats'] for item in data if item.get('device')=='target'); assert t['rd_bytes']==0,t
        (out/'blockstats.json').write_text(json.dumps(data,indent=2))
        qmp('quit'); proc.wait(timeout=10); sock.close(); sock=None; log.close()
        assert sha(windows)==windows_hash and sha(protected)==protected_hash and sha(target)==target_hash and sha(image)==image_hash
        if case=='duplicate': assert sha(duplicate)==duplicate_hash
        if case=='pattern' and a.mode=='verifier':
            proc,log,sock,qmp,output,wait,type_text,stats=boot('fresh-boot')
            text=wait('AUTHORIZATION REPORT COMPLETE')
            assert '4K READ-ONLY BYTE MATCH; PERSISTENCE INCONCLUSIVE' in text,text
            (out/'fresh-boot-blockstats.json').write_text(json.dumps(stats(),indent=2))
            qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
            assert sha(target)==target_hash and sha(protected)==protected_hash
        results.append({'case':case,'mode':a.mode,'result':'PASS','zeroWriteFlush':True,'backingFixturesUnchanged':True,'targetExtentHash':target_hash,'imageSha256':image_hash})
        (root/'results.json').write_text(json.dumps(results,indent=2));print('PASS:',a.mode,case,flush=True)
    finally:
        if proc and proc.poll() is None:proc.kill();proc.wait()
        if sock:sock.close()
        if log and not log.closed:log.close()
print('PASS: virtual refusal/read-only verification only; physical writes NOT RUN',flush=True)
