import json, re, socket, subprocess, sys, time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
qemu, ram, name=sys.argv[1], int(sys.argv[2]), sys.argv[3]
ordinary=len(sys.argv)>4 and sys.argv[4]=='ordinary'
latency_compare=len(sys.argv)>5 and sys.argv[5]=='latency'
latency_load=len(sys.argv)>5 and sys.argv[5]=='load'
out=root/'build/verification'/name
out.mkdir(parents=True,exist_ok=True)
serial=out/f'ram-{ram}-serial.log'
serial.unlink(missing_ok=True)
listener=socket.socket(); listener.bind(('127.0.0.1',0)); port=listener.getsockname()[1]; listener.close()
args=[qemu,'-machine','q35,i8042=off','-accel','tcg','-m',str(ram),'-smp','1','-cdrom',str(root/'build/seyrix.iso'),'-boot','d','-display','none','-serial',f'file:{serial}','-no-reboot','-no-shutdown','-device','qemu-xhci,id=xhci','-device','usb-kbd,id=keys,bus=xhci.0,port=1','-device','usb-mouse,id=mouse,bus=xhci.0,port=2','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
log=open(out/f'ram-{ram}-stderr.log','w'); proc=subprocess.Popen(args,stdout=log,stderr=log)
result={'status':'RUNNING','ramMiB':ram,'command':args,'pid':proc.pid,'visual':[],'forcedTerminationFixture':not ordinary}
def text(): return serial.read_text(errors='replace') if serial.exists() else ''
def wait(marker,count=1):
 deadline=time.monotonic()+90
 while time.monotonic()<deadline:
  s=text()
  assert not re.search(r'PANIC|Unhandled kernel exception',s),s[-2000:]
  if s.count(marker)>=count: return
  time.sleep(.1)
 raise AssertionError(f'timeout {marker} count={count}\n{text()[-2000:]}')
try:
 deadline=time.monotonic()+20
 while True:
  try: sock=socket.create_connection(('127.0.0.1',port),timeout=5); break
  except OSError:
   assert time.monotonic()<deadline; time.sleep(.1)
 stream=sock.makefile('rwb',buffering=0); stream.readline()
 def cmd(execute,arguments=None):
  message={'execute':execute}
  if arguments is not None: message['arguments']=arguments
  stream.write(json.dumps(message).encode()+b'\n')
  while True:
   r=json.loads(stream.readline())
   if 'event' in r: continue
   assert 'error' not in r,r
   return r.get('return')
 cmd('qmp_capabilities')
 def key(k):
  cmd('human-monitor-command',{'command-line':f'sendkey {k} 30'}); time.sleep(.07)
 def type_line(line):
  for c in line+'\n': key({' ':'spc','\n':'ret','/':'slash'}.get(c,c))
 def screen(label):
  time.sleep(.25)
  path=out/f'ram-{ram}-{label}.ppm'
  cmd('screendump',{'filename':str(path)})
  data=path.read_bytes(); magic,dimensions,maximum,pixels=data.split(b'\n',3)
  assert magic==b'P6' and maximum==b'255',(magic,maximum)
  w,h=map(int,dimensions.split()); assert len(pixels)==w*h*3
  def pixel(x,y): return tuple(pixels[3*(y*w+x):3*(y*w+x)+3])
  return w,h,pixel,path
 def check(label,samples):
  w,h,pixel,path=screen(label)
  for x,y,color in samples: assert pixel(x,y)==color,(label,x,y,pixel(x,y),color)
  result['visual'].append({'frame':path.name,'samples':samples,'width':w,'height':h})
  return w,h

 def terminal(label,**flags):
  w,h,pixel,path=screen(label)
  data=path.read_bytes().split(b'\n',3)[3]
  colors=set(zip(data[0::3],data[1::3],data[2::3]))
  assert colors <= {(0,0,0),(230,230,230),(255,255,255)},(label,colors)
  assert data.count(bytes([230,230,230]))>1000,(label,'missing terminal glyph pixels')
  font=[4,15,20,14,5,30,4]
  rows=[]
  for row in range(h//16):
   valid=True
   for y in range(16):
    for x in range(12):
     ink=y<14 and x<10 and font[y//2]&(1<<(4-x//2))
     if pixel(x,row*16+y)!=((230,230,230) if ink else (0,0,0)):
      valid=False; break
    if not valid: break
   if valid: rows.append(row)
  assert rows,(label,'no exact dollar prompt glyph')
  result['visual'].append({'frame':path.name,'terminalGlyphRows':rows,'terminalPixelColors':sorted(colors),**flags})
 wait('$ '); wait('HID boot mouse configured'); wait('HID boot keyboard configured')
 prompts=text().count('$ '); ready=0; releases=0
 for session in range(3):
  invocation='graphicsdemo waitany latencyload' if session==0 and latency_load else 'graphicsdemo waitany' if session==0 else 'graphicsdemo latencybaseline' if latency_compare and session==1 else 'graphicsdemo latency' if latency_compare and session==2 else 'graphicsdemo'
  type_line(invocation); ready+=1; wait('USER: Phase8F graphics ready',ready)
  w,h,pixel,path=screen(f'session-{session}-initial')
  cx,cy=w//2,h//2
  check(f'session-{session}-drawing',[(10,10,(24,48,72)),(40,40,(255,64,64)),(230,60,(64,255,64)),(70,180,(64,128,255)),(cx+1,cy+1,(255,255,255))])
  if session==0:
   wait('Phase8F combined wait registered')
  cmd('input-send-event',{'events':[{'type':'rel','data':{'axis':'x','value':40}},{'type':'rel','data':{'axis':'y','value':20}}]})
  check(f'session-{session}-moved',[(cx+41,cy+21,(255,255,255)),(cx+1,cy+1,(24,48,72))])
  wait('USER: Phase8F demo consumed first mouse movement',session+1)
  if session==0:
   wait('Phase8F combined graphics wake PASS')
   wait('Phase8F combined IPC wait registered')
   wait('Phase8F combined IPC wake PASS')
  for button in ['left','right','middle']:
   cmd('input-send-event',{'events':[{'type':'btn','data':{'button':button,'down':True}}]})
   check(f'session-{session}-{button}-down',[(cx+41,cy+21,(255,255,0))])
   cmd('input-send-event',{'events':[{'type':'btn','data':{'button':button,'down':False}}]})
   check(f'session-{session}-{button}-up',[(cx+41,cy+21,(255,255,255))])
  if session==0:
   wait('USER: Phase8F demo consumed first mouse button transition')
   # Disconnect while held must reset buttons and retire DMA before replug.
   cmd('input-send-event',{'events':[{'type':'btn','data':{'button':'left','down':True}}]})
   check('disconnect-held',[(cx+41,cy+21,(255,255,0))])
   cmd('device_del',{'id':'mouse'}); wait('device detached, slot and DMA retired')
   check('disconnect-released',[(cx+41,cy+21,(255,255,255))])
   wait('USER: Phase8F demo consumed device removal; continuing')
   cmd('device_add',{'driver':'usb-mouse','id':'mouse','bus':'xhci.0','port':'2'}); wait('HID boot mouse configured',2)
  key('c'); check(f'session-{session}-clipped',[(0,0,(255,0,255)),(7,3,(255,0,255)),(8,3,(24,48,72)),(7,4,(24,48,72))])
  key('q'); releases+=1; wait('Phase8F graphics released',releases); prompts+=1; wait('$ ',prompts)
  wait('USER: Phase8F demo exit reason: HID Q press',releases)
  terminal(f'session-{session}-terminal',terminalRestoration=True)
 type_line('graphicsdemo fault'); ready+=1; wait('USER: Phase8F graphics ready',ready); wait('Child status: 134'); prompts+=1; wait('$ ',prompts)
 terminal('fault-restored',faultTerminalRestoration=True)
 type_line('graphicsdemo force'); ready+=1; wait('USER: Phase8F graphics ready',ready); wait('Child status: 12' if ordinary else 'Child status: 125'); prompts+=1; wait('$ ',prompts)
 terminal('force-restored',forcedTerminalRestoration=not ordinary,ordinaryFixtureRejection=ordinary)
 # Lease reuse after both fault and forced cancellation.
 type_line('graphicsdemo'); ready+=1; wait('USER: Phase8F graphics ready',ready); key('q'); releases+=1; wait('Phase8F graphics released',releases); prompts+=1; wait('$ ',prompts)
 type_line('exit'); wait('Phase5C interactive session recovered.')
 counts={}
 for name in ['PMM baseline','PMM final','open handles final','shell status','process slots final','thread slots final','processes created','processes terminated','processes reaped','completed waits','user faults','invariant failures']:
  match=re.search(r'Phase5C '+name+r': 0x([0-9a-f]+)',text()); assert match,name; counts[name]=int(match[1],16)
 assert counts['PMM baseline']==counts['PMM final'],counts
 for name in ['open handles final','shell status','process slots final','invariant failures']: assert counts[name]==0,counts
 assert counts['thread slots final']==4,counts # terminal, keyboard, USB topology, idle-session accounting
 assert counts['processes created']==counts['processes terminated']==counts['processes reaped']==14,counts
 assert counts['completed waits']==13 and counts['user faults']==1,counts
 if latency_load:
  load=re.search(r'Phase8F latency CPU load progress: 0x([0-9a-f]+)',text())
  assert load and int(load[1],16)>0, 'CPU worker did not progress'
  result['cpuLoadProgress']=int(load[1],16)
 result['counts']=counts; result['status']='PASS'
 if latency_compare:
  metrics={}
  for label in ['presentations','submitted pixels','event age max ns','queue peak','render max ns','presentation max ns','frame max ns']:
   values=[int(v,16) for v in re.findall(r'Phase8F latency '+label+r': 0x([0-9a-f]+)',text())]
   assert len(values)>=3,(label,values)
   metrics[label]={'largeCursor':values[1],'smallCursor':values[2]}
  assert metrics['submitted pixels']['largeCursor']>metrics['submitted pixels']['smallCursor'],metrics
  result['latencyComparison']=metrics
  result['latencyLimitation']='Clock source logged per boot/lease. PIT loses masked time; TSC is calibrated software timing. Neither measures scanout. Includes startup and C clipping.'
  stage_rows=re.findall(r'Phase8F latency stage: 0x([0-9a-f]+)\s+Phase8F latency stage count: 0x([0-9a-f]+)\s+Phase8F latency stage p50 upper ns: 0x([0-9a-f]+)\s+Phase8F latency stage p95 upper ns: 0x([0-9a-f]+)\s+Phase8F latency stage max ns: 0x([0-9a-f]+)',text())
  result['stageSamples']=[dict(zip(['stage','count','p50UpperNs','p95UpperNs','maxNs'],map(lambda v:int(v,16),row))) for row in stage_rows]
  result['tscHz']=[int(v,16) for v in re.findall(r'Phase8F latency TSC Hz: 0x([0-9a-f]+)',text())]
 (out/f'ram-{ram}-registers.log').write_text(cmd('human-monitor-command',{'command-line':'info registers'}))
 print(f'PASS: Phase8F Ring3 graphics/mouse/buttons/keyboard/disconnect/fault/reuse/pixels/recovery {ram} MiB; '+('ordinary fixture rejection' if ordinary else 'forced cancellation'))
except BaseException as e:
 result['status']='FAIL'; result['error']=str(e); raise
finally:
 proc.terminate()
 try: proc.wait(timeout=10)
 except subprocess.TimeoutExpired: proc.kill(); proc.wait()
 result['qemuHostExit']=proc.returncode
 (out/f'ram-{ram}-result.json').write_text(json.dumps(result,indent=2)); log.close()
