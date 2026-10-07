"""Ordinary UEFI console images: freeze without checkpoint fills; COM1 absent."""
import json, re, socket, struct, subprocess, sys, time
from pathlib import Path

qemu, firmware, variables, image, elf, folder, mode = sys.argv[1:]
folder = Path(folder).resolve(); folder.mkdir(parents=True, exist_ok=True)
mode = int(mode)
data = Path(elf).read_bytes()
entry, = struct.unpack_from('<Q', data, 24)
phoff, shoff = struct.unpack_from('<QQ', data, 32)
phsize, phnum, shsize, shnum = struct.unpack_from('<HHHH', data, 54)
sections = [struct.unpack_from('<IIQQQQIIQQ', data, shoff+i*shsize) for i in range(shnum)]
symbols = {}
for section in sections:
    if section[1] == 2:
        strings = sections[section[6]]
        table = data[strings[4]:strings[4]+strings[5]]
        for at in range(section[4], section[4]+section[5], section[9]):
            name, info, other, index, value, size = struct.unpack_from('<IBBHQQ', data, at)
            name = table[name:].split(b'\0',1)[0].decode()
            symbols[name] = {'address': value, 'size': size}
loads = [struct.unpack_from('<IIQQQQQQ',data,phoff+i*phsize) for i in range(phnum)]
(folder/'elf-layout.json').write_text(json.dumps({'entry':entry,'loads':[p for p in loads if p[0]==1],
    'symbols':{k:v for k,v in symbols.items() if k in ('pixel','framebuffer_console_put','framebuffer_visibility_ready','framebuffer_visibility_evidence','kernel_main','screen','pixels')}},indent=2))
with socket.socket() as reserve:
    reserve.bind(('127.0.0.1',0)); port=reserve.getsockname()[1]
args=[qemu,'-machine','q35','-accel','tcg','-m','128M','-smp','1','-display','none','-serial','none','-monitor','none','-no-reboot','-no-shutdown',
      '-drive',f'if=pflash,format=raw,readonly=on,file={firmware}',
      '-drive',f'if=pflash,format=raw,file={variables}',
      '-drive',f'if=none,id=bootdisk,format=raw,snapshot=on,file={image}',
      '-device','qemu-xhci,id=xhci','-device','usb-storage,bus=xhci.0,drive=bootdisk,removable=on,bootindex=1',
      '-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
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
            def request(name, arguments=None):
                message={'execute':name}
                if arguments: message['arguments']=arguments
                stream.write((json.dumps(message)+'\n').encode())
                while True:
                    reply=json.loads(stream.readline())
                    if 'error' in reply: raise RuntimeError(reply)
                    if 'return' in reply: return reply['return']
            def hmp(command): return request('human-monitor-command',{'command-line':command})
            request('qmp_capabilities')
            if mode==0:
                time.sleep(8); request('stop')
            while time.monotonic()<deadline:
                regs=hmp('info registers')
                flags=re.search(r'(?:RFL|EFL)=([0-9a-fA-F]+)',regs)
                if mode==0 or ('HLT=1' in regs and flags and not (int(flags[1],16)&0x200)): break
                time.sleep(.1)
            else: raise RuntimeError('No frozen IF=0 CPU')
            (folder/'registers.txt').write_text(regs)
            screenshot=folder/'framebuffer.ppm'
            request('screendump',{'filename':str(screenshot)})
            original=screenshot.read_bytes(); time.sleep(.2)
            request('screendump',{'filename':str(screenshot)})
            assert original==screenshot.read_bytes(), 'Frozen console changed'
            magic,dimensions,maximum,pixels=original.split(b'\n',3)
            width,height=map(int,dimensions.split())
            assert magic==b'P6' and maximum==b'255'
            def pixel(x,y): return pixels[(y*width+x)*3:(y*width+x)*3+3]
            # Normal renderer's S in the welcome text and $ prompt. USB
            # diagnostic lines may precede it; locate glyphs in the text grid.
            welcome_row=next((row for row in range(height//16) if pixel(0,row*16)==b'\0\0\0' and pixel(2,row*16)==bytes([230]*3) and pixel(8,row*16)==bytes([230]*3)),None)
            assert welcome_row is not None, 'No normal S glyph'
            prompt_row=None
            if mode not in (3,4):
                prompt_row=next((row for row in range(welcome_row+1,height//16) if pixel(4,row*16)==bytes([230]*3) and pixel(0,row*16)==b'\0\0\0'),None)
                assert prompt_row is not None, 'No normal $ glyph'
            if mode in (2,7):
                assert pixel(26,prompt_row*16)==bytes([230]*3), 'No normal [VIS] marker glyph'
            evidence=None
            if mode>=6:
                symbol=symbols['framebuffer_visibility_evidence']; target=folder/'evidence.bin'
                reply=hmp(f'memsave 0x{symbol["address"]:x} {symbol["size"]} "{target.as_posix()}"')
                if reply.strip(): raise RuntimeError(reply)
                raw=target.read_bytes(); values=struct.unpack_from('<868Q',raw)
                names=('magic','writes','chars','stores','foreground','mismatches','clears','scrolls','ready','later_ticks','clears_at_ready','stores_at_ready')
                evidence=dict(zip(names,values[:12])); offset=12
                for name,count in [('baseline',1),('before',16),('after',16),('prompt',1),('final',1)]:
                    snapshots=[list(values[offset+i*24:offset+(i+1)*24]) for i in range(count)]; offset+=count*24
                    evidence[name]=snapshots if count>1 else snapshots[0]
                evidence['lengths']=list(values[offset:offset+16])
                evidence['characters']=raw[868*8:868*8+min(evidence['chars'],256)].decode('ascii')
                evidence['writeStores']=list(struct.unpack_from('<16Q',raw,868*8+256))
                evidence['writeForeground']=list(struct.unpack_from('<16Q',raw,868*8+256+128))
                (folder/'evidence.json').write_text(json.dumps(evidence,indent=2))
                expected="Seyrix\n\nWelcome to Seyrix\nType 'help' for available commands.\n\n$ "
                assert evidence['characters']==expected+('[VIS]' if mode==7 else ''), evidence['characters']
                assert evidence['writes']==3 and evidence['foreground']>0 and evidence['mismatches']==0
                assert evidence['writeStores'][0]>0 and evidence['writeStores'][1]==0 and evidence['writeStores'][2]>0
                assert evidence['writeForeground'][0]>0 and evidence['writeForeground'][2]>0
                for snap in [evidence['baseline'],*evidence['before'][:3],*evidence['after'][:3],evidence['prompt'],evidence['final']]:
                    assert snap[0]==1 and snap[19]==snap[20]>0 and snap[21]==1, snap
                    assert snap[1:16]==evidence['baseline'][1:16], 'Console metadata changed'
                if mode==8:
                    assert evidence['later_ticks']==100 and evidence['clears']==evidence['clears_at_ready'] and evidence['stores']==evidence['stores_at_ready']
                    assert evidence['prompt'][22:]==evidence['final'][22:], 'Prompt region changed after readiness'
                (folder/'evidence.json').write_text(json.dumps(evidence,indent=2))
            (folder/'result.json').write_text(json.dumps({'status':'PASS','mode':mode,'serial':'absent','physical':'pending','welcomeRow':welcome_row,'promptRow':prompt_row,'haltedIfClear':mode!=0,'externalStop':mode==0,'stable':True},indent=2))
            print(f'PASS: ordinary console mode {mode}, real welcome/prompt renderer, stable freeze, no COM1')
    finally:
        proc.terminate()
        try: proc.wait(timeout=5)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait(timeout=5)
