"""UEFI raw USB probe: inspect actual displayed pixels, with COM1 removed."""
import json, re, socket, subprocess, sys, time
from pathlib import Path

qemu, firmware, variables, image, folder, stage, rgb, *failure = sys.argv[1:]
folder = Path(folder).resolve()
folder.mkdir(parents=True, exist_ok=True)
stage = int(stage)
color = bytes(map(int, rgb.split(',')))
with socket.socket() as reservation:
    reservation.bind(('127.0.0.1', 0))
    port = reservation.getsockname()[1]
args = [qemu, '-machine', 'q35', '-accel', 'tcg', '-m', '128M', '-smp', '1',
        '-display', 'none', '-serial', 'none', '-monitor', 'none', '-no-reboot', '-no-shutdown',
        '-drive', f'if=pflash,format=raw,readonly=on,file={firmware}',
        '-drive', f'if=pflash,format=raw,file={variables}',
        '-drive', f'if=none,id=bootdisk,format=raw,snapshot=on,file={image}',
        '-device', 'qemu-xhci,id=xhci', '-device',
        'usb-storage,bus=xhci.0,drive=bootdisk,removable=on,bootindex=1',
        '-qmp', f'tcp:127.0.0.1:{port},server=on,wait=off']
(folder / 'command.json').write_text(json.dumps(args, indent=2))
with (folder / 'qemu.log').open('w') as log:
    process = subprocess.Popen(args, stdout=log, stderr=log,
                               creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    try:
        deadline = time.monotonic() + 60
        while True:
            try:
                connection = socket.create_connection(('127.0.0.1', port), timeout=2)
                break
            except OSError:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError('QEMU did not start')
                time.sleep(.1)
        with connection:
            connection.settimeout(5)
            stream = connection.makefile('rwb', buffering=0)
            json.loads(stream.readline())

            def request(name, arguments=None):
                message = {'execute': name}
                if arguments:
                    message['arguments'] = arguments
                stream.write((json.dumps(message) + '\n').encode())
                for _ in range(32):
                    reply = json.loads(stream.readline())
                    if 'error' in reply:
                        raise RuntimeError(reply)
                    if 'return' in reply:
                        return reply['return']
                raise RuntimeError('QMP response bound')

            request('qmp_capabilities')
            screenshot = folder / 'framebuffer.ppm'
            while time.monotonic() < deadline:
                request('screendump', {'filename': str(screenshot)})
                magic, dimensions, maximum, pixels = screenshot.read_bytes().split(b'\n', 3)
                assert magic == b'P6' and maximum == b'255'
                width, height = map(int, dimensions.split())

                def pixel(x, y):
                    offset = (y * width + x) * 3
                    return pixels[offset:offset + 3]

                matches = pixel(width // 2, height - 2) == color
                if matches and (stage > 3 or failure):
                    matches = all(pixel((2*i+1)*width//22, height//8+height//32) ==
                                  (b'\xff\xff\xff' if i < stage else b'\0\0\0') for i in range(11))
                if matches and failure:
                    code = int(failure[0], 0)
                    matches = all(pixel((2*i+1)*width//64, height//4+height//32) ==
                                  (b'\xff\xff\xff' if code & (1 << (31-i)) else b'\0\0\0') for i in range(32))
                if matches:
                    # Verify a stable halted result, not a transient intermediate frame.
                    time.sleep(.2)
                    request('screendump', {'filename': str(screenshot)})
                    assert screenshot.read_bytes().split(b'\n', 3)[3] == pixels
                    if 'frozen' in failure:
                        registers = request('human-monitor-command', {'command-line': 'info registers'})
                        (folder / 'registers.txt').write_text(registers)
                        flags = re.search(r'(?:EFL|RFL)=([0-9a-fA-F]+)', registers)
                        assert 'HLT=1' in registers and flags and not (int(flags[1], 16) & 0x200), 'Checkpoint must halt with IF clear'
                    (folder / 'result.json').write_text(json.dumps({'status': 'PASS',
                        'stage': stage, 'rgb': list(color), 'failureCode': failure,
                        'serial': 'absent', 'physical': 'not validated'}, indent=2))
                    print(f'PASS: UEFI USB/no-COM1 displayed stage {stage}, RGB {list(color)}, failure {failure}')
                    break
                if process.poll() is not None:
                    raise RuntimeError('QEMU exited early')
                time.sleep(.2)
            else:
                (folder / 'registers.txt').write_text(str(request('human-monitor-command', {'command-line': 'info registers'})))
                raise RuntimeError('Expected framebuffer color/code not displayed in 60 seconds')
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)
