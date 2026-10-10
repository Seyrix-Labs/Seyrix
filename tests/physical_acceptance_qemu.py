"""Exact packaged candidate: disposable qcow2 disks only; never physical I/O."""
import argparse, hashlib, json, pathlib, re, shutil, socket, subprocess, time, zlib
p=argparse.ArgumentParser()
for name in ('qemu','image','code','vars','out'): p.add_argument('--'+name,required=True)
p.add_argument('--cases',default='accepted,usb,no-confirm,enter,cancel,invalid,stale,final-cancel,serial,wwn,port,controller,capacity,model,duplicate,absent,overlap,corrupt,mismatch,signatures,gpt-signature,cross-signature,unknown,write-error,flush-error')
a=p.parse_args(); root=pathlib.Path(a.out).resolve();root.mkdir(parents=True,exist_ok=True)
qdir=pathlib.Path(a.qemu).parent; image=pathlib.Path(a.image).resolve()
assert image.is_file() and image.name=='seyrix-phase7d-acceptance-uefi.img'
def tool(name,*args): return subprocess.run([str(qdir/(name+'.exe')),*map(str,args)],check=True,capture_output=True)
def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()
def pattern():
    state=2166136261
    for b in b'7D-20261010-A1:sata-persist-01': state=((state^b)*16777619)&0xffffffff
    data=bytearray()
    for _ in range(16384):
        state^=(state<<13)&0xffffffff;state^=state>>17;state^=(state<<5)&0xffffffff
        data.append(b'0123456789abcdef'[state&15])
    return bytes(data)
expected=pattern(); image_hash=sha(image)
results=[]
for case in a.cases.split(','):
    out=root/case;out.mkdir(parents=True,exist_ok=True)
    target=out/'patriot.qcow2';protected=out/'protected.qcow2'
    tool('qemu-img','create','-f','qcow2',target,468862128*512+(512 if case=='capacity' else 0))
    tool('qemu-img','create','-f','qcow2',protected,4194304)
    layout={'overlap':'Overlap','corrupt':'Corrupt','mismatch':'Mismatch','signatures':'Signatures','unknown':'Unknown','gpt-signature':'GptSignature','cross-signature':'CrossSignature'}.get(case,'Clear')
    if case!='absent':
        subprocess.run([__import__('sys').executable,str(pathlib.Path(__file__).with_name('partition_preflight_fixture.py')),'--qemu-io',str(qdir/'qemu-io.exe'),'--disk',str(target),'--layout',layout],check=True,capture_output=True)
    if case=='duplicate':
        duplicate=out/'duplicate.qcow2';tool('qemu-img','create','-f','qcow2',duplicate,468862128*512)
    protected_hash=sha(protected);target_hash=sha(target);duplicate_hash=sha(duplicate) if case=='duplicate' else None
    def boot(label):
        serial=out/(label+'-serial.log');shutil.copyfile(a.vars,out/(label+'-vars.fd'))
        listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
        cmd=[a.qemu,'-machine','q35,i8042=off' if case=='usb' else 'q35','-accel','tcg','-m','512M','-display','none','-monitor','none','-no-reboot','-no-shutdown','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-serial','file:'+str(serial),
             '-drive',f'if=pflash,format=raw,readonly=on,file={a.code}','-drive',f'if=pflash,format=raw,file={out/(label+"-vars.fd")}',
             '-device','pci-bridge,id=bridge1,chassis_nr=1,bus=pcie.0,addr=4','-device','pci-bridge,id=bridge2,chassis_nr=2,bus=bridge1,addr=1','-device','pci-testdev,bus=bridge2,addr=0,multifunction=on','-device','ich9-ahci,id=targetahci,bus=bridge2,addr=0.1',
             '-device','qemu-xhci,id=bootusb','-device','usb-kbd,bus=bootusb.0','-drive',f'if=none,id=boot,format=raw,readonly=on,file={image}','-device','usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
             '-drive',f'if=none,id=toshiba,format=qcow2,file={protected}','-device','ide-hd,drive=toshiba,bus=targetahci.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED',
             '-drive',f'if=none,id=windows,format=qcow2,readonly=on,file={protected}','-device','nvme,drive=windows,serial=WINDOWS-PROTECTED']
        drive=f'if=none,id=target,format=qcow2,file={target}'
        if case in ('write-error','flush-error'):
            event='write_aio' if case=='write-error' else 'flush_to_disk'
            drive=f'if=none,id=target,format=qcow2,file.driver=blkdebug,file.image.driver=file,file.image.filename={target},file.inject-error.0.event={event},file.inject-error.0.errno=5,file.inject-error.0.once=on,file.inject-error.0.immediately=on'
        bus='ide.4' if case=='controller' else 'targetahci.'+('3' if case=='port' else '4')
        model='TOSHIBA HDWD120' if case=='model' else 'Patriot Burst'
        serial_id='OTHER-SERIAL' if case=='serial' else '7FEF070A0C0800285881'
        cmd+=['-drive',drive,'-device',f'ide-hd,drive=target,bus={bus},model={model},serial={serial_id},wwn='+('0x500123456789abcd' if case=='wwn' else '0')]
        if case=='duplicate':cmd+=['-drive',f'if=none,id=duplicate,format=qcow2,file={duplicate}','-device','ide-hd,drive=duplicate,bus=targetahci.1,model=Patriot Burst,serial=7FEF070A0C0800285881,wwn=0']
        log=open(out/(label+'-qemu.log'),'w'); proc=subprocess.Popen(cmd,stdout=log,stderr=log)
        for _ in range(100):
            try:sock=socket.create_connection(('127.0.0.1',port),timeout=2);sock.settimeout(8);break
            except OSError:
                if proc.poll() is not None: raise AssertionError((out/(label+'-qemu.log')).read_text())
                time.sleep(.1)
        stream=sock.makefile('rwb');stream.readline()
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
        if case=='stale':type_text('OVERWRITE DISPOSABLE 7D-20261010-A1 0000000000000000\n')
        rejected=case in ('serial','wwn','port','controller','capacity','model','duplicate','absent','overlap','corrupt','mismatch','signatures','gpt-signature','cross-signature')
        text=wait('ACCEPTANCE DISARMED; REVIEW READY' if rejected else '\n> ')
        stats()
        if not rejected:
            assert 'READ-ONLY PATTERN NOT PRESENT' in text
            assert f'expected full CRC32: {zlib.crc32(expected)}' in text
            first=re.findall(r'\n(PREPARE DISPOSABLE [^\r\n]+)\n> ',text)[-1]
            if case=='no-confirm':time.sleep(.3)
            elif case in ('enter','cancel','invalid','stale'):
                type_text({'enter':'\n','cancel':'CANCEL\n','invalid':'WRONG\n','stale':'OVERWRITE DISPOSABLE 7D-20261010-A1 0000000000000000\n'}[case]);wait('ACCEPTANCE DISARMED; REVIEW READY')
            else:
                type_text(first+'\n');text=wait('\nOVERWRITE DISPOSABLE ')
                stats()
                final=re.findall(r'\n(OVERWRITE DISPOSABLE [^\r\n]+)\n> ',text)[-1]
                type_text(('CANCEL' if case=='final-cancel' else final)+'\n')
                text=wait('ACCEPTANCE DISARMED; REVIEW READY')
                success=case in ('accepted','usb','unknown')
                assert ('IMMEDIATE WRITE/FLUSH/READBACK PASS' in text)==success,text
                data=stats(not success and case=='final-cancel')
                if success:
                    t=next(x['stats'] for x in data if x.get('device')=='target')
                    assert t['wr_bytes']==47*512 and t['flush_operations']==6,t
                if case in ('write-error','flush-error'):
                    assert 'ACCEPTANCE STOPPED' in text
                    assert text.count('write status:')==1,text
                    assert ('write status: 7' in text) if case=='write-error' else ('FLUSH CACHE EXT status: 7' in text),text
        data=stats(case not in ('accepted','usb','unknown','write-error','flush-error'))
        qmp('screendump',{'filename':str(out/'final.ppm')})
        (out/'blockstats.json').write_text(json.dumps(data,indent=2))
        qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
        assert sha(protected)==protected_hash and sha(image)==image_hash
        if case=='duplicate':assert sha(duplicate)==duplicate_hash
        if case not in ('accepted','usb','unknown','write-error','flush-error'):assert sha(target)==target_hash
        if case in ('accepted','usb','unknown'):
            # Separate QEMU process = separate boot, volatile state lost.
            proc,log,sock,qmp,output,wait,type_text,stats=boot('reboot')
            text=wait('\n> ');assert 'READ-ONLY PATTERN MATCH;' in text,text
            data=stats();(out/'reboot-blockstats.json').write_text(json.dumps(data,indent=2))
            qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
            assert sha(protected)==protected_hash and sha(image)==image_hash
        results.append({'case':case,'result':'PASS','protectedSha256':protected_hash,'targetBeforeSha256':target_hash,'targetAfterSha256':sha(target),'imageSha256':image_hash})
        (root/'results.json').write_text(json.dumps(results,indent=2));print('PASS:',case,flush=True)
    finally:
        if proc and proc.poll() is None:proc.kill();proc.wait()
        if sock:sock.close()
        if log and not log.closed:log.close()
print('PASS: exact packaged candidate; physical writes NOT RUN',flush=True)
