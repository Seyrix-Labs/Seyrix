"""Exact packaged candidate: disposable sparse regular-file virtual disks only; never physical I/O."""
import argparse, hashlib, json, pathlib, re, shutil, socket, subprocess, time, zlib
p=argparse.ArgumentParser()
for name in ('qemu','image','code','vars','out'): p.add_argument('--'+name,required=True)
p.add_argument('--verifier-image',required=True)
p.add_argument('--cases',default='success,entropy,no-image,no-reservation,no-approval,stale,wrong-image,baseline-change,gpt-change,serial,physical-serial,wwn,port,controller,capacity,model,duplicate,absent,overlap,corrupt,mismatch,signatures,write-error,flush-error')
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
def outside_hash(path):
    import os,struct
    h=hashlib.sha256();lo=468861000*512;hi=lo+4096
    with path.open('rb') as f:
        at=0
        while at<path.stat().st_size:
            try:start=os.lseek(f.fileno(),at,os.SEEK_DATA)
            except OSError as e:
                if e.errno==6:break
                raise
            end=os.lseek(f.fileno(),start,os.SEEK_HOLE)
            for first,last in ((start,min(end,lo)),(max(start,hi),end)):
                if last<=first:continue
                h.update(struct.pack('<QQ',first,last));f.seek(first);remaining=last-first
                while remaining:
                    data=f.read(min(remaining,1048576));h.update(data);remaining-=len(data)
            at=end
    return h.hexdigest()
def pattern():
    state=2166136261
    for b in b'PATRIOT-4K-20261013-PREP:v1': state=((state^b)*16777619)&0xffffffff
    data=bytearray()
    for _ in range(4096):
        state^=(state<<13)&0xffffffff;state^=state>>17;state^=(state<<5)&0xffffffff
        data.append(b'0123456789abcdef'[state&15])
    return bytes(data)
expected=None; image_hash=sha(image);writer=image;verifier=pathlib.Path(a.verifier_image).resolve();verifier_hash=sha(verifier)
results=[]
for case in a.cases.split(','):
    out=root/case;out.mkdir(parents=True,exist_ok=True)
    target=out/'patriot.raw';protected=out/'protected.raw'
    tool('qemu-img','create','-f','raw',target,468862128*512+(512 if case=='capacity' else 0))
    tool('qemu-img','create','-f','raw',protected,4194304)
    layout={'overlap':'Overlap','corrupt':'Corrupt','mismatch':'Mismatch','signatures':'Signatures','unknown':'Unknown','gpt-signature':'GptSignature','cross-signature':'CrossSignature'}.get(case,'Clear')
    if case not in ('absent','capacity'):
        subprocess.run([__import__('sys').executable,str(pathlib.Path(__file__).with_name('partition_preflight_fixture.py')),'--raw','--disk',str(target),'--layout',layout],check=True,capture_output=True)
    if case=='duplicate':
        duplicate=out/'duplicate.raw';tool('qemu-img','create','-f','raw',duplicate,468862128*512)
    windows=out/'windows.raw';shutil.copyfile(protected,windows);windows_hash=sha(windows)
    protected_hash=sha(protected);target_hash=sha(target);duplicate_hash=sha(duplicate) if case=='duplicate' else None
    def boot(label):
        serial=out/(label+'-serial.log');shutil.copyfile(a.vars,out/(label+'-vars.fd'))
        cmd=[a.qemu,'-machine','q35,i8042=off' if case=='usb' else 'q35','-accel','tcg','-cpu','qemu64' if case=='entropy' else 'max','-m','512M','-display','none','-monitor','none','-no-reboot','-no-shutdown','-qmp','stdio','-serial','file:'+str(serial),
             '-drive',f'if=pflash,format=raw,readonly=on,file={a.code}','-drive',f'if=pflash,format=raw,file={out/(label+"-vars.fd")}',
             '-device','pci-bridge,id=bridge1,chassis_nr=1,bus=pcie.0,addr=4','-device','pci-bridge,id=bridge2,chassis_nr=2,bus=bridge1,addr=1','-device','pci-testdev,bus=bridge2,addr=0,multifunction=on','-device','ich9-ahci,id=targetahci,bus=bridge2,addr=0.1',
             '-device','qemu-xhci,id=bootusb','-device','usb-kbd,bus=bootusb.0','-drive',f'if=none,id=boot,format=raw,readonly=on,file={image}','-device','usb-storage,drive=boot,bus=bootusb.0,bootindex=1',
             '-drive',f'if=none,id=toshiba,format=raw,file={protected}','-device','ide-hd,drive=toshiba,bus=targetahci.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED',
             '-drive',f'if=none,id=windows,format=raw,readonly=on,file={windows}','-device','nvme,drive=windows,serial=WINDOWS-PROTECTED']
        drive=f'if=none,id=target,format=raw,file={target}'
        if case in ('write-error','flush-error') and image==writer:
            event='write_aio' if case=='write-error' else 'flush_to_disk'
            drive=f'if=none,id=target,format=raw,file.driver=blkdebug,file.image.driver=file,file.image.filename={target},file.inject-error.0.event={event},file.inject-error.0.errno=5,file.inject-error.0.once=on,file.inject-error.0.immediately=on'
        bus='ide.4' if case=='controller' else 'targetahci.'+('3' if case=='port' else '4')
        model='TOSHIBA HDWD120' if case=='model' else 'Patriot Burst'
        serial_id='OTHER-SERIAL' if case=='serial' else '7FEF070A0C0800285881' if case=='physical-serial' else 'QEMU4K-ACTIVATION-01'
        cmd+=['-drive',drive,'-device',f'ide-hd,drive=target,bus={bus},model={model},serial={serial_id},wwn='+('0x500123456789abcd' if case=='wwn' else '0')]
        if case=='duplicate':cmd+=['-drive',f'if=none,id=duplicate,format=raw,file={duplicate}','-device','ide-hd,drive=duplicate,bus=targetahci.1,model=Patriot Burst,serial=QEMU4K-ACTIVATION-01,wwn=0']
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
            data=qmp('query-blockstats');seen=set()
            for item in data:
                dev=item.get('device');seen.add(dev)
                if dev in ('boot','toshiba','windows','duplicate') or (zero and dev=='target'):
                    assert item['stats']['wr_bytes']==0 and item['stats']['flush_operations']==0,item
                if dev in ('toshiba','windows','duplicate'):assert item['stats']['rd_bytes']==0,item
            assert {'boot','target','toshiba','windows'}<=seen
            return data
        return proc,log,sock,qmp,output,wait,type_text,stats
    proc=log=sock=None;image=writer;commit=None;success=case=='success'
    original_outside=outside_hash(target)
    rejected=case in ('entropy','serial','physical-serial','wwn','port','controller','capacity','model','duplicate','absent','overlap','corrupt','mismatch','signatures')
    def captured(text):
        return {key:re.findall(r'\b'+label+r' ([0-9a-f]+)',text)[-1] for key,label in (('boot','BOOT4K'),('identity','IDENTITY4K'),('gpt','GPT4K'),('baseline','BASELINE4K'))}
    def approval(fields):
        cmd=[__import__('sys').executable,str(pathlib.Path(__file__).parent.parent/'scripts/patriot_run_approval.py'),'--fixture','--image',str(writer),'--attest-exclusive-reservation','--approve-one-write']
        for key,value in fields.items():cmd+=['--'+key,value]
        return json.loads(subprocess.check_output(cmd,text=True))
    try:
        proc,log,sock,qmp,output,wait,type_text,stats=boot('write-boot')
        text=wait('ACCEPTANCE DISARMED; REVIEW READY' if rejected else 'IMAGE4K:')
        stats()
        if not rejected:
            fields=captured(text);grant=approval(fields)
            if case=='no-image':type_text('CANCEL\n')
            else:
                line=grant['imageAttestation']
                if case=='wrong-image':line='IMAGE4K '+('a' if image_hash[0]!='a' else 'b')+image_hash[1:]
                type_text(line+'\n');wait('RESERVE4K approval required')
                if case=='wrong-image':type_text(grant['exclusiveReservationAttestation']+'\n')
                elif case=='no-reservation':type_text('CANCEL\n')
                else:
                    type_text(grant['exclusiveReservationAttestation']+'\n');wait('WRITE4K approval required')
                    stats()
                    if case in ('baseline-change','gpt-change'):
                        # Host mutation of this disposable fixture, not guest/physical I/O.
                        with target.open('r+b') as f:
                            f.seek(468861000*512 if case=='baseline-change' else (468862128-1)*512+16)
                            old=f.read(1);f.seek(-1,1);f.write(bytes([old[0]^1]))
                        target_hash=sha(target);original_outside=outside_hash(target)
                    line=grant['oneWriteApproval']
                    if case=='no-approval':line='CANCEL'
                    if case=='stale':
                        old=dict(fields);old['boot']=('a' if fields['boot'][0]!='a' else 'b')+fields['boot'][1:];line=approval(old)['oneWriteApproval']
                    type_text(line+'\n')
            text=wait('ACCEPTANCE DISARMED; REVIEW READY')
            assert ('RUNBOUND WRITE/FLUSH/READBACK COMPLETE' in text)==success,text
            assert ('COMMIT4K ' in text)==success,text
            if success:
                commit=re.findall(r'\bCOMMIT4K ([0-9a-f]{416})',text)[-1]
                data=stats(False);t=next(i['stats'] for i in data if i.get('device')=='target')
                assert t['wr_bytes']==4096 and t['flush_operations']==1,t
            elif case in ('write-error','flush-error'):
                data=stats(False);assert 'RUNBOUND STOPPED' in text and text.count('write status:')==1,text
                if case=='write-error':assert 'write status: 7' in text and 'FLUSH CACHE EXT status:' not in text,text
                else:assert 'FLUSH CACHE EXT status: 7' in text,text
            else:stats()
        data=stats(case not in ('success','write-error','flush-error'))
        (out/'writer-blockstats.json').write_text(json.dumps(data,indent=2))
        qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
        assert sha(windows)==windows_hash and sha(protected)==protected_hash and sha(writer)==image_hash and sha(verifier)==verifier_hash
        assert outside_hash(target)==original_outside,'Data outside exact scratch changed'
        if case not in ('success','write-error','flush-error'):assert sha(target)==target_hash
        if case=='duplicate':assert sha(duplicate)==duplicate_hash
        if success:
            # Same disk, separate VM process: old volatile state and approvals gone.
            after_write=sha(target);image=verifier
            proc,log,sock,qmp,output,wait,type_text,stats=boot('verify-boot')
            wait('Enter COMMIT4K');type_text('COMMIT4K '+commit+'\n');wait('ATTEST4K ')
            type_text('ATTEST4K '+commit[-64:]+'\n');text=wait('AUTHORIZATION REPORT COMPLETE')
            assert 'RUNBOUND READ-ONLY PERSISTENCE MATCH' in text,text
            (out/'verifier-blockstats.json').write_text(json.dumps(stats(),indent=2))
            qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
            assert sha(target)==after_write and sha(protected)==protected_hash and sha(windows)==windows_hash
            (out/'virtual-success-commitment.txt').write_text('COMMIT4K '+commit+'\n')
            for negative in ('missing','corrupt','wrong-run','last-byte'):
                changed=commit
                if negative=='corrupt':changed=commit[:-1]+('0' if commit[-1]!='0' else '1')
                if negative=='wrong-run':
                    raw=bytearray.fromhex(commit);raw[0]^=1
                    token=hashlib.sha256(b'SEYRIX-4K-APPROVAL-v1:7D-20261014-4K-ACT1:patriot-4k-preparation:PATRIOT-4K-20261013-PREP-v1'+raw[:144]).digest()
                    different=b''.join(hashlib.sha256(b'SEYRIX-4K-PAYLOAD-v1:'+token+block.to_bytes(4,'little')).hexdigest().encode() for block in range(64))
                    raw[144:176]=hashlib.sha256(different).digest()
                    raw[176:208]=hashlib.sha256(b'SEYRIX-4K-SUCCESS-v1:7D-20261014-4K-ACT1:patriot-4k-preparation'+raw[:176]).digest();changed=raw.hex()
                if negative=='last-byte':
                    with target.open('r+b') as f:
                        f.seek(468861000*512+4095);last=f.read(1);f.seek(-1,1);f.write(bytes([last[0]^1]))
                negative_before=sha(target)
                proc,log,sock,qmp,output,wait,type_text,stats=boot('verify-negative-'+negative)
                wait('Enter COMMIT4K');type_text(('CANCEL' if negative=='missing' else 'COMMIT4K '+changed)+'\n')
                if negative!='missing':wait('ATTEST4K ');type_text('ATTEST4K '+changed[-64:]+'\n')
                text=wait('AUTHORIZATION REPORT COMPLETE')
                assert 'RUNBOUND VERIFIER REJECTED/INCONCLUSIVE' in text and 'RUNBOUND READ-ONLY PERSISTENCE MATCH' not in text,text
                (out/('verify-negative-'+negative+'-blockstats.json')).write_text(json.dumps(stats(),indent=2))
                qmp('quit');proc.wait(timeout=10);sock.close();sock=None;log.close()
                assert sha(target)==negative_before and sha(protected)==protected_hash and sha(windows)==windows_hash
                if negative=='last-byte':
                    with target.open('r+b') as f:f.seek(468861000*512+4095);f.write(last)
                assert sha(target)==after_write

        results.append({'case':case,'result':'PASS','fixtureSerial':'QEMU4K-ACTIVATION-01','physicalExecution':False,'writerImageSha256':image_hash,'verifierImageSha256':verifier_hash,'protectedIoUnchanged':True,'outsideScratchUnchanged':True,'hostMutationOfFixture':case in ('baseline-change','gpt-change')})
        (root/'results.json').write_text(json.dumps(results,indent=2));print('PASS: run-bound QEMU',case,flush=True)
    finally:
        if proc and proc.poll() is None:proc.kill();proc.wait()
        if sock:sock.close()
        if log and not log.closed:log.close()
print('PASS: isolated virtual activation/commitment tests; physical writes NOT RUN',flush=True)
