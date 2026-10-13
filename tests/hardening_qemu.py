"""Read-only CD boot and input regressions; no disk devices or passthrough."""
import argparse, json, shutil, socket, subprocess, time
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument('--qemu',required=True);p.add_argument('--iso',type=Path,required=True)
p.add_argument('--output',type=Path,required=True);p.add_argument('--ram',type=int,default=128)
p.add_argument('--regression',action='store_true');p.add_argument('--cpu',default='max')
p.add_argument('--uefi-code',type=Path);p.add_argument('--uefi-vars',type=Path)
a=p.parse_args()
if bool(a.uefi_code)!=bool(a.uefi_vars):p.error('Supply both UEFI code and variable template.')
a.output.mkdir(parents=True,exist_ok=True)
s=socket.socket();s.bind(('127.0.0.1',0));port=s.getsockname()[1];s.close()
serial=a.output/'serial.log'
cmd=[a.qemu,'-machine','q35','-accel','tcg','-cpu',a.cpu,'-m',str(a.ram)+'M','-smp','1','-cdrom',str(a.iso.resolve()),'-boot','d','-display','none','-serial','file:'+str(serial),'-no-reboot','-no-shutdown','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
if a.uefi_code:
 variables=a.output/'uefi-vars.fd'
 if variables.is_symlink() or variables.resolve()==a.uefi_vars.resolve():raise ValueError('Unsafe UEFI variable fixture path')
 shutil.copyfile(a.uefi_vars,variables)
 cmd+=['-drive','if=pflash,format=raw,readonly=on,file='+str(a.uefi_code.resolve()),'-drive','if=pflash,format=raw,file='+str(variables.resolve())]
(a.output/'command.json').write_text(json.dumps(cmd,indent=2))
with (a.output/'qemu.log').open('w') as log:
 proc=subprocess.Popen(cmd,stdout=log,stderr=log)
 checks=[];sock=None
 try:
  deadline=time.monotonic()+20
  while time.monotonic()<deadline:
   try:sock=socket.create_connection(('127.0.0.1',port),.2);break
   except OSError:
    if proc.poll() is not None:raise RuntimeError((a.output/'qemu.log').read_text())
    time.sleep(.05)
  if sock is None:raise TimeoutError('QMP connection')
  sock.settimeout(10);f=sock.makefile('rwb');f.readline()
  def qmp(name,args=None):
   f.write((json.dumps({'execute':name,'arguments':args or {}})+'\n').encode());f.flush()
   while True:
    line=f.readline()
    if not line:raise RuntimeError('QMP disconnected')
    result=json.loads(line)
    if 'error' in result:raise RuntimeError(result)
    if 'return' in result:return result['return']
  qmp('qmp_capabilities')
  def wait(marker,offset=0,timeout=150):
   end=time.monotonic()+timeout
   while time.monotonic()<end:
    text=serial.read_text(errors='replace') if serial.exists() else ''
    if 'PANIC:' in text or 'Unhandled kernel exception' in text:raise AssertionError(text[-5000:])
    if marker in text[offset:]:return text
    if proc.poll() is not None:raise RuntimeError('guest exited')
    time.sleep(.1)
   raise TimeoutError(marker)
  if a.regression:
   text=wait('Entering kernel idle loop.')
   for marker in ['PASS: hardening x87/MMX/SSE/AVX denied in Ring3','PASS: hardening repeated user-stack failure/retry','PASS: Phase8G eight real Ring3','PASS: Phase8D real blocked diagnostic worker cancellation']:
    assert marker in text,marker;checks.append(marker)
  else:
   wait('$ ')
   for command,marker in [('hardening','PASS: hardening native CF/DF/SYSRET and unprivileged admin denial.'),('hello','Hello from Seyrix userspace'),('filetest','Phase5B contents, pointers, descriptors, seeks, exhaustion and leaked-exit assertions passed'),('power status','Power synchronization candidates:'),('reboot --firmware','runtime variable services are not safely mapped.' if a.uefi_code else 'UEFI firmware setup requires UEFI boot.')]:
    offset=len(serial.read_text(errors='replace'))
    for c in command+'\n':
     key={' ':'spc','-':'minus','\n':'ret'}.get(c,c)
     qmp('human-monitor-command',{'command-line':'sendkey '+key+' 30'});time.sleep(.06)
    wait(marker,offset,30);wait('$ ',offset,30);checks.append(command)
  (a.output/'result.json').write_text(json.dumps({'status':'PASS','ramMiB':a.ram,'cpu':a.cpu,'firmware':'UEFI' if a.uefi_code else 'BIOS','checks':checks,'physicalStorageTouched':False},indent=2))
  print('PASS: hardening QEMU',a.ram,a.cpu,'regression' if a.regression else 'ordinary',flush=True)
 except Exception as e:
  (a.output/'result.json').write_text(json.dumps({'status':'FAIL','error':str(e),'checks':checks},indent=2));raise
 finally:
  if sock:sock.close()
  proc.terminate()
  try:proc.wait(timeout=5)
  except subprocess.TimeoutExpired:proc.kill();proc.wait()
