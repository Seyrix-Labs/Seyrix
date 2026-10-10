import argparse,json,pathlib,shutil,socket,subprocess,tempfile,time
p=argparse.ArgumentParser();p.add_argument('--qemu',required=True);p.add_argument('--iso',required=True);p.add_argument('--code');p.add_argument('--vars');p.add_argument('--usb-status',action='store_true');p.add_argument('--storage-status',action='store_true');a=p.parse_args()
def port():
 s=socket.socket();s.bind(('127.0.0.1',0));v=s.getsockname()[1];s.close();return v
def run(uefi,command,event,expect=None):
 d=pathlib.Path(tempfile.mkdtemp(prefix='seyrix-7e-'));q=port();serial=d/'serial.log'
 cmd=[a.qemu,'-machine','q35','-accel','tcg','-m','256M','-smp','1','-display','none','-monitor','none','-no-shutdown','-serial','file:'+str(serial),'-qmp',f'tcp:127.0.0.1:{q},server=on,wait=off']
 if a.usb_status:cmd += ['-device','qemu-xhci,id=bootusb','-drive','if=none,id=boot,format=raw,readonly=on,file='+a.iso,'-device','usb-storage,drive=boot,bus=bootusb.0,bootindex=1']
 else:cmd += ['-cdrom',a.iso,'-boot','d']
 if a.storage_status:
  disks=[]
  for name in ('nvme','sata','usb','virtio'):
   image=d/(name+'.img');image.write_bytes(b'');image.open('r+b').truncate(16*1024*1024);disks.append(image)
  cmd += ['-device','nvme,id=nvme0,serial=PHASE7E','-drive',f'if=none,id=nd,format=raw,file={disks[0]}','-device','nvme-ns,drive=nd,bus=nvme0,nsid=1',
          '-drive',f'if=none,id=sd,format=raw,file={disks[1]}','-device','ide-hd,drive=sd,bus=ide.1',
          '-device','qemu-xhci,id=xhci','-drive',f'if=none,id=ud,format=raw,file={disks[2]}','-device','usb-storage,drive=ud,bus=xhci.0,port=2',
          '-drive',f'if=none,id=vd,format=raw,file={disks[3]}','-device','virtio-blk-pci,disable-legacy=on,drive=vd']
 if uefi:
  v=d/'vars.fd';shutil.copyfile(a.vars,v);cmd += ['-drive','if=pflash,format=raw,readonly=on,file='+a.code,'-drive','if=pflash,format=raw,file='+str(v)]
 proc=subprocess.Popen(cmd,stderr=subprocess.PIPE);sock=None
 try:
  end=time.time()+50
  while time.time()<end:
   try:sock=socket.create_connection(('127.0.0.1',q),.2);break
   except OSError:
    if proc.poll() is not None:raise AssertionError(proc.stderr.read().decode())
  sock.settimeout(1);f=sock.makefile('rwb',buffering=0);json.loads(f.readline());f.write(b'{"execute":"qmp_capabilities"}\n');json.loads(f.readline());sock.settimeout(.2)
  while time.time()<end and ('$ ' not in serial.read_text(errors='ignore') if serial.exists() else True):time.sleep(.1)
  text=serial.read_text(errors='ignore');assert '$ ' in text and 'PANIC' not in text,text
  keys={' ':'spc','-':'minus','\n':'ret'}
  for c in command+'\n':
   key=keys.get(c,c);f.write((json.dumps({'execute':'send-key','arguments':{'keys':[{'type':'qcode','data':key}]}})+'\n').encode());json.loads(f.readline());time.sleep(.025)
  seen=False
  while time.time()<end:
   if expect:
    if serial.exists() and expect in serial.read_text(errors='ignore'):seen=True;break
    time.sleep(.1);continue
   try:line=f.readline()
   except (TimeoutError,OSError):line=b''
   if line and json.loads(line).get('event')==event:seen=True;break
  assert seen,(uefi,command,event,serial.read_text(errors='ignore'))
  return serial.read_text(errors='ignore')
 finally:
  if proc.poll() is None:
   try:
    if sock:sock.sendall(b'{"execute":"quit"}\n')
   except OSError:pass
   proc.wait(timeout=5)
  shutil.rmtree(d,ignore_errors=True)
if a.usb_status:
 text=run(True,'power status','X-NOT-AN-EVENT','Power synchronization candidates:')
 assert 'device=usb0' in text and 'driver=USB BOT' in text and 'dirty=no' in text and 'outstanding=0' in text and 'disposition=skip-read-only' in text,text
 print('PASS: packaged USB image booted through UEFI removable media and reported USB BOT read-only, clean and with zero outstanding writes.')
 raise SystemExit(0)
if a.storage_status:
 text=run(True,'power status','X-NOT-AN-EVENT','Power synchronization candidates:')
 for marker in ('driver=NVMe','driver=AHCI','driver=USB BOT','driver=VirtIO Block'):
  assert marker in text,(marker,text)
 assert text.count('disposition=skip-clean')>=4,text
 assert 'dirty=no' in text and 'outstanding=0' in text and 'uncertain-write=no' in text,text
 print('PASS: UEFI writable NVMe/AHCI/USB/VirtIO inventory reports clean generations, zero outstanding writes and skip-clean disposition.')
 raise SystemExit(0)
for u in (False,True):
 run(u,'power status','X-NOT-AN-EVENT','UEFI runtime: unavailable')
 run(u,'reboot','RESET')
 run(u,'shutdown','SHUTDOWN')
run(False,'reboot --firmware','X-NOT-AN-EVENT','UEFI firmware setup requires UEFI boot.')
run(True,'reboot --firmware','X-NOT-AN-EVENT','runtime variable services are not safely mapped.')
print('PASS: BIOS/UEFI status, ACPI reset/shutdown QMP events, explicit firmware-setup refusal.')
