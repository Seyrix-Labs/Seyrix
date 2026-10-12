import ctypes, json
from pathlib import Path
out=Path(__file__).resolve().parents[1]/'build/verification/phase8f-optimization'
results=[]
for name in ['scheduler_latency','latency_clock']:
    lib=ctypes.CDLL(str(out/f'{name}.dll'))
    line=getattr(lib,f'{name}_host_test')()
    assert line==0,(name,'assertion line',line)
    results.append({'case':name,'status':'PASS'})
(out/'focused-host-results.json').write_text(json.dumps(results,indent=2))
print('PASS: production wakeup quantum/fairness/deferred preemption; diagnostic clock capability/calibration/fallback/monotonicity/masked-time/saturation and histogram quantiles')
