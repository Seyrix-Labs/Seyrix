import json, re, shutil, socket, subprocess, sys, time
from pathlib import Path

root=Path(__file__).resolve().parents[1]
qemu,iso,ram,mode,evidence=sys.argv[1:6]
ram=int(ram)
firmware_code=sys.argv[6] if len(sys.argv)>6 else ''
firmware_vars=sys.argv[7] if len(sys.argv)>7 else ''
out=root/'build/verification'/evidence
out.mkdir(parents=True,exist_ok=True)
stem=f'{mode}-{ram}'
serial=out/f'{stem}-serial.log'
serial.unlink(missing_ok=True)
listener=socket.socket();listener.bind(('127.0.0.1',0));port=listener.getsockname()[1];listener.close()
args=[qemu,'-machine','q35,i8042=off','-accel','tcg','-m',str(ram),'-smp','1','-cdrom',str(Path(iso).resolve()),
      '-boot','order=d','-display','none','-serial',f'file:{serial}','-no-reboot','-no-shutdown',
      '-device','qemu-xhci,id=xhci','-device','usb-kbd,id=keys,bus=xhci.0,port=1',
      '-device','usb-mouse,id=mouse,bus=xhci.0,port=2']
vars_copy=None
if mode=='uefi':
    if not firmware_code or not firmware_vars: raise RuntimeError('UEFI mode requires firmware code and variables paths')
    vars_copy=out/f'{stem}-vars.fd'
    shutil.copyfile(firmware_vars,vars_copy)
    args += ['-drive',f'if=pflash,format=raw,unit=0,readonly=on,file={firmware_code}',
             '-drive',f'if=pflash,format=raw,unit=1,file={vars_copy}']
args += ['-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
stderr_path=out/f'{stem}-qemu.log'
stderr=open(stderr_path,'w',encoding='utf-8')
proc=subprocess.Popen(args,stdout=stderr,stderr=stderr)
result={'status':'RUNNING','ramMiB':ram,'bootMode':mode,'command':args,'physicalDisksAttached':False,'screenshots':[]}
screen_number=0
mouse_x=640
mouse_y=400

def serial_text():
    return serial.read_text(errors='replace') if serial.exists() else ''

def fail_if_kernel_error():
    content=serial_text()
    bad=re.search(r'Kernel panic|Unhandled kernel exception|Phase9A assertion failed|AERO_COMPOSITOR_EXIT FAIL',content,re.I)
    assert not bad,content[-4000:]

def wait(marker,count=1,timeout=60):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        content=serial_text()
        fail_if_kernel_error()
        if content.count(marker)>=count: return
        assert proc.poll() is None,('QEMU stopped',proc.returncode,content[-3000:])
        time.sleep(.1)
    raise AssertionError(f'timeout waiting for {marker!r} count={count}\n{serial_text()[-4000:]}')

def connect_qmp():
    deadline=time.monotonic()+20
    while True:
        try: return socket.create_connection(('127.0.0.1',port),timeout=5)
        except OSError:
            assert time.monotonic()<deadline,('QMP did not open',serial_text()[-2000:])
            time.sleep(.1)

sock=connect_qmp()
stream=sock.makefile('rwb',buffering=0)
stream.readline()

def command(execute,arguments=None):
    request={'execute':execute}
    if arguments is not None: request['arguments']=arguments
    stream.write(json.dumps(request).encode()+b'\n')
    while True:
        response=json.loads(stream.readline())
        if 'event' in response: continue
        assert 'error' not in response,response
        return response.get('return')

def send_key(key):
    command('human-monitor-command',{'command-line':f'sendkey {key} 40'})
    time.sleep(.12)

def send_mouse(events):
    command('input-send-event',{'events':events})
    time.sleep(.12)

def move_mouse_to(x,y,width,height):
    global mouse_x,mouse_y
    dx=x-mouse_x;dy=y-mouse_y
    while dx or dy:
        step_x=max(-100,min(100,dx));step_y=max(-100,min(100,dy))
        events=[]
        if step_x: events.append({'type':'rel','data':{'axis':'x','value':step_x}})
        if step_y: events.append({'type':'rel','data':{'axis':'y','value':step_y}})
        send_mouse(events)
        dx-=step_x;dy-=step_y
        mouse_x+=step_x;mouse_y+=step_y

def click(x,y,width,height):
    move_mouse_to(x,y,width,height)
    send_mouse([{'type':'btn','data':{'button':'left','down':True}}])
    send_mouse([{'type':'btn','data':{'button':'left','down':False}}])

def type_line(value):
    for char in value+'\n':
        key={' ':'spc','\n':'ret','/':'slash','-':'minus'}.get(char,char)
        command('human-monitor-command',{'command-line':f'sendkey {key} 35'})
        time.sleep(.05)

def take_screenshot(label):
    global screen_number
    screen_number+=1
    path=out/f'{stem}-{screen_number:02d}-{label}.ppm'
    command('human-monitor-command',{'command-line':f'screendump {path.as_posix()}'})
    assert path.exists() and path.stat().st_size>64,('screenshot missing',path)
    result['screenshots'].append(path.name)
    return read_ppm(path)

def read_ppm(path):
    data=path.read_bytes();index=0
    def token():
        nonlocal index
        while index<len(data):
            if data[index] in b' \t\r\n': index+=1;continue
            if data[index]==35:
                while index<len(data) and data[index] not in b'\r\n': index+=1
                continue
            break
        start=index
        while index<len(data) and data[index] not in b' \t\r\n': index+=1
        return data[start:index]
    magic=token();width=int(token());height=int(token());maximum=int(token())
    assert magic==b'P6' and maximum==255,(magic,width,height,maximum)
    if data[index:index+2]==b'\r\n': index+=2
    elif index<len(data) and data[index] in b' \t\r\n': index+=1
    pixels=data[index:]
    assert len(pixels)==width*height*3,(width,height,len(pixels))
    return width,height,pixels

def pixel(image,x,y):
    width,height,pixels=image
    assert 0<=x<width and 0<=y<height,(x,y,width,height)
    at=(y*width+x)*3
    return tuple(pixels[at:at+3])

def wait_pixel(x,y,expected,label,timeout=12):
    deadline=time.monotonic()+timeout
    last=None
    while time.monotonic()<deadline:
        image=take_screenshot(label)
        last=pixel(image,x,y)
        if all(abs(a-b)<=2 for a,b in zip(last,expected)): return image
        (out/result['screenshots'].pop()).unlink(missing_ok=True)
        time.sleep(.12)
    raise AssertionError(f'pixel {(x,y)} expected {expected}, observed {last}')

def expect_pixel(image,x,y,expected):
    observed=pixel(image,x,y)
    assert all(abs(a-b)<=2 for a,b in zip(observed,expected)),((x,y),expected,observed)

def compositor_ready(count):
    prompt_count=serial_text().count('$ ')
    type_line('aerocomp --phase9b')
    wait('AERO_COMPOSITOR_READY',count,120)
    return prompt_count

try:
    command('qmp_capabilities')
    wait('$ ')
    wait('HID boot keyboard configured')
    wait('HID boot mouse configured')

    prompt=compositor_ready(1)
    initial=take_screenshot('initial')
    width,height,_=initial
    assert width>=128 and height>=128,(width,height)
    mouse_x=width//2;mouse_y=height//2
    desktop=(232,238,245)
    expect_pixel(initial,50,70,(115,199,231))
    expect_pixel(initial,230,140,(212,154,55))
    expect_pixel(initial,500,250,(212,154,55))
    expect_pixel(initial,516,130,(241,92,87))
    expect_pixel(initial,525,130,(255,189,46))
    expect_pixel(initial,534,130,(40,200,64))
    expect_pixel(initial,20,20,desktop)
    expect_pixel(initial,40,100,(184,196,208))
    expect_pixel(initial,500,122,(238,245,251))

    # Raise Aero One, verify keyboard ownership, then click the overlap. The
    # overlap must still select the topmost window.
    click(70,80,width,height)
    one_focused=wait_pixel(40,100,(40,123,209),'focus-one')
    expect_pixel(one_focused,500,122,(241,243,246))
    send_key('a')
    one_changed=wait_pixel(84,78,(162,239,117),'focus-one-input')
    expect_pixel(one_changed,500,250,(212,154,55))
    click(260,150,width,height)
    send_key('a')
    topmost=wait_pixel(84,78,(115,199,231),'overlap-topmost')
    expect_pixel(topmost,500,250,(212,154,55))

    # Tab sends keyboard input to Aero Two. Its deliberate Ring 3 fault must
    # remove only that client and expose the surviving Aero One window.
    send_key('tab');send_key('b')
    focused_two=wait_pixel(264,158,(239,99,208),'focus-two-input')
    expect_pixel(focused_two,84,78,(115,199,231))
    send_key('f12')
    wait('AERO_APP_EXIT id=2 status=134',1,30)
    move_mouse_to(width-30,height-30,width,height)
    after_crash=wait_pixel(280,170,(115,199,231),'survivor-visible')
    expect_pixel(after_crash,264,158,(115,199,231))
    send_key('a')
    wait_pixel(84,78,(162,239,117),'survivor-input')

    # Drag from title bar and verify grab offset plus old-region damage.
    move_mouse_to(100,50,width,height)
    send_mouse([{'type':'btn','data':{'button':'left','down':True}}])
    move_mouse_to(140,80,width,height)
    send_mouse([{'type':'btn','data':{'button':'left','down':False}}])
    dragged=wait_pixel(50,100,desktop,'drag-old-region')
    expect_pixel(dragged,90,90,(115,199,231))

    # Resize through bottom-right corner. Server sends versioned resize request;
    # client acknowledges before publishing its new framebuffer.
    move_mouse_to(403,263,width,height)
    send_mouse([{'type':'btn','data':{'button':'left','down':True}}])
    move_mouse_to(443,283,width,height)
    send_mouse([{'type':'btn','data':{'button':'left','down':False}}])
    wait_pixel(426,268,(240,224,80),'resize-client-notification')
    resized=wait_pixel(434,276,(115,199,231),'resize-content')
    expect_pixel(resized,426,268,(240,224,80))
    expect_pixel(resized,50,100,desktop)

    # Green toggles fullscreen and restores saved geometry. Yellow minimizes;
    # F9 restores and returns keyboard focus to the window.
    click(432,78,width,height)
    fullscreen=wait_pixel(width//2,height//2,(115,199,231),'fullscreen')
    expect_pixel(fullscreen,0,100,(40,123,209))
    click(width-16,8,width,height)
    restored=wait_pixel(90,90,(115,199,231),'fullscreen-restore')
    expect_pixel(restored,50,100,desktop)
    click(423,78,width,height)
    wait_pixel(100,100,desktop,'minimized')
    send_key('a')
    send_key('f9')
    restored_focus=wait_pixel(124,108,(162,239,117),'minimize-restore')
    send_key('a')
    wait_pixel(124,108,(115,199,231),'restored-focus-input')

    # Red requests orderly client closure over IPC.
    click(414,78,width,height)
    wait('AERO_APP_EXIT id=1 status=0',1,30)
    wait('AERO_GRAPHICS_CLEANUP PASS',1,30)
    wait('AERO_IPC_CLEANUP PASS',1,30)
    wait('AERO_COMPOSITOR_EXIT PASS',1,30)
    wait('$ ',prompt+1,30)

    # A second real compositor session proves that the lease, surface slots,
    # IPC endpoints and child-process slots were returned after the first run.
    prompt=compositor_ready(2)
    send_key('esc');wait('AERO_APP_EXIT id=2 status=0',1,30)
    send_key('esc');wait('AERO_APP_EXIT id=1 status=0',2,30)
    wait('AERO_GRAPHICS_CLEANUP PASS',2,30)
    wait('AERO_IPC_CLEANUP PASS',2,30)
    wait('AERO_COMPOSITOR_EXIT PASS',2,30)
    wait('$ ',prompt+1,30)
    type_line('exit')
    wait('Phase5C interactive session recovered.',1,60)
    log=serial_text()
    counts={}
    for label in ['PMM baseline','PMM final','open handles final','shell status','process slots final','thread slots final',
                  'processes created','processes terminated','processes reaped','completed waits','user faults','invariant failures']:
        match=re.search(r'Phase5C '+re.escape(label)+r': 0x([0-9a-f]+)',log)
        assert match,('missing Phase5C statistic',label,log[-4000:])
        counts[label]=int(match.group(1),16)
    assert counts['PMM baseline']==counts['PMM final'],counts
    assert counts['open handles final']==counts['shell status']==counts['process slots final']==counts['invariant failures']==0,counts
    assert counts['processes created']==counts['processes terminated']==counts['processes reaped'],counts
    assert counts['user faults']>=1,counts
    assert 'AERO_COMPOSITOR_EXIT FAIL' not in log,log[-4000:]
    result.update({'status':'PASS','counts':counts,'resolution':[width,height]})
    print(f'PASS: Aero window manager {mode} {ram} MiB, native apps, drag, resize, stacking, controls, crash containment and resource recovery')
except BaseException as error:
    result.update({'status':'FAIL','error':str(error),'serialTail':serial_text()[-4000:]})
    raise
finally:
    result['qemuHostExitBeforeCleanup']=proc.poll()
    try: stream.close();sock.close()
    except Exception: pass
    proc.terminate()
    try: proc.wait(timeout=10)
    except subprocess.TimeoutExpired: proc.kill();proc.wait()
    result['qemuHostExitAfterCleanup']=proc.returncode
    stderr.close()
    (out/f'{stem}-result.json').write_text(json.dumps(result,indent=2))
