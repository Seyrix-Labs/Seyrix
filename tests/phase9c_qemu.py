import json, re, shutil, socket, subprocess, sys, time
from pathlib import Path

root=Path(__file__).resolve().parents[1]
qemu,iso,ram,mode,evidence=sys.argv[1:6]
ram=int(ram)
out=root/'build/verification'/evidence
out.mkdir(parents=True,exist_ok=True)
stem=f'{mode}-{ram}'
serial=out/f'{stem}-shell-serial.log'
serial.unlink(missing_ok=True)
listener=socket.socket(); listener.bind(('127.0.0.1',0)); port=listener.getsockname()[1]; listener.close()
args=[qemu,'-machine','q35,i8042=off','-accel','tcg','-m',str(ram),'-smp','1',
      '-cdrom',str(Path(iso).resolve()),'-boot','order=d','-display','none',
      '-serial',f'file:{serial}','-no-reboot','-no-shutdown',
      '-device','qemu-xhci,id=xhci','-device','usb-kbd,id=keys,bus=xhci.0,port=1',
      '-device','usb-mouse,id=mouse,bus=xhci.0,port=2']
if mode=='uefi':
    code,variables=sys.argv[6:8]
    vars_copy=out/f'{stem}-shell-vars.fd'
    shutil.copyfile(variables,vars_copy)
    args+=['-drive',f'if=pflash,format=raw,unit=0,readonly=on,file={code}',
           '-drive',f'if=pflash,format=raw,unit=1,file={vars_copy}']
args+=['-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
qemu_log=open(out/f'{stem}-shell-qemu.log','w',encoding='utf-8')
proc=subprocess.Popen(args,stdout=qemu_log,stderr=qemu_log)
result={'status':'RUNNING','bootMode':mode,'ramMiB':ram,'command':args,
        'physicalDisksAttached':False,'screenshots':[]}
screen_number=0
mouse_x=640; mouse_y=400

def serial_text():
    return serial.read_text(errors='replace') if serial.exists() else ''

def wait(marker,count=1,timeout=60):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        content=serial_text()
        assert not re.search(r'Kernel panic|Unhandled kernel exception|AERO_COMPOSITOR_EXIT FAIL',content,re.I),content[-4000:]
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

def send_key(key):
    command('human-monitor-command',{'command-line':f'sendkey {key} 40'})
    time.sleep(.12)

def send_mouse(events):
    command('input-send-event',{'events':events})
    time.sleep(.12)

def move_mouse_to(x,y):
    global mouse_x,mouse_y
    dx=x-mouse_x; dy=y-mouse_y
    while dx or dy:
        sx=max(-100,min(100,dx)); sy=max(-100,min(100,dy))
        events=[]
        if sx: events.append({'type':'rel','data':{'axis':'x','value':sx}})
        if sy: events.append({'type':'rel','data':{'axis':'y','value':sy}})
        send_mouse(events)
        dx-=sx;dy-=sy;mouse_x+=sx;mouse_y+=sy

def click(x,y):
    move_mouse_to(x,y)
    send_mouse([{'type':'btn','data':{'button':'left','down':True}}])
    send_mouse([{'type':'btn','data':{'button':'left','down':False}}])

def drag(x1,y1,x2,y2):
    move_mouse_to(x1,y1)
    send_mouse([{'type':'btn','data':{'button':'left','down':True}}])
    move_mouse_to(x2,y2)
    send_mouse([{'type':'btn','data':{'button':'left','down':False}}])

def type_line(value):
    for char in value+'\n':
        key={' ':'spc','\n':'ret','/':'slash','-':'minus'}.get(char,char)
        command('human-monitor-command',{'command-line':f'sendkey {key} 35'})
        time.sleep(.05)

def read_ppm(path):
    data=path.read_bytes(); index=0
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

def take(label):
    global screen_number
    screen_number+=1
    path=out/f'{stem}-shell-{screen_number:02d}-{label}.ppm'
    command('human-monitor-command',{'command-line':f'screendump {path.as_posix()}'})
    assert path.exists() and path.stat().st_size>64,('screenshot missing',path)
    result['screenshots'].append(path.name)
    return read_ppm(path)

def pixel(image,x,y):
    width,height,pixels=image
    assert 0<=x<width and 0<=y<height,(x,y,width,height)
    at=(y*width+x)*3
    return tuple(pixels[at:at+3])

def near(observed,expected):
    return all(abs(a-b)<=2 for a,b in zip(observed,expected))

def expect(image,x,y,expected):
    observed=pixel(image,x,y)
    assert near(observed,expected),((x,y),expected,observed)

def expect_same(left,x,y,right):
    observed=pixel(left,x,y); expected=pixel(right,x,y)
    assert observed==expected,((x,y),expected,observed)

def blend(destination,source):
    alpha=source[0]
    return tuple((source[index+1]*alpha+destination[index]*(255-alpha)+127)//255 for index in range(3))

def wait_pixel(x,y,expected,label,timeout=12):
    deadline=time.monotonic()+timeout
    last=None
    while time.monotonic()<deadline:
        image=take(label)
        last=pixel(image,x,y)
        if near(last,expected): return image
        if time.monotonic()+.15<deadline:
            (out/result['screenshots'].pop()).unlink(missing_ok=True)
        else:
            break
        time.sleep(.12)
    raise AssertionError(f'pixel {(x,y)} expected {expected}, observed {last}')

def wait_same(x,y,baseline,label,timeout=12):
    deadline=time.monotonic()+timeout
    expected=pixel(baseline,x,y);last=None
    while time.monotonic()<deadline:
        image=take(label);last=pixel(image,x,y)
        if last==expected: return image
        (out/result['screenshots'].pop()).unlink(missing_ok=True)
        time.sleep(.12)
    raise AssertionError(f'pixel {(x,y)} expected baseline {expected}, observed {last}')

def ink_count(image,x0,y0,x1,y1):
    return sum(1 for y in range(y0,y1) for x in range(x0,x1)
               if pixel(image,x,y)[0]<150 and pixel(image,x,y)[1]<170 and pixel(image,x,y)[2]<180)

def region_equal(left,right,x,y,width,height):
    return all(pixel(left,px,py)==pixel(right,px,py)
               for py in range(y,y+height) for px in range(x,x+width))

def wait_region_change(baseline,box,label,timeout=12):
    x,y,width,height=box
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        image=take(label)
        if not region_equal(baseline,image,x,y,width,height): return image
        (out/result['screenshots'].pop()).unlink(missing_ok=True)
        time.sleep(.12)
    raise AssertionError(f'region {box} did not change after {label}')

def wait_region_equal(baseline,box,label,timeout=12):
    x,y,width,height=box
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        image=take(label)
        if region_equal(baseline,image,x,y,width,height): return image
        (out/result['screenshots'].pop()).unlink(missing_ok=True)
        time.sleep(.12)
    raise AssertionError(f'region {box} did not settle to its baseline after {label}')

def wait_no_ink(box,label,timeout=15):
    x0,y0,x1,y1=box
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        image=take(label)
        if ink_count(image,x0,y0,x1,y1)==0: return image
        (out/result['screenshots'].pop()).unlink(missing_ok=True)
        time.sleep(.12)
    raise AssertionError(f'text region {box} did not clear after {label}')

try:
    command('qmp_capabilities')
    wait('$ ');wait('HID boot keyboard configured');wait('HID boot mouse configured')
    prompt=serial_text().count('$ ')
    type_line('aero-cpp-test')
    wait('AERO_CPP_TEST PASS',1,45)
    wait('AERO_CPP_GLOBAL_DTOR PASS',1,15)
    wait('$ ',prompt+1,30)
    prompt=serial_text().count('$ ')
    type_line('aerocomp')
    wait('AERO_SHELL_READY',1,120)
    initial=take('desktop')
    width,height,_=initial
    assert (width,height)==(1280,800),(width,height)
    mouse_x=width//2;mouse_y=height//2
    light_desktop=(232,238,245)
    light_menu=blend(light_desktop,(234,248,250,252))
    expect(initial,1200,400,light_desktop)
    expect(initial,500,0,light_menu)
    light_dock=pixel(initial,640,788)
    assert light_dock!=light_desktop,('Dock surface missing',light_dock)

    click(25,10)
    menu_open=take('light-mode-menu')
    assert pixel(menu_open,100,40)!=pixel(initial,100,40),'system menu did not open'
    click(30,110)
    wait('AERO_APPEARANCE DARK',1,20)
    dark=take('dark-mode')
    expect(dark,1200,400,(21,29,39))
    dark_menu=blend((21,29,39),(233,35,44,55))
    expect(dark,500,0,dark_menu)
    dark_dock=pixel(dark,640,788)
    assert dark_dock!=light_dock and dark_dock!=(21,29,39),('Dark Dock did not follow appearance',dark_dock,light_dock)
    click(25,10);click(30,110)
    wait('AERO_APPEARANCE LIGHT',1,20)
    light_again=take('light-mode-restored')
    expect(light_again,1200,400,light_desktop)
    expect(light_again,500,0,light_menu)
    assert pixel(light_again,640,788)==light_dock,('Light Dock did not restore',pixel(light_again,640,788),light_dock)

    click(568,760)
    launcher=wait_pixel(780,340,(200,221,242),'launcher-open')
    click(550,366)
    wait('AERO_APP_READY id=1',1,60)
    wait('AERO_FRAME_PRESENTED id=1',1,60)
    one=wait_pixel(50,70,(115,199,231),'one-launched')
    expect(one,200,48,(238,245,251))
    expect(one,616,789,(40,123,209))
    click(25,10);click(30,110)
    wait('AERO_APPEARANCE DARK',2,20)
    one_dark=take('window-dark-mode')
    expect(one_dark,1200,400,(21,29,39))
    expect(one_dark,200,48,(44,57,72))
    assert pixel(one_dark,640,788)!=pixel(one,640,788),'Dock did not change with an open window'
    click(25,10);click(30,110)
    wait('AERO_APPEARANCE LIGHT',2,20)
    one=take('window-light-mode-restored')
    expect(one,200,48,(238,245,251))
    expect(one,50,70,(115,199,231))
    click(616,760)
    assert serial_text().count('AERO_APP_LAUNCH id=1')==1,'duplicate launch'

    click(343,48)
    minimized=wait_pixel(50,70,light_desktop,'one-minimized')
    expect_same(minimized,1200,400,initial)
    click(616,760)
    wait_pixel(50,70,(115,199,231),'one-dock-restored')

    drag(100,50,140,80)
    dragged=wait_pixel(50,70,light_desktop,'dragged')
    expect(dragged,90,100,(115,199,231))
    drag(403,263,443,283)
    wait_pixel(426,268,(240,224,80),'resized')
    click(432,78)
    full=wait_pixel(640,400,(115,199,231),'fullscreen')
    expect(full,500,0,light_menu)
    expect(full,800,760,light_desktop)
    click(1264,32)
    wait_pixel(50,70,light_desktop,'fullscreen-restored')

    click(25,10)
    opened=take('menu-open')
    assert pixel(opened,100,40)!=pixel(initial,100,40),'system menu did not open'
    click(400,400)
    dismissed=take('menu-dismissed')
    expect_same(dismissed,1200,400,initial)
    expect(dismissed,90,100,(115,199,231))

    send_key('meta_l-l')
    wait_pixel(780,340,(200,221,242),'shortcut-launcher')
    send_key('down');send_key('ret')
    wait('AERO_APP_READY id=2',1,60)
    wait('AERO_FRAME_PRESENTED id=2',1,60)
    two=wait_pixel(500,250,(212,154,55),'two-launched')
    expect(two,664,789,(40,123,209))
    send_key('f12')
    wait('AERO_APP_EXIT id=2 status=134',1,30)
    crashed=wait_same(664,789,initial,'two-crash-cleanup')
    expect(crashed,90,100,(115,199,231))

    click(664,760)
    wait('AERO_APP_READY id=2',2,60)
    wait('AERO_FRAME_PRESENTED id=2',2,60)
    assert serial_text().count('AERO_APP_LAUNCH id=2')==2
    click(230,10);click(225,89)
    wait('AERO_APP_EXIT id=2 status=0',1,30)
    wait_same(664,789,initial,'two-closed')
    click(414,78)
    wait('AERO_APP_EXIT id=1 status=0',1,30)
    wait_same(640,789,initial,'one-closed')
    click(616,760)
    wait('AERO_APP_READY id=1',2,60)
    wait('AERO_FRAME_PRESENTED id=1',2,60)
    assert serial_text().count('AERO_APP_LAUNCH id=1')==2
    click(334,48)
    wait('AERO_APP_EXIT id=1 status=0',2,30)
    click(712,760)
    wait('AERO_APP_READY id=3',1,90)
    wait('AERO_FRAME_PRESENTED id=3',1,90)
    demo=take('aero-ui-demo-light')
    expect(demo,1020,260,(253,254,254))
    assert ink_count(demo,405,200,530,218)>=100,'Inter window title is not visible'
    assert ink_count(demo,416,228,550,260)>=12,'Inter demo heading is not visible'
    expect(demo,449,408,(253,254,254))

    click(25,10);click(30,110)
    wait('AERO_APPEARANCE DARK',3,20)
    demo_dark=wait_pixel(1020,572,(37,45,56),'aero-ui-demo-dark',45)
    expect(demo_dark,1020,260,(37,45,56))
    expect(demo_dark,449,408,(37,45,56))
    click(25,10);click(30,110)
    wait('AERO_APPEARANCE LIGHT',3,20)
    demo=wait_pixel(1020,572,(253,254,254),'aero-ui-demo-light-restored',45)
    expect(demo,1020,260,(253,254,254))

    click(450,320)
    field_before_type=take('aero-ui-demo-field-focused')
    send_key('a');send_key('b');send_key('c')
    typed=wait_region_change(field_before_type,(422,310,100,18),'aero-ui-demo-keyboard-input',30)
    assert ink_count(typed,422,310,500,328)>=4,'keyboard input did not render in the text field'
    drag(490,360,770,500)
    released_outside=wait_pixel(430,350,(237,241,245),'aero-ui-demo-release-outside',30)
    wait_region_equal(typed,(416,274,520,24),'aero-ui-demo-release-kept-label',30)
    move_mouse_to(490,360)
    wait_region_change(released_outside,(420,346,130,26),'aero-ui-demo-update-hover',15)
    before_update=take('aero-ui-demo-before-update')
    click(490,360)
    changed=wait_region_change(before_update,(416,274,520,24),'aero-ui-demo-updated-label',30)
    assert ink_count(changed,416,274,900,294)>0,'updated label text is missing'
    click(640,360)
    cleared=wait_no_ink((422,310,500,328),'aero-ui-demo-cleared-field',30)

    drag(1046,400,1006,400)
    resized=wait_pixel(1020,260,(232,238,245),'aero-ui-demo-resized')
    assert pixel(resized,449,408) in ((253,254,254),(237,241,245)),(
        'list row has an unexpected Light Mode fill',pixel(resized,449,408))
    send_key('esc')
    wait('AERO_APP_EXIT id=3 status=0',1,30)
    demo_closed=take('aero-ui-demo-closed')
    expect(demo_closed,900,250,(232,238,245))
    click(25,10);click(30,89)
    wait('AERO_GRAPHICS_CLEANUP PASS',1,30)
    wait('AERO_IPC_CLEANUP PASS',1,30)
    wait('AERO_COMPOSITOR_EXIT PASS',1,30)
    wait('$ ',prompt+1,30)
    type_line('exit')
    wait('Phase5C interactive session recovered.',1,60)
    log=serial_text()
    counts={}
    for label in ['PMM baseline','PMM final','open handles final','shell status','process slots final',
                  'thread slots final','processes created','processes terminated','processes reaped',
                  'completed waits','user faults','invariant failures']:
        match=re.search(r'Phase5C '+re.escape(label)+r': 0x([0-9a-f]+)',log)
        assert match,('missing Phase5C statistic',label,log[-4000:])
        counts[label]=int(match.group(1),16)
    assert counts['PMM baseline']==counts['PMM final'],counts
    assert counts['open handles final']==counts['shell status']==counts['process slots final']==counts['invariant failures']==0,counts
    assert counts['processes created']==counts['processes terminated']==counts['processes reaped'],counts
    assert counts['user faults']>=1,counts
    result.update({'status':'PASS','counts':counts,'resolution':[width,height]})
    print(f'PASS: Aero {mode} {ram} MiB, native C++ runtime, both appearances, graphical launches, Dock, menu, window controls, crash isolation and recovery')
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
    qemu_log.close()
    (out/f'{stem}-shell-result.json').write_text(json.dumps(result,indent=2))
