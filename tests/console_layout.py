"""Compare saved console diagnostic ELFs and compiler renderer output."""
import hashlib, json, re, struct, sys
from pathlib import Path
root=Path(sys.argv[1])
def layout(path):
    data=path.read_bytes(); entry,=struct.unpack_from('<Q',data,24)
    phoff,=struct.unpack_from('<Q',data,32); size,count=struct.unpack_from('<HH',data,54)
    loads=[struct.unpack_from('<IIQQQQQQ',data,phoff+i*size) for i in range(count)]
    return {'elf':str(path.resolve()),'sha256':hashlib.sha256(data).hexdigest(),'entry':entry,
            'loadMemoryBytes':sum(p[6] for p in loads if p[0]==1),
            'loads':[{'flags':p[1],'virtual':p[3],'physical':p[4],'fileBytes':p[5],'memoryBytes':p[6],'alignment':p[7]} for p in loads if p[0]==1]}
report={'builds':[layout(p) for p in sorted(root.glob('console-*.elf'))],
        'compiler':'same configured clang; target x86_64-unknown-none-elf, -O2, freestanding, kernel code model, no red zone, general registers only',
        'minimalDifferences':'mode 1 adds only readiness halt code; no early framebuffer fills/delays, no trace counters, no extra validation or serial output, no console state mutation',
        'traceDifferences':'modes 6..8 add RAM evidence, page walks, framebuffer reads, foreground readback and counters; these change timing and ELF/BSS/page allocations'}
old=root.parent/'physical-startup-framebuffer/startup-24-shell-ready.elf'
if old.exists(): report['previousEarlyFramebufferBuild']=layout(old)
def body(mode,name):
    asm=(root/f'framebuffer-mode-{mode}.s').read_text()
    match=re.search(r'^'+name+r':.*?^\.Lfunc_end\d+:',asm,re.M|re.S)
    assert match,name
    return '\n'.join(line.split('#',1)[0].strip() for line in match[0].splitlines() if line.split('#',1)[0].strip())
report['ordinaryVsMinimalRendererAssembly']={}
for name in ('framebuffer_console_put','framebuffer_console_clear'):
    ordinary,minimal=body(0,name),body(1,name)
    assert ordinary==minimal, f'Renderer assembly differs: {name}'
    report['ordinaryVsMinimalRendererAssembly'][name]={'identical':True,'sha256':hashlib.sha256(ordinary.encode()).hexdigest()}
(root/'layout-comparison.json').write_text(json.dumps(report,indent=2))
print('PASS: ordinary and untouched-freeze renderer assembly identical; ELF layouts recorded')
