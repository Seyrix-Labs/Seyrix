import ctypes, json, sys
from pathlib import Path

root=Path(__file__).resolve().parents[1]
library=ctypes.CDLL(str(root/'build/aero_shell_host.dll'))
results=[]
for name in ['aero_shell_host_input_run','aero_shell_host_menu_run',
             'aero_shell_host_window_run','aero_shell_host_render_run']:
    print('RUN:',name,flush=True)
    result=getattr(library,name)()
    assert result==0,(name,'assertion line',result)
    results.append({'case':name,'status':'PASS'})
output=root/'build/verification'/sys.argv[1]
output.mkdir(parents=True,exist_ok=True)
(output/'shell-host-results.json').write_text(json.dumps({'status':'PASS','cases':results},indent=2))
print('PASS: Aero shell hit testing, launch requests, menu and launcher input, work area, lifecycle and clipped rendering')
