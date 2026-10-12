"""Bundle checked workspace artifacts; never open or write device paths."""
import hashlib,json,shutil
from pathlib import Path
root=Path(__file__).resolve().parents[1]
build=root/'build'
out=build/'verification/phase8f-latency'
def digest(path):
 return hashlib.sha256(path.read_bytes()).hexdigest().upper()
manifest={'phase':'8F','physicalLatencyStatus':'PENDING','storagePolicyChanged':False,
          'physicalDiskWritten':False,'payload':[],'checks':[]}
for name in ['seyrix-kernel.elf','graphicsdemo.elf','initramfs.sxr']:
 tested=build/'verification/phase8f-latencyfinal-ordinary'/name
 assert digest(build/name)==digest(tested),(name,'payload differs from final ordinary QEMU matrix')
for name in ['seyrix-kernel.elf','graphicsdemo.elf','initramfs.sxr','seyrix.iso','seyrix-usb.img']:
 source=build/name
 destination=out/'physical-payload'/name
 destination.parent.mkdir(parents=True,exist_ok=True)
 shutil.copy2(source,destination)
 manifest['payload'].append({'path':'build/'+name,'bytes':source.stat().st_size,'sha256':digest(source)})
manifest['previousImageSHA256']=digest(out/'previous-physical-usb.img')
for directory,rams in [('phase8f-latencyfinal',[64,128,256]),('phase8f-latencyfinal-ordinary',[128]),('phase8f-latencycompare',[128])]:
 for ram in rams:
  path=build/'verification'/directory/f'ram-{ram}-result.json'
  result=json.loads(path.read_text()); assert result['status']=='PASS',path
  manifest['checks'].append({'path':str(path.relative_to(root)),'status':'PASS'})
compare=json.loads((build/'verification/phase8f-latencycompare/ram-128-result.json').read_text())
manifest['rendererComparison']=compare['latencyComparison']
for suffix in ['128-latency','128-MSI-latency','128-MSIX-latency','128-Both-hub1-hotplug-latency','128-poll-latencyfixture','128-uefi-usbdisk-latencyimage']:
 path=build/'verification'/f'phase6a-usb-{suffix}-counts.json'
 counts=json.loads(path.read_text(encoding='utf-8-sig'))
 assert counts['PMM baseline']==counts['PMM final'] and not counts['USB errors'],path
 manifest['checks'].append({'path':str(path.relative_to(root)),'status':'PASS'})
for source in ['kernel/drivers/graphics.c','kernel/include/seyrix/graphics_abi.h',
               'kernel/drivers/usb/xhci_device.c','kernel/drivers/usb/xhci_internal.h',
               'userland/apps/graphicsdemo/main.c','tests/graphics_host.c',
               'tests/phase8f_host.py','tests/phase8f_qemu.py','tests/xhci_topology_host.c']:
 destination=out/'final-source'/source
 destination.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(root/source,destination)
manifest['clockLimitation']='Delivered PIT periods (~10 ms); masked time lost; zero duration unresolved; no panel scanout timestamp.'
manifest['testSetupCorrection']='Initial PollExpected run used normal IRQ image and failed fixture precondition; preserved logs. Dedicated UsbPoll build passed under latencyfixture suffix.'
(out/'physical-image-manifest.json').write_text(json.dumps(manifest,indent=2))
print('PASS: delivered image payload matches final ordinary QEMU-tested bytes; manifest and source/payload snapshots saved')
