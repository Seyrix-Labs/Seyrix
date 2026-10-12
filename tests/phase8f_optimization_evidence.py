"""Reconcile tested workspace payloads; never access physical device paths."""
import hashlib,json,shutil
from pathlib import Path
root=Path(__file__).resolve().parents[1]
build=root/'build'
out=build/'verification/phase8f-optimization'
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def result(directory,ram):
    p=build/'verification'/directory/f'ram-{ram}-result.json'
    d=json.loads(p.read_text());assert d['status']=='PASS',(p,d.get('error'))
    assert d['counts']['PMM baseline']==d['counts']['PMM final']
    return {'path':str(p.relative_to(root)),'sha256':digest(p),'ramMiB':ram,'PMM':d['counts']['PMM final']}
checks=[result('phase8f-optimizationverified',r) for r in [64,128,256]]
checks += [result('phase8f-optimization-ordinary',r) for r in [64,128,256]]
checks += [result('phase8f-optimization-loaded',128)]
focused=json.loads((out/'focused-host-results.json').read_text())
assert all(c['status']=='PASS' for c in focused)
for name in ['seyrix-kernel.elf','initramfs.sxr','graphicsdemo.elf','seyrix.iso']:
    assert digest(build/name)==digest(build/'verification/phase8f-optimization-ordinary'/name),(name,'final tested payload mismatch')
serial=(out/'scheduler-regression-serial.log').read_text()
for marker in ['PASS: Live general register sentinels across asynchronous preemption.',
               'PASS: CPU-bound PIT preemption, nested preemption disable, monotonic time.',
               'PASS: Scheduler idle HLT and timer wake.','Phase 3 complete.']:
    assert marker in serial,marker
usb=[]
for suffix in ['128-optimization','128-MSI-optimization','128-MSIX-optimization','128-Both-hub1-hotplug-optimization','128-usbdisk-optimization']:
    p=build/'verification'/f'phase6a-usb-{suffix}-counts.json'
    d=json.loads(p.read_text());assert d['PMM baseline']==d['PMM final'],(p,d)
    usb.append({'path':str(p.relative_to(root)),'sha256':digest(p)})
payload=[]
for name in ['seyrix-kernel.elf','graphicsdemo.elf','initramfs.sxr','seyrix.iso','seyrix-usb.img']:
    source=build/name;destination=out/'physical-payload'/name
    destination.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(source,destination)
    payload.append({'path':str(source.relative_to(root)),'bytes':source.stat().st_size,'sha256':digest(source)})
sources=[]
for folder in ['kernel','userland','scripts','tests']:
    for p in sorted((root/folder).rglob('*')):
        if p.is_file() and p.suffix in ['.c','.h','.S','.ld','.ps1','.py']:
            sources.append({'path':str(p.relative_to(root)),'sha256':digest(p)})
(out/'source-sha256.json').write_text(json.dumps(sources,indent=2))
before=out/'before/seyrix-usb.img'
assert digest(before)=='64E7DE057BD297CA7A45C43A9DA80321299C851F7F655EEAF0A9AA9540AB60BB'
manifest={'phase':'8F','qemuAcceptance':'PASS','physicalLatencyAcceptance':'PENDING',
          'physicalGraphicsFunctionality':'User confirmed before this optimization',
          'physicalLatencyTargetsAchieved':False,'storagePolicyChanged':False,'physicalDiskWritten':False,
          'fullHistoricalRegressionRerun':False,'clockInQemu':'PIT fallback; p50/p95 unresolved',
          'schedulerSimulation':{'ordinaryWakeTicks':4,'eventWakeTicks':1,'normalQuantumTicks':4},
          'previousImageSHA256':digest(before),'payload':payload,'checks':checks,'focusedHost':focused,'usbChecks':usb}
manifest['retainedFailureNotes']=[
    'Initial load check used a stale independent demo; final loaded fixture passed.',
    'Initial matrix rebuild met an ISO held by concurrent QEMU; sequential verified matrix passed.',
    'Initial tail archive inspection omitted Phase8F for a valid 14-record image; corrected final reconciliation passed without rebuilding the image.']
(out/'acceptance.json').write_text(json.dumps(manifest,indent=2))
print('PASS: final image payload matches ordinary 64/128/256 MiB QEMU-tested bytes; manifest reconciles focused/scheduler/graphics/USB evidence')
