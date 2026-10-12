import json, re, socket, subprocess, sys, time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
qemu, ram, name=sys.argv[1],int(sys.argv[2]),sys.argv[3]
out=root/'build/verification'/name;out.mkdir(parents=True,exist_ok=True)
serial=out/f'ram-{ram}-serial.log';serial.unlink(missing_ok=True)
listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
args=[qemu,'-machine','q35,i8042=off','-accel','tcg','-m',str(ram),'-smp','1','-cdrom',str(root/'build/seyrix.iso'),'-boot','d','-display','none','-serial',f'file:{serial}','-no-reboot','-no-shutdown','-device','qemu-xhci,id=xhci','-device','usb-kbd,id=keys,bus=xhci.0,port=1','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
log=open(out/f'ram-{ram}-stderr.log','w');proc=subprocess.Popen(args,stdout=log,stderr=log)
result={'status':'RUNNING','ramMiB':ram,'command':args,'physicalDisksAttached':False}
def text(): return serial.read_text(errors='replace') if serial.exists() else ''
def wait(marker,count=1):
    deadline=time.monotonic()+120
    while time.monotonic()<deadline:
        s=text()
        assert not re.search(r'PANIC|Unhandled kernel exception|Phase8G assertion failed|Child status: 99',s),s[-3000:]
        if s.count(marker)>=count: return
        assert proc.poll() is None,('QEMU stopped',proc.returncode)
        time.sleep(.1)
    raise AssertionError(f'timeout {marker} count={count}\n{text()[-3000:]}')
try:
    deadline=time.monotonic()+20
    while True:
        try: sock=socket.create_connection(('127.0.0.1',port),timeout=5);break
        except OSError: assert time.monotonic()<deadline;time.sleep(.1)
    stream=sock.makefile('rwb',buffering=0);stream.readline()
    def cmd(execute,arguments=None):
        message={'execute':execute}
        if arguments is not None:message['arguments']=arguments
        stream.write(json.dumps(message).encode()+b'\n')
        while True:
            r=json.loads(stream.readline())
            if 'event' in r:continue
            assert 'error' not in r,r
            return r.get('return')
    cmd('qmp_capabilities')
    def type_line(line):
        for c in line+'\n':
            cmd('human-monitor-command',{'command-line':'sendkey '+{' ':'spc','\n':'ret','/':'slash'}.get(c,c)+' 30'});time.sleep(.06)
    wait('$ ');wait('HID boot keyboard configured')
    prompts=text().count('$ ')
    type_line('ipcclient');wait('Phase8G ordinary spawn and foreign handle denied');prompts+=1;wait('$ ',prompts)
    for session in range(3):
        type_line('ipcserver')
        wait('Phase8G Ring3 security, usercopy, failed spawn rollback and handle limits PASS',session+1)
        wait('Phase8G Ring3 blocking send/receive, close and peer fault PASS',session+1)
        wait('Phase8G Ring3 2560 full-duplex round trips and 20 cleanup cycles PASS',session+1)
        prompts+=1;wait('$ ',prompts)
    type_line('ipcserver fault');wait('Phase8G orphan blocked receiver disconnected');wait('Child status: 134');prompts+=1;wait('$ ',prompts)
    # Ordinary shell remains usable after parent fault and orphan teardown.
    type_line('ipcclient');wait('Phase8G ordinary spawn and foreign handle denied',5);prompts+=1;wait('$ ',prompts)
    type_line('exit');wait('Phase5C interactive session recovered.')
    counts={}
    for prefix,labels in [('Phase5C',['PMM baseline','PMM final','open handles final','shell status','process slots final','thread slots final','processes created','processes terminated','processes reaped','completed waits','user faults','invariant failures']),('Phase8G',['endpoints final','handles final','messages final','waiters final','sends','receives','send blocks','receive blocks','endpoint static bytes'])]:
        for label in labels:
            match=re.search(prefix+' '+label+r': 0x([0-9a-f]+)',text());assert match,(prefix,label)
            counts[label]=int(match[1],16)
    assert counts['PMM baseline']==counts['PMM final'],counts
    for label in ['open handles final','shell status','process slots final','invariant failures','endpoints final','handles final','messages final','waiters final']:assert counts[label]==0,counts
    assert counts['processes created']==counts['processes terminated']==counts['processes reaped'],counts
    assert counts['processes created']==146 and counts['completed waits']==84,counts
    assert counts['user faults']==4,counts
    assert counts['send blocks']>=6 and counts['receive blocks']>=7,counts
    assert counts['sends']==15480 and counts['receives']==15456,counts
    assert counts['endpoint static bytes']<=80*1024,counts
    assert counts['thread slots final']==4,counts
    (out/f'ram-{ram}-registers.log').write_text(cmd('human-monitor-command',{'command-line':'info registers'}))
    result['counts']=counts;result['status']='PASS'
    print(f'PASS: Phase8G native Ring3 IPC/security/blocking/fault/orphan/60-cycle recovery at {ram} MiB')
except BaseException as e:
    result['status']='FAIL';result['error']=str(e);raise
finally:
    proc.terminate()
    try:proc.wait(timeout=10)
    except subprocess.TimeoutExpired:proc.kill();proc.wait()
    result['qemuHostExit']=proc.returncode
    (out/f'ram-{ram}-result.json').write_text(json.dumps(result,indent=2));log.close()
