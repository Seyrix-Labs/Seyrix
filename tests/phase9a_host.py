import ctypes, json, sys
from pathlib import Path

root=Path(__file__).resolve().parents[1]
library=ctypes.CDLL(str(root/'build/aero_host.dll'))
results=[]
for name in ['aero_host_bounds_run','aero_host_update_run','aero_host_composition_run','aero_host_remove_run']:
    result=getattr(library,name)()
    assert result==0,(name,'assertion line',result)
    results.append({'case':name,'status':'PASS'})
output=root/'build/verification'/sys.argv[1]
output.mkdir(parents=True,exist_ok=True)
(output/'host-results.json').write_text(json.dumps({'status':'PASS','cases':results},indent=2))
print('PASS: Aero production composition core, IPC update validation, clipping, stacking and cleanup')
