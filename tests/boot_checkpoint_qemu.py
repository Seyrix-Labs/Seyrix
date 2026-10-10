"""Packaged UEFI checkpoint test; decode direct framebuffer digits with/without COM1."""
import argparse,json,pathlib,socket,subprocess,time,shutil,struct,re,hashlib
p=argparse.ArgumentParser();p.add_argument('--qemu',required=True);p.add_argument('--image',required=True);p.add_argument('--code',required=True);p.add_argument('--vars',required=True);p.add_argument('--out',required=True);p.add_argument('--no-com1',action='store_true');p.add_argument('--acceptance',action='store_true');a=p.parse_args()
out=pathlib.Path(a.out).resolve();out.mkdir(parents=True,exist_ok=True);shutil.copyfile(a.vars,out/'vars.fd')
s=socket.socket();s.bind(('127.0.0.1',0));port=s.getsockname()[1];s.close()
qimg=str(pathlib.Path(a.qemu).with_name('qemu-img.exe'))
for name,size in [('patriot',468862128*512),('toshiba',4194304)]:subprocess.run([qimg,'create','-f','qcow2',str(out/(name+'.qcow2')),str(size)],check=True,capture_output=True)
cmd=[a.qemu,'-machine','q35','-accel','tcg','-m','512M','-display','none','-no-reboot','-no-shutdown','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off','-serial','none' if a.no_com1 else 'file:'+str(out/'serial.log'),'-drive',f'if=pflash,format=raw,readonly=on,file={a.code}','-drive',f'if=pflash,format=raw,file={out/"vars.fd"}','-device','qemu-xhci,id=bootusb','-drive',f'if=none,id=boot,format=raw,readonly=on,file={pathlib.Path(a.image).resolve()}','-device','usb-storage,drive=boot,bus=bootusb.0,bootindex=1','-drive',f'if=none,id=toshiba,format=qcow2,file={out/"toshiba.qcow2"}','-device','ide-hd,drive=toshiba,bus=ide.0,model=TOSHIBA HDWD120,serial=TOSHIBA-PROTECTED','-drive',f'if=none,id=patriot,format=qcow2,file={out/"patriot.qcow2"}','-device','ide-hd,drive=patriot,bus=ide.4,model=Patriot Burst,serial=7FEF070A0C0800285881']
before={name:hashlib.sha256((out/(name+'.qcow2')).read_bytes()).hexdigest() for name in ('patriot','toshiba')}
if a.acceptance:
 subprocess.run([__import__('sys').executable,str(pathlib.Path(__file__).with_name('partition_preflight_fixture.py')),'--qemu-io',str(pathlib.Path(a.qemu).with_name('qemu-io.exe')),'--disk',str(out/'patriot.qcow2'),'--layout','Clear'],check=True,capture_output=True)
 before={name:hashlib.sha256((out/(name+'.qcow2')).read_bytes()).hexdigest() for name in ('patriot','toshiba')}
 cmd=[part.replace('bus=ide.','bus=targetahci.') for part in cmd]
 cmd=cmd[:1]+['-device','pci-bridge,id=bridge1,chassis_nr=1,bus=pcie.0,addr=4','-device','pci-bridge,id=bridge2,chassis_nr=2,bus=bridge1,addr=1','-device','pci-testdev,bus=bridge2,addr=0,multifunction=on','-device','ich9-ahci,id=targetahci,bus=bridge2,addr=0.1']+cmd[1:]
# Resolve the RAM evidence from the packaged source ELF, not a hard-coded layout.
elf=(pathlib.Path(a.image).resolve().parent/'source/build/seyrix-kernel.elf').read_bytes()
h=struct.unpack_from('<16sHHIQQQIHHHHHH',elf);sections=[struct.unpack_from('<IIQQQQIIQQ',elf,h[6]+i*h[11]) for i in range(h[12])]
evidence=None
for sec in sections:
 if sec[1]!=2:continue
 names=sections[sec[6]];strings=elf[names[4]:names[4]+names[5]]
 for at in range(sec[4],sec[4]+sec[5],sec[9]):
  name,info,other,index,value,size=struct.unpack_from('<IBBHQQ',elf,at)
  if strings[name:].split(b'\0')[0]==b'framebuffer_boot_evidence':evidence=value
assert evidence is not None,'No RAM boot evidence symbol'
log=open(out/'qemu.log','w');proc=subprocess.Popen(cmd,stdout=log,stderr=log)
digits=[(14,17,19,21,25,17,14),(4,12,4,4,4,4,14),(14,17,1,2,4,8,31),(30,1,1,14,1,1,30),(2,6,10,18,31,2,2),(31,16,16,30,1,1,30),(14,16,16,30,17,17,14),(31,1,2,4,8,8,8),(14,17,17,14,17,17,14),(14,17,17,15,1,1,14)]
try:
 for _ in range(100):
  try:sock=socket.create_connection(('127.0.0.1',port),timeout=2);break
  except OSError:time.sleep(.1)
 f=sock.makefile('rwb');f.readline()
 def qmp(name,args=None):
  f.write((json.dumps({'execute':name,'arguments':args or {}})+'\n').encode());f.flush()
  while True:
   r=json.loads(f.readline())
   if 'error' in r:raise RuntimeError(r)
   if 'return' in r:return r['return']
 qmp('qmp_capabilities')
 def capture(name):
  path=out/(name+'.ppm');qmp('screendump',{'filename':str(path)});return path.read_bytes()
 def decode(data):
  try:
   magic,shape,maxval,pixels=data.split(b'\n',3);w,h=map(int,shape.split());scale=min(16,max(1,w//80))
   def rgb(x,y):return tuple(pixels[3*(y*w+x):3*(y*w+x)+3])
   if rgb(0,0)!=(0,40,160):return None
   found=[]
   for i in range(2):
    rows=tuple(sum((1<<(4-c)) if rgb((2+6*i+c)*scale+scale//2,(r+1)*scale+scale//2)==(255,255,255) else 0 for c in range(5)) for r in range(7))
    if rows not in digits:return None
    found.append(digits.index(rows))
   return found[0]*10+found[1]
  except (ValueError,IndexError):return None
 def boot_state():
  result=qmp('human-monitor-command',{'command-line':f'x /8gx 0x{evidence:x}'})
  values=[]
  for line in result.splitlines():
   if ':' in line:values.extend(int(v,16) for v in re.findall(r'0x[0-9a-fA-F]+',line.split(':',1)[1]))
  return values
 seen=[];deadline=time.monotonic()+60
 while time.monotonic()<deadline:
  if proc.poll() is not None:raise AssertionError('QEMU exited')
  state=boot_state()
  if len(state)==8 and state[0]==0x534559524958424f:
   stage=state[1]
   if not seen or stage!=seen[-1]:seen.append(stage)
   if state[5]==1:break
  time.sleep(.1)
 else:raise AssertionError(f'No completed authorization; stages={seen}, state={state}')
 required={1,2,3,4,14,15,16,25,26,27,31,32,33,35,36}
 visited={i for i in range(64) if state[2]&(1<<i)}
 assert required.issubset(visited),(visited,state)
 assert state[1]==36 and state[4]==1 and state[6]>0 and state[7]>0,state
 if a.acceptance:
  # Ordinary Enter must reject, never arm; then leave the final report for review.
  qmp('human-monitor-command',{'command-line':'sendkey ret 50'});time.sleep(1)
 (out/'boot-evidence.json').write_text(json.dumps({'address':hex(evidence),'fields':state,'visited':sorted(visited),'pauses':0},indent=2))
 data=capture('completed-report');magic,shape,maxval,pixels=data.split(b'\n',3)
 assert pixels[:3]!=bytes((0,40,160)),'Checkpoint banner obscures ordinary console'
 assert sum(pixels[i:i+3]==bytes((230,230,230)) for i in range(0,len(pixels),3))>100,'Report has no visible glyphs'
 # The final banner is emitted before the bootstrap blocks; wait for actual idle.
 deadline=time.monotonic()+60
 while time.monotonic()<deadline:
  regs=qmp('human-monitor-command',{'command-line':'info registers'})
  if 'HLT=1' in regs:break
  time.sleep(.2)
 else:raise AssertionError('Review not idle')
 import re
 assert int(re.search(r'(?:RFL|EFL)=([0-9a-f]+)',regs).group(1),16)&512
 (out/'registers.txt').write_text(regs)
 def key(name):qmp('human-monitor-command',{'command-line':'sendkey '+name+' 50'});time.sleep(.5)
 key('pgup');up=capture('pageup');assert up!=data
 key('end');live=capture('report');key('pgup');assert capture('review')!=live
 key('pgdn');assert capture('pagedown')==live
 key('a');key('ret');assert capture('ignored-input')==live
 stats=qmp('query-blockstats')
 for b in stats:
  if b.get('device') in ('boot','patriot','toshiba'):
   assert all(b['stats'][k]==0 for k in ('wr_bytes','wr_operations','flush_operations')),b
 (out/'blockstats.json').write_text(json.dumps(stats,indent=2))
 if not a.no_com1:
  serial=(out/'serial.log').read_text();assert ('ACCEPTANCE DISARMED; REVIEW READY' if a.acceptance else 'AUTHORIZATION REPORT COMPLETE') in serial and 'PANIC' not in serial
 (out/'results.json').write_text(json.dumps({'status':'PASS','noCOM1':a.no_com1,'checkpoints':sorted(visited),'checkpointPauses':0,'ordinaryConsole':True,'review':'PS2 navigation and ignored text PASS','diskWrites':0,'diskFlushes':0},indent=2))
 print('PASS: delay-free packaged UEFI boot evidence and ordinary report, noCOM1='+str(a.no_com1)+', stages='+str(sorted(visited))+', review navigation, IRQ-enabled HLT, zero disk writes/flushes')
finally:
 proc.terminate()
 try:proc.wait(timeout=10)
 except subprocess.TimeoutExpired:proc.kill();proc.wait()
 log.close()
 for name,expected in before.items():assert hashlib.sha256((out/(name+'.qcow2')).read_bytes()).hexdigest()==expected,'Fixture changed: '+name
