"""Host model only: production 4KiB engine/block/AHCI code, no hardware I/O."""
import argparse,json,pathlib,subprocess,sys
p=argparse.ArgumentParser();p.add_argument('--library',required=True);p.add_argument('--out',required=True);a=p.parse_args()
cases=('success','write-timeout','flush-timeout','write-error-FIS','flush-error-FIS','short-write-DMA','readback-error-FIS','last-byte-mismatch','identity-change-before-write','controller-change-before-write','registry-id-change','invalid-GPT-after-approval','duplicate-identity-after-approval','baseline-change-after-approval','valid-layout-change-after-approval','expired-before-first-write')
results=[]
for irq in (1,2,4):
    for index,case in enumerate(cases):
        code='import ctypes,sys; d=ctypes.CDLL(sys.argv[1]); f=d.patriot_4k_success_contract; f.argtypes=[ctypes.c_uint,ctypes.c_uint]; n=f(int(sys.argv[2]),int(sys.argv[3])); assert n==0, f"production 4KiB chain failed at C line {n}"'
        subprocess.run([sys.executable,'-c',code,a.library,str(index),str(irq)],check=True)
        results.append({'case':case,'irqMode':irq,'result':'PASS','transport':'production engine/block/AHCI with host MMIO/DMA/IRQ/media model','toshibaPresent':True,'protectedDataIo':0,'physicalExecution':False})
        print(f'PASS: host integration {case}, IRQ mode {irq}',flush=True)
out=pathlib.Path(a.out);out.parent.mkdir(parents=True,exist_ok=True);out.write_text(json.dumps(results,indent=2)+'\n')
print('PASS: 48 run-bound host-model cases; physical write/flush/readback NOT RUN',flush=True)
