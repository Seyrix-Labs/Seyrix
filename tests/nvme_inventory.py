"""Exercise the ordinary shell's cached storage inventory using a raw UEFI image."""
import hashlib, json, socket, subprocess, sys, time
from pathlib import Path
from storage_image import image as fixture
qemu,firmware,variables,boot,folder,controllers,sector=sys.argv[1:]
folder=Path(folder).resolve(); folder.mkdir(parents=True,exist_ok=True)
controllers,sector=int(controllers),int(sector)
disk=folder/'nvme-gpt.img'; fixture(disk,sector)
before=hashlib.sha256(disk.read_bytes()).hexdigest()
with socket.socket() as reserve:
    reserve.bind(('127.0.0.1',0)); port=reserve.getsockname()[1]
serial=folder/'serial.log'
args=[qemu,'-machine','q35','-accel','tcg','-m','128M','-smp','1','-display','none','-serial',f'file:{serial}', '-monitor','none','-no-reboot','-no-shutdown',
      '-drive',f'if=pflash,format=raw,readonly=on,file={firmware}', '-drive',f'if=pflash,format=raw,file={variables}',
      '-drive',f'if=none,id=bootdisk,format=raw,snapshot=on,file={boot}', '-device','qemu-xhci,id=xhci',
      '-device','usb-storage,bus=xhci.0,drive=bootdisk,removable=on,bootindex=1','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
namespaces=0
for c in range(controllers):
    args+=['-device',f'nvme,id=nvme{c},serial=SEYRIX000{c}']
    for ns in ([1,3] if c==0 else [1]):
        tag=f'disk{c}n{ns}'; namespaces+=1
        args+=['-drive',f'if=none,id={tag},format=raw,readonly=on,file={disk}', '-device',f'nvme-ns,drive={tag},bus=nvme{c},nsid={ns},logical_block_size={sector},physical_block_size={sector}']
(folder/'command.json').write_text(json.dumps(args,indent=2))
with (folder/'qemu.log').open('w') as log:
    proc=subprocess.Popen(args,stdout=log,stderr=log,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    try:
        deadline=time.monotonic()+60
        while True:
            try: sock=socket.create_connection(('127.0.0.1',port),timeout=2); break
            except OSError:
                if proc.poll() is not None or time.monotonic()>deadline: raise RuntimeError('QEMU start timeout')
                time.sleep(.1)
        with sock:
            sock.settimeout(5); stream=sock.makefile('rwb',buffering=0); json.loads(stream.readline())
            def request(name,arguments=None):
                message={'execute':name}
                if arguments: message['arguments']=arguments
                stream.write((json.dumps(message)+'\n').encode())
                while True:
                    reply=json.loads(stream.readline())
                    if 'error' in reply: raise RuntimeError(reply)
                    if 'return' in reply: return reply['return']
            request('qmp_capabilities')
            def text(): return serial.read_text(errors='replace') if serial.exists() else ''
            def wait_for(check):
                limit=time.monotonic()+60
                while time.monotonic()<limit:
                    output=text()
                    if 'PANIC' in output or 'Unhandled kernel exception' in output: raise RuntimeError(output)
                    if check(output): return output
                    time.sleep(.1)
                raise RuntimeError(text())
            wait_for(lambda s:'$ ' in s)
            def command(cmd):
                for ch in cmd+'\n':
                    key='ret' if ch=='\n' else 'spc' if ch==' ' else ch
                    request('human-monitor-command',{'command-line':f'sendkey {key} 5'})
                    time.sleep(.03)
            summary=f'Namespaces: {namespaces}; block devices: {namespaces}; GPT partitions: {2*namespaces}'
            command('storage')
            output=wait_for(lambda s:summary in s)
            assert f'Controllers discovered: {controllers} / limit 2; ready: {controllers}' in output
            assert 'NVMe enabled: yes' in output
            for c in range(controllers):
                for ns in ([1,3] if c==0 else [1]):
                    assert f'Namespace {ns}: nvme{c}n{ns}' in output
                    assert f'Block device nvme{c}n{ns}: 8192 sectors x {sector} bytes' in output
                    assert f'GPT partition nvme{c}n{ns}p1:' in output and f'GPT partition nvme{c}n{ns}p2:' in output
            # A second inventory must not submit another Identify/GPT read.
            identify_before=output.count('NVMe namespace:')
            command('storage'); output=wait_for(lambda s:s.count(summary)==2)
            assert output.count('NVMe namespace:')==identify_before
            def fnv(data):
                value=14695981039346656037
                for byte in data: value=((value^byte)*1099511628211)&0xffffffffffffffff
                return f'0x{value:016x}'
            payload=disk.read_bytes()
            command('storage readtest')
            if controllers:
                output=wait_for(lambda s:'READ TEST PASS' in s)
                for attempt,count in ((1,1),(2,1),(3,2)):
                    expected=f'Read {attempt}: device=nvme0n1 LBA=0 blocks={count} bytes={count*sector} completion=BLOCK_OK FNV1a64={fnv(payload[:count*sector])}'
                    assert expected in output, expected
                assert 'Repeated LBA 0 bytes: IDENTICAL' in output
                command('storage readtest'); output=wait_for(lambda s:s.count('READ TEST PASS')==2)
            else:
                output=wait_for(lambda s:'READ TEST FAIL: no registered root NVMe namespace' in s)
                assert 'READ TEST PASS' not in output
            command('storage'); output=wait_for(lambda s:s.count(summary)==3)
            assert output.count('NVMe namespace:')==identify_before
            shot=folder/'storage-screen.ppm'; request('screendump',{'filename':str(shot)})
            assert bytes([230,230,230]) in shot.read_bytes(), 'No normal foreground renderer output'
            command('hello'); wait_for(lambda s:'Hello from Seyrix userspace' in s)
            command('clear'); time.sleep(.2)
            request('screendump',{'filename':str(folder/'clear-screen.ppm')})
            assert hashlib.sha256(disk.read_bytes()).hexdigest()==before
            (folder/'result.json').write_text(json.dumps({'status':'PASS','controllers':controllers,'namespaces':namespaces,'gptPartitions':2*namespaces,'sector':sector,'ordinaryShell':True,'readtest': 'PASS twice, hashes match fixture' if controllers else 'exact no-device failure','fixtureUnchanged':True,'physical':'pending'},indent=2))
            print(f'PASS: ordinary raw UEFI shell storage inventory: controllers={controllers}, namespaces={namespaces}, partitions={2*namespaces}, sector={sector}')
    finally:
        proc.terminate()
        try: proc.wait(timeout=5)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait(timeout=5)
