"""Prove framebuffer completion with QEMU's COM1 device removed."""
import json, socket, subprocess, sys, time
from pathlib import Path
qemu, iso, reference, output = sys.argv[1:]
ref = Path(reference).read_bytes()
with socket.socket() as reserve:
    reserve.bind(('127.0.0.1',0)); port=reserve.getsockname()[1]
args=[qemu,'-machine','q35','-accel','tcg','-m','128M','-smp','1','-cdrom',iso,'-boot','d','-display','none','-serial','none','-monitor','none','-no-reboot','-no-shutdown','-qmp',f'tcp:127.0.0.1:{port},server=on,wait=off']
Path(output+'.command.json').write_text(json.dumps(args,indent=2))
with open(output+'.qemu.log','w') as err:
    proc=subprocess.Popen(args,stderr=err,stdout=err)
    try:
        deadline=time.monotonic()+120
        while True:
            try:
                sock=socket.create_connection(('127.0.0.1',port),timeout=2); break
            except OSError:
                if proc.poll() is not None or time.monotonic()>deadline: raise RuntimeError('QEMU did not start')
                time.sleep(.1)
        with sock:
            sock.settimeout(10)
            stream=sock.makefile('rwb',buffering=0)
            json.loads(stream.readline())
            def request(name,arguments=None):
                data={'execute':name}
                if arguments: data['arguments']=arguments
                stream.write((json.dumps(data)+'\n').encode())
                while True:
                    response=json.loads(stream.readline())
                    if 'error' in response: raise RuntimeError(response)
                    if 'return' in response: return response['return']
            request('qmp_capabilities')
            while time.monotonic()<deadline:
                request('screendump',{'filename':str(Path(output).resolve())})
                if Path(output).read_bytes()==ref:
                    print('PASS: absent COM1 boot reaches the complete Phase 4 framebuffer; screenshot matches verified serial boot.')
                    break
                if proc.poll() is not None: raise RuntimeError('QEMU exited early')
                time.sleep(2)
            else: raise RuntimeError('Absent COM1 did not reach the expected final framebuffer in 120 seconds')
    finally:
        proc.terminate()
        try: proc.wait(timeout=10)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait()
