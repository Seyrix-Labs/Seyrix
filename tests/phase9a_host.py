import ctypes, json, sys
from pathlib import Path

root=Path(__file__).resolve().parents[1]
library=ctypes.CDLL(str(root/'build/aero_host.dll'))
results=[]
for name in ['aero_host_bounds_run','aero_host_update_run','aero_host_composition_run','aero_host_drag_run',
             'aero_host_resize_run','aero_host_controls_run','aero_host_resize_protocol_run',
             'aero_host_lifecycle_run','aero_host_repeat_run','aero_host_remove_run',
             'aero_host_damage_run','aero_host_damage_composition_run','aero_host_three_window_stack_run',
             'aero_host_initial_visibility_and_rle_run','aero_host_initial_frame_coverage_run',
             'aero_host_resize_frame_transaction_run']:
    print('RUN:',name,flush=True)
    result=getattr(library,name)()
    assert result==0,(name,'assertion line',result)
    results.append({'case':name,'status':'PASS'})
output=root/'build/verification'/sys.argv[1]
output.mkdir(parents=True,exist_ok=True)
(output/'host-results.json').write_text(json.dumps({'status':'PASS','cases':results},indent=2))
print('PASS: Aero production core, movement, resize, stacking, focus, controls, protocol validation, clipping and cleanup')
