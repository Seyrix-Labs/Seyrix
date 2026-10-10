"""Non-destructive repeated boot matrix. Read-only media; shell stdin and command proof."""
import argparse
import hashlib
import json
import pathlib
import shutil
import socket
import struct
import subprocess
import time

p = argparse.ArgumentParser()
p.add_argument('--qemu', required=True)
p.add_argument('--iso', required=True)
p.add_argument('--image', required=True)
p.add_argument('--kernel', required=True)
p.add_argument('--code', required=True)
p.add_argument('--vars', required=True)
p.add_argument('--out', required=True)
p.add_argument('--iterations', type=int, default=2)
p.add_argument('--single', action='store_true')
p.add_argument('--no-framebuffer', action='store_true')
p.add_argument('--expect', default='')
a = p.parse_args()
assert a.iterations > 0
out = pathlib.Path(a.out).resolve()
out.mkdir(parents=True, exist_ok=True)

def symbol(name):
    elf = pathlib.Path(a.kernel).read_bytes()
    header = struct.unpack_from('<16sHHIQQQIHHHHHH', elf)
    sections = [struct.unpack_from('<IIQQQQIIQQ', elf, header[6]+i*header[11]) for i in range(header[12])]
    for section in sections:
        if section[1] != 2:
            continue
        names = sections[section[6]]
        strings = elf[names[4]:names[4]+names[5]]
        for at in range(section[4], section[4]+section[5], section[9]):
            index, _, _, _, value, _ = struct.unpack_from('<IBBHQQ', elf, at)
            if strings[index:].split(b'\0')[0] == name.encode():
                return value
    raise AssertionError('Missing symbol '+name)

evidence = symbol('boot_evidence')
media = [pathlib.Path(a.iso), pathlib.Path(a.image)]
before = {str(f): hashlib.sha256(f.read_bytes()).hexdigest() for f in media}

def run(index, firmware, ram, devices, usb_image=False, no_serial=False):
    directory = out / f'{index:03d}-{firmware}-{ram}-{devices}-usb{int(usb_image)}-serial{int(not no_serial)}'
    directory.mkdir(exist_ok=True)
    serial = directory/'serial.log'
    if serial.exists():
        serial.unlink()
    with socket.socket() as reservation:
        reservation.bind(('127.0.0.1', 0))
        port = reservation.getsockname()[1]
    command = [a.qemu, '-machine', 'q35', '-accel', 'tcg', '-m', str(ram)+'M', '-smp', '1',
               '-display', 'none', '-no-reboot', '-no-shutdown', '-monitor', 'none',
               '-serial', 'none' if no_serial else 'file:'+str(serial),
               '-qmp', f'tcp:127.0.0.1:{port},server=on,wait=off']
    if firmware == 'uefi':
        shutil.copyfile(a.vars, directory/'vars.fd')
        command += ['-drive', f'if=pflash,format=raw,readonly=on,file={a.code}',
                    '-drive', f'if=pflash,format=raw,file={directory / "vars.fd"}']
    if usb_image:
        command += ['-device', 'qemu-xhci,id=xhci', '-drive', f'if=none,id=boot,format=raw,readonly=on,file={a.image}',
                    '-device', 'usb-storage,drive=boot,bus=xhci.0,bootindex=1']
    else:
        command += ['-drive', f'if=none,id=boot,format=raw,media=cdrom,readonly=on,file={a.iso}',
                    '-device', 'ide-cd,drive=boot,bus=ide.0,bootindex=1']
    if devices in ('all', 'ahci', 'nvme'):
        disk = directory/'fixture.img'
        with disk.open('wb') as stream:
            stream.truncate(16*1024*1024)
        if devices in ('all', 'nvme'):
            command += ['-drive', f'if=none,id=nd,format=raw,readonly=on,file={disk}', '-device', 'nvme,drive=nd,serial=SEYRIX7F']
        if devices in ('all', 'ahci'):
            command += ['-drive', f'if=none,id=sd,format=raw,snapshot=on,file={disk}', '-device', 'ide-hd,drive=sd,bus=ide.1']
    if devices == 'all' or a.expect:
        if not usb_image:
            command += ['-device', 'qemu-xhci,id=xhci']
        command += ['-device', 'usb-kbd,id=test-keyboard,bus=xhci.0']
    result = {'firmware': firmware, 'ramMiB': ram, 'devices': devices, 'usbImage': usb_image, 'serial': not no_serial}
    log = (directory/'qemu.log').open('w')
    process = subprocess.Popen(command, stdout=log, stderr=log)
    connection = None
    started = time.monotonic()
    try:
        deadline = started+75
        while time.monotonic() < deadline:
            try:
                connection = socket.create_connection(('127.0.0.1', port), .5)
                break
            except OSError:
                assert process.poll() is None, 'QEMU exited; inspect qemu.log'
                time.sleep(.1)
        assert connection is not None, 'QMP connection timeout'
        connection.settimeout(5)
        stream = connection.makefile('rwb', buffering=0)
        stream.readline()
        def qmp(name, arguments=None):
            stream.write((json.dumps({'execute': name, 'arguments': arguments or {}})+'\n').encode())
            while True:
                reply = json.loads(stream.readline())
                assert 'error' not in reply, reply
                if 'return' in reply:
                    return reply['return']
        qmp('qmp_capabilities')
        def state():
            import re
            data = qmp('human-monitor-command', {'command-line': f'x /8gx 0x{evidence:x}'})
            values = []
            for line in data.splitlines():
                if ':' in line:
                    values += [int(v, 16) for v in re.findall(r'0x[0-9a-fA-F]+', line.split(':', 1)[1])]
            return values
        history = []
        while time.monotonic() < deadline:
            assert process.poll() is None, 'QEMU exited during boot'
            values = state()
            if len(values) == 8 and values[0] == 0x5345595249583746:
                if not history or history[-1] != values:
                    history.append(values)
                if values[5] & (1 << 25):
                    break
            time.sleep(.1)
        else:
            raise AssertionError('Shell readiness timeout; last evidence='+repr(history[-1:] ))
        text = serial.read_text(errors='replace') if serial.exists() else ''
        if not no_serial:
            assert '$ ' in text and 'BOOT shell done' in text, 'No user-space prompt/stdin proof'
            assert 'PANIC' not in text and 'Unhandled kernel exception' not in text
            if a.expect:
                assert a.expect in text, 'Missing injected failure diagnostic: '+a.expect
        # Exercise actual input, syscall, scheduling, and IRQ delivery.
        if a.expect:
            # QEMU directs synthetic keys to its most recently attached keyboard.
            # Retire the deliberately failed USB keyboard to exercise PS/2 fallback.
            qmp('device_del', {'id': 'test-keyboard'})
            time.sleep(1)
        qmp('screendump', {'filename': str(directory/'ready.ppm')})
        if devices != 'all' and not usb_image and not a.expect and not a.no_framebuffer:
            # Legacy welcome layout: catch direct checkpoint stores that bypass
            # the TTY renderer cache, rather than accepting RAM readiness alone.
            _, shape, _, pixels = (directory/'ready.ppm').read_bytes().split(b'\n', 3)
            width, height = map(int, shape.split())
            assert width > 4 and height > 96
            assert pixels[:3] == bytes((0, 0, 0)), 'Welcome background damaged'
            assert pixels[6:9] == bytes((230, 230, 230)), 'Welcome glyph damaged by checkpoint overlay'
        for key in ['p','o','w','e','r','spc','s','t','a','t','u','s','ret']:
            qmp('send-key', {'keys': [{'type': 'qcode', 'data': key}], 'hold-time': 20})
            time.sleep(.045)
        deadline = time.monotonic()+10
        if not no_serial:
            while time.monotonic() < deadline:
                text = serial.read_text(errors='replace')
                if 'Power synchronization candidates:' in text:
                    break
                time.sleep(.1)
            else:
                raise AssertionError('Shell power status command did not execute')
        else:
            time.sleep(1)
            qmp('screendump', {'filename': str(directory/'status.ppm')})
            assert (directory/'status.ppm').read_bytes() != (directory/'ready.ppm').read_bytes(), 'No visible response to input without COM1'
        stats = qmp('query-blockstats')
        for device in stats:
            assert all(device['stats'][k] == 0 for k in ('wr_bytes', 'wr_operations', 'flush_operations')), device
        (directory/'blockstats.json').write_text(json.dumps(stats, indent=2))
        (directory/'evidence.json').write_text(json.dumps(history, indent=2))
        # Required completed core stages; unavailable framebuffer is explicitly distinct.
        required = [1,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,24,25,26,27]
        assert all(values[5] & (1 << stage) for stage in required), values
        if a.no_framebuffer:
            assert values[6] & (1 << 2) and not values[5] & (1 << 2), values
        else:
            assert values[5] & (1 << 2), values
        result.update(status='PASS', elapsedSeconds=round(time.monotonic()-started, 3), evidence=values, writes=0, flushes=0)
    except Exception as error:
        result.update(status='FAIL', error=str(error))
    finally:
        if process.poll() is None:
            process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        if connection:
            connection.close()
        log.close()
    (directory/'result.json').write_text(json.dumps(result, indent=2))
    print(result['status'], directory.name, result.get('error', ''), flush=True)
    return result

matrix = [('bios',64,'none',False,False), ('bios',128,'ahci',False,False),
          ('bios',256,'nvme',False,False), ('bios',512,'all',False,False),
          ('uefi',128,'none',False,False), ('uefi',256,'ahci',False,False),
          ('uefi',512,'nvme',False,False), ('uefi',256,'all',False,False),
          ('uefi',256,'none',True,False), ('uefi',256,'none',True,True)]
if a.single:
    matrix = [('bios',128,'all',False,False)]
results = []
for iteration in range(a.iterations):
    for case in matrix:
        results.append(run(len(results)+1, *case))
after = {str(f): hashlib.sha256(f.read_bytes()).hexdigest() for f in media}
assert before == after, 'Packaged media changed'
summary = {'successfulBoots': sum(r['status']=='PASS' for r in results),
           'failedBoots': sum(r['status']=='FAIL' for r in results), 'iterations': a.iterations,
           'mediaSHA256': after, 'results': results}
(out/'results.json').write_text(json.dumps(summary, indent=2))
print(f"Boots: {summary['successfulBoots']} successful, {summary['failedBoots']} failed")
raise SystemExit(bool(summary['failedBoots']))
