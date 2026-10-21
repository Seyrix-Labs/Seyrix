import ctypes, json, sys
from pathlib import Path
root=Path(__file__).resolve().parents[1]
lib=ctypes.CDLL(str(root/'build/ipc_host.dll'))
results=[]
for name in ['ipc_security_test','ipc_queue_test','ipc_batch_test','ipc_block_test','ipc_limits_test','ipc_spawn_test']:
    line=getattr(lib,name)()
    assert line==0,(name,'assertion line',line)
    results.append({'case':name,'status':'PASS'})
out=root/'build/verification'/sys.argv[1];out.mkdir(parents=True,exist_ok=True)
(out/'host-results.json').write_text(json.dumps(results,indent=2))
print('PASS: production IPC ownership, FIFO, framing/usercopy atomicity, blocking predicates, cleanup, limits and token exhaustion')
