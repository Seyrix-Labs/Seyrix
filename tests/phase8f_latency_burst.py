import ctypes,json
from pathlib import Path
root=Path(__file__).resolve().parents[1]
out=root/'build/verification/phase8f-latency'
old=ctypes.CDLL(str(out/'original-graphics.dll'))
new=ctypes.CDLL(str(root/'build/graphics_host.dll'))
before=old.graphics_burst_measure()
after=new.graphics_burst_measure()
assert before==129 and after==1,(before,after)
def snapshot(lib):
 return {'firstX':lib.graphics_burst_first(),'finalX':lib.graphics_burst_final(),'drops':lib.graphics_burst_drops()}
old_state,new_state=snapshot(old),snapshot(new)
assert old_state=={'firstX':513,'finalX':1012,'drops':372},old_state
assert new_state=={'firstX':1012,'finalX':1012,'drops':0},new_state
result={'workload':'500 reports, +1 x each, 10 ms simulated interval, consumer paused during burst',
        'beforeDequeues':before,'afterDequeues':after,
        'beforeMeasuredState':old_state,'afterMeasuredState':new_state,
        'before':'128 stale moves (x=513..640), 372 dropped reports, final RESYNC x=1012',
        'after':'one latest absolute move x=1012, zero drops',
        'cursorPixelsPerUpdateBefore':16384,'cursorPixelsPerUpdateAfter':280,
        'physicalLatencyConfirmed':False}
(out/'burst-comparison.json').write_text(json.dumps(result,indent=2))
print('PASS: retained original queue 129 dequeues vs current queue 1, same 500-report burst')
