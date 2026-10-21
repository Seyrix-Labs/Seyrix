import json, re, shutil, socket, subprocess, sys, time
from pathlib import Path

root=Path(__file__).resolve().parents[1]
qemu,iso,accel,evidence=sys.argv[1:5]
out=Path(evidence).resolve(); out.mkdir(parents=True,exist_ok=True)
stem=f'perf-{accel}'
serial=out/f'{stem}-serial.log'; serial.unlink(missing_ok=True)
listener=socket.socket(); listener.bind(('127.0.0.1',0)); port=listener.getsockname()[1]; listener.close()
args=[qemu,'-machine','q35,i8042=off','-accel',accel,'-m','128','-smp','1',
      '-cdrom',str(Path(iso).resolve()),'-boot','order=d','-display','none',
      '-serial',f'file:{serial}','-no-reboot','-no-shutdown',
      '-device','qemu-xhci,id=xhci','-device','usb-kbd,id=keys,bus=xhci.0,port=1',
      '-device','usb-mouse,id=mouse,bus=xhci.0,port=2',
      '-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
qemu_log=open(out/f'{stem}-qemu.log','w',encoding='utf-8')
proc=subprocess.Popen(args,stdout=qemu_log,stderr=qemu_log)
result={'status':'RUNNING','accel':accel,'ramMiB':128,'vcpus':1,'resolution':[1280,800],
        'bootMode':'BIOS','physicalDisksAttached':False,'command':args,'screenshots':[],
        'scenarios':{}}
mouse_x=640; mouse_y=400; screen_number=0

def serial_text():
    return serial.read_text(errors='replace') if serial.exists() else ''

def wait(marker,count=1,timeout=60):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        content=serial_text()
        assert not re.search(r'Kernel panic|Unhandled kernel exception|AERO_COMPOSITOR_EXIT FAIL',content,re.I),content[-4000:]
        if content.count(marker)>=count: return
        assert proc.poll() is None,('QEMU stopped',proc.returncode,content[-3000:])
        time.sleep(.05)
    raise AssertionError(f'timeout waiting for {marker!r} count={count}\n{serial_text()[-4000:]}')

def connect_qmp():
    deadline=time.monotonic()+20
    while True:
        try: return socket.create_connection(('127.0.0.1',port),timeout=5)
        except OSError:
            assert time.monotonic()<deadline,('QMP did not open',serial_text()[-2000:])
            time.sleep(.1)

sock=connect_qmp(); stream=sock.makefile('rwb',buffering=0); stream.readline()
def command(execute,arguments=None):
    request={'execute':execute}
    if arguments is not None: request['arguments']=arguments
    stream.write(json.dumps(request).encode()+b'\n')
    while True:
        response=json.loads(stream.readline())
        if 'event' in response: continue
        assert 'error' not in response,response
        return response.get('return')

def send_key(key,delay=.12):
    command('human-monitor-command',{'command-line':f'sendkey {key} 40'})
    time.sleep(delay)

def send_mouse(events,delay=0):
    command('input-send-event',{'events':events})
    if delay: time.sleep(delay)

def relative(dx,dy,interval=.005):
    global mouse_x,mouse_y
    events=[]
    if dx: events.append({'type':'rel','data':{'axis':'x','value':dx}})
    if dy: events.append({'type':'rel','data':{'axis':'y','value':dy}})
    if events: send_mouse(events,interval)
    mouse_x+=dx; mouse_y+=dy

def walk_to(x,y,label,steps=None,interval=.005):
    global mouse_x,mouse_y
    start=time.monotonic(); dx=x-mouse_x; dy=y-mouse_y
    count=steps if steps is not None else min(120,max(1,max(abs(dx),abs(dy))//3))
    old_x,old_y=mouse_x,mouse_y
    for index in range(1,count+1):
        next_x=old_x+round(dx*index/count); next_y=old_y+round(dy*index/count)
        relative(next_x-mouse_x,next_y-mouse_y,interval)
    time.sleep(.2)
    result['scenarios'][label]={'inputCommands':count,'hostInjectionSeconds':round(time.monotonic()-start,4)}

def button(down,delay=.1):
    send_mouse([{'type':'btn','data':{'button':'left','down':down}}],delay)

def click(x,y):
    walk_to(x,y,'control-position',interval=.01)
    button(True); button(False)

def fast_drag(x1,y1,x2,y2,label,steps=72,settle=.5):
    walk_to(x1,y1,f'{label}-position',interval=.01)
    button(True)
    walk_to(x2,y2,label,steps=steps,interval=.005)
    button(False)
    if settle: time.sleep(settle)

def type_line(value):
    for char in value+'\n':
        key={' ':'spc','\n':'ret','/':'slash','-':'minus'}.get(char,char)
        command('human-monitor-command',{'command-line':f'sendkey {key} 35'})
        time.sleep(.05)

def take(label):
    global screen_number
    screen_number+=1
    path=out/f'{stem}-{screen_number:02d}-{label}.ppm'
    command('human-monitor-command',{'command-line':f'screendump {path.as_posix()}'})
    assert path.exists() and path.stat().st_size>64,('screenshot missing',path)
    image=read_ppm(path)
    result['screenshots'].append(path.name)
    return image,time.monotonic_ns()

def read_ppm(path):
    data=path.read_bytes()
    header,pixels=data.split(b'\n255\n',1)
    magic,dimensions=header.splitlines()[:2]
    width,height=map(int,dimensions.split())
    if magic!=b'P6' or len(pixels)!=width*height*3:
        raise AssertionError(f'invalid QMP screenshot: {path}')
    return width,height,pixels

def traffic_light_close(image):
    width,height,pixels=image
    rows={}
    for y in range(40,min(height,320)):
        xs=[]
        for x in range(120,width):
            offset=(y*width+x)*3
            red,green,blue=pixels[offset:offset+3]
            if red>205 and 65<=green<=125 and 60<=blue<=120:
                xs.append(x)
        if xs: rows[y]=xs
    if not rows: raise AssertionError('No visible red window close control found')
    bottom=max(rows)
    center_x=sum(rows[bottom])/len(rows[bottom])
    top=bottom
    for y in range(bottom-1,max(39,bottom-20),-1):
        xs=rows.get(y)
        if not xs or abs(sum(xs)/len(xs)-center_x)>12: break
        top=y
    return round(center_x),round((top+bottom)/2)

def perf_bucket(windows,appearance,route):
    for bucket in result.get('buckets',[]):
        if bucket['windows']==windows and bucket['appearance']==appearance and bucket['route']==route:
            return bucket
    return None

try:
    command('qmp_capabilities')
    wait('$ '); wait('HID boot keyboard configured'); wait('HID boot mouse configured')
    prompt=serial_text().count('$ ')
    type_line('aerocomp --perf')
    wait('AERO_SHELL_READY',1,120)
    time.sleep(.3); take('empty-desktop')

    walk_to(300,300,'empty-desktop-movement-a')
    walk_to(820,430,'empty-desktop-movement-b')

    click(616,760); wait('AERO_APP_READY id=1',1,60); time.sleep(.3); take('aero-one')
    walk_to(300,180,'aero-one-window-hover')
    fast_drag(270,52,310,76,'aero-one-title-drag')
    fast_drag(406,200,442,200,'aero-one-edge-resize')
    wait('AERO_APP_READY id=1',1,10)

    click(712,760); wait('AERO_APP_READY id=3',1,90); time.sleep(.4); take('aero-ui-demo')
    walk_to(700,390,'demo-window-hover')
    fast_drag(1046,400,992,400,'demo-window-edge-resize',settle=0)
    walk_to(700,390,'mouse-during-demo-pixel-update',steps=72,interval=.003)
    time.sleep(1.5); take('demo-resized')

    walk_to(700,390,'two-window-hover')
    click(25,10); click(30,110); wait('AERO_APPEARANCE DARK',1,20); take('dark-mode')
    walk_to(700,390,'two-window-hover-dark')
    click(25,10); click(30,110); wait('AERO_APPEARANCE LIGHT',1,20); take('light-mode-restored')

    click(664,760); wait('AERO_APP_READY id=2',1,60); time.sleep(.3); take('three-windows')
    walk_to(500,260,'three-window-hover')
    click(514,128); wait('AERO_APP_EXIT id=2 status=0',1,30); time.sleep(.3)

    after_second_close,_=take('demo-after-second-close')
    close_x,close_y=traffic_light_close(after_second_close)
    click(close_x,close_y); wait('AERO_APP_EXIT id=3 status=0',1,30); time.sleep(.3); take('demo-traffic-light-close')
    click(410,72); wait('AERO_APP_EXIT id=1 status=0',1,30); time.sleep(.3); take('aero-one-traffic-light-close')
    click(25,10); click(30,89)
    wait('AERO_PERF_SUMMARY_BEGIN',1,30)
    wait('AERO_PERF_SUMMARY_END',1,30)
    wait('AERO_GRAPHICS_CLEANUP PASS',1,30)
    wait('AERO_IPC_CLEANUP PASS',1,30)
    wait('AERO_COMPOSITOR_EXIT PASS',1,30)
    wait('$ ',prompt+1,30)
    type_line('exit')
    wait('Phase5C interactive session recovered.',1,60)

    log=serial_text()
    numeric={}
    for name,value in re.findall(r'^(AERO_PERF_[A-Z0-9_]+) (-?\d+)$',log,re.M): numeric[name]=int(value)
    buckets=[]
    for line in re.findall(r'^AERO_PERF_BUCKET .*$',log,re.M):
        bucket={key:(int(value) if value.isdigit() else value)
                for key,value in re.findall(r'(\w+)=([^ ]+)',line)}
        if bucket.get('windows') is not None: buckets.append(bucket)
    assert numeric.get('AERO_PERF_MOUSE_EVENTS',0)>0,numeric
    assert numeric.get('AERO_PERF_PRESENTATIONS',0)>0,numeric
    assert numeric.get('AERO_PERF_PIXEL_MESSAGES',0)>0,numeric
    assert numeric.get('AERO_PERF_MOUSE_DURING_CLIENT_DAMAGE',0)>0,numeric
    assert numeric.get('AERO_PERF_QUEUE_DROPS')==0,numeric
    assert numeric.get('AERO_PERF_CLOCK_PERIOD_NS',0)>0,'guest timing resolution unavailable'
    assert numeric.get('AERO_PERF_IPC_BATCH_MAX',0)<=8,numeric
    assert numeric.get('AERO_PERF_QUEUE_PEAK',129)<128,numeric
    counts={}
    for label in ['PMM baseline','PMM final','open handles final','shell status','process slots final',
                  'thread slots final','processes created','processes terminated','processes reaped',
                  'completed waits','user faults','invariant failures']:
        match=re.search(r'Phase5C '+re.escape(label)+r': 0x([0-9a-f]+)',log)
        assert match,('missing Phase5C statistic',label,log[-4000:])
        counts[label]=int(match.group(1),16)
    assert counts['PMM baseline']==counts['PMM final'],counts
    assert counts['open handles final']==counts['shell status']==counts['process slots final']==0,counts
    assert counts['processes created']==counts['processes terminated']==counts['processes reaped'],counts
    assert counts['invariant failures']==0,counts
    result.update(status='PASS',metrics=numeric,buckets=buckets,counts=counts,
                  timingSource='invariant TSC' if numeric.get('AERO_PERF_TSC_HZ',0)>0 else 'PIT fallback; 10 ms resolution')
    summary=out/f'{stem}-performance.json'
    summary.write_text(json.dumps(result,indent=2))
    result['performanceLog']=summary.name
    print(f'PASS: Aero responsiveness workload under {accel}; {len(buckets)} route buckets measured.')
except BaseException as error:
    result.update(status='FAIL',error=str(error),serialTail=serial_text()[-5000:])
    raise
finally:
    result['qemuHostExitBeforeCleanup']=proc.poll()
    try: stream.close(); sock.close()
    except Exception: pass
    if proc.poll() is None:
        proc.terminate()
    try: proc.wait(timeout=10)
    except subprocess.TimeoutExpired: proc.kill(); proc.wait()
    result['qemuHostExitAfterCleanup']=proc.returncode
    qemu_log.close()
    (out/f'{stem}-performance.json').write_text(json.dumps(result,indent=2))
