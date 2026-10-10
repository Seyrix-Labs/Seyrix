"""Real QEMU VGA aperture benchmark/input test, no attached data disks."""
import argparse, json, pathlib, socket, subprocess, time
p=argparse.ArgumentParser()
p.add_argument('--qemu',required=True); p.add_argument('--iso',required=True)
p.add_argument('--out',required=True); p.add_argument('--uefi-code'); p.add_argument('--uefi-vars')
p.add_argument('--no-serial',action='store_true'); p.add_argument('--baseline',action='store_true')
p.add_argument('--usb',action='store_true')
p.add_argument('--debug-boot',action='store_true')
p.add_argument('--raw-image')
p.add_argument('--benchmark-only',action='store_true')
a=p.parse_args(); out=pathlib.Path(a.out).resolve(); out.mkdir(parents=True,exist_ok=True)
s=socket.socket(); s.bind(('127.0.0.1',0)); port=s.getsockname()[1]; s.close()
serial=out/'serial.log'
if serial.exists(): serial.unlink()
cmd=[a.qemu,'-machine','q35,i8042=off' if a.usb else 'q35','-accel','tcg','-m','128M','-smp','1','-cdrom',str(pathlib.Path(a.iso).resolve()),'-boot','d','-display','none','-serial','none' if a.no_serial else 'file:'+str(serial),'-no-reboot','-no-shutdown','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
if a.raw_image:
    i=cmd.index('-cdrom'); del cmd[i:i+2]; cmd[cmd.index('-boot')+1]='c'
    cmd+=['-drive',f'if=none,id=bootusb,format=raw,readonly=on,file={pathlib.Path(a.raw_image).resolve()}',
          '-device','qemu-xhci,id=xhci','-device','usb-storage,drive=bootusb,bus=xhci.0,port=2']
elif a.usb: cmd+=['-device','qemu-xhci,id=xhci']
if a.usb: cmd+=['-device','usb-kbd,bus=xhci.0,port=1']
if a.uefi_code:
    import shutil
    var=out/'vars.fd'; shutil.copyfile(a.uefi_vars,var)
    cmd+=['-drive',f'if=pflash,format=raw,readonly=on,file={a.uefi_code}','-drive',f'if=pflash,format=raw,file={var}']
log=open(out/'qemu.log','w'); proc=subprocess.Popen(cmd,stdout=log,stderr=log)
try:
    deadline=time.monotonic()+90
    while True:
        try: sock=socket.create_connection(('127.0.0.1',port),timeout=1); break
        except OSError:
            if time.monotonic()>deadline: raise
            time.sleep(.1)
    f=sock.makefile('rwb'); f.readline()
    def qmp(name,args=None):
        f.write((json.dumps({'execute':name,'arguments':args or {}})+'\n').encode()); f.flush()
        while True:
            r=json.loads(f.readline())
            if 'error' in r: raise RuntimeError(r)
            if 'return' in r: return r['return']
    qmp('qmp_capabilities')
    def hmp(s): return qmp('human-monitor-command',{'command-line':s})
    def wait_text(text,seconds=180):
        end=time.monotonic()+seconds
        while time.monotonic()<end:
            data=serial.read_text(errors='replace') if serial.exists() else ''
            if 'PANIC' in data or 'Unhandled kernel exception' in data: raise AssertionError(data)
            if text in data: return data
            time.sleep(.1)
        raise AssertionError('timeout '+text)
    def key(k): hmp('sendkey '+k+' 30'); time.sleep(.15)
    def command(s):
        for c in s: key('spc' if c==' ' else c)
        key('ret')
    def capture(name):
        path=out/(name+'.ppm'); hmp('screendump "'+path.as_posix()+'"'); return path.read_bytes()
    def wait_idle(seconds=180):
        # With COM1 absent there is no serial completion marker. Require both
        # scheduler idle HLT and a stable framebuffer across three samples.
        end=time.monotonic()+seconds; previous=None; stable=0
        while time.monotonic()<end:
            regs=hmp('info registers')
            frame=capture('idle-check')
            stable=stable+1 if 'HLT=1' in regs and frame==previous else 0
            if stable>=3: return
            previous=frame; time.sleep(.5)
        raise AssertionError('no-COM1 shell did not reach stable idle')
    if a.debug_boot:
        time.sleep(10); capture('boot-debug'); print(hmp('info registers')); raise SystemExit(0)
    if a.no_serial: time.sleep(5); wait_idle()
    else: wait_text('$ ')
    welcome=capture('welcome')
    begin=time.monotonic(); command('consolebench')
    if a.no_serial: wait_idle(); assert capture('benchmark')!=welcome
    else:
        data=wait_text('CONSOLE BENCH done',1200)
        (out/'benchmark.txt').write_text(data[data.index('CONSOLE BENCH results'):])
        capture('benchmark')
    elapsed=time.monotonic()-begin
    if not a.baseline and not a.benchmark_only:
        command('consolehistory')
        if a.no_serial: wait_idle()
        else: wait_text('2099 ')
        time.sleep(1); live=capture('live')
        key('home'); oldest=capture('oldest'); assert live!=oldest
        key('pgdn'); page=capture('page'); assert page!=oldest
        key('shift-down'); down=capture('down'); assert down!=page
        key('shift-up'); assert capture('up')==page
        key('pgup'); assert capture('pageup')==oldest
        key('pgdn'); review=capture('review')
        # While reviewing, output must be retained without moving the viewport.
        command('echo retained')
        time.sleep(.5); assert capture('review-output')==review
        key('end'); assert capture('end')!=oldest
        command('echo consoleinputok')
        if not a.no_serial: wait_text('consoleinputok\n')
        else: time.sleep(.5); assert capture('input')!=welcome
    disk_writes=None
    if a.raw_image:
        stats=qmp('query-blockstats')
        (out/'blockstats.json').write_text(json.dumps(stats,indent=2))
        disk=[d for d in stats if d.get('device')=='bootusb']
        assert len(disk)==1, stats
        assert disk[0]['stats']['wr_operations']==0 and disk[0]['stats']['wr_bytes']==0
        disk_writes=0
    (out/'result.json').write_text(json.dumps({'status':'PASS','command':cmd,'benchmark_host_seconds_including_typing_and_serial':elapsed,'physical':'PENDING','baseline_history':'unsupported' if a.baseline else ('timing-only capture' if a.benchmark_only else 'tested'),'raw_image_writes':disk_writes},indent=2))
    print('PASS:',out)
finally:
    proc.terminate()
    try: proc.wait(timeout=10)
    except subprocess.TimeoutExpired: proc.kill(); proc.wait()
    log.close()
