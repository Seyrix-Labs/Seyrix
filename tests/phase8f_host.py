import ctypes, json, sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
lib=ctypes.CDLL(str(root/'build/graphics_host.dll'))
results=[]
for name in ['graphics_host_test','graphics_hid_test','graphics_pixels_test','graphics_latency_test','graphics_wait_any_test','graphics_wait_any_set_test']:
 line=getattr(lib,name)()
 assert line==0,(name,'assertion line',line)
 results.append({'case':name,'status':'PASS'})
out=root/'build/verification'/sys.argv[1];out.mkdir(parents=True,exist_ok=True)
(out/'host-results.json').write_text(json.dumps(results,indent=2))
print('PASS: production graphics and IPC wait-any readiness, blocking handoff, wake sources, teardown, HID parsing and clipping')
