"""Summarize real QEMU aperture captures; never substitutes RAM timings."""
import argparse,json,pathlib,re
p=argparse.ArgumentParser();p.add_argument('baseline');p.add_argument('after');p.add_argument('output')
a=p.parse_args()
names=['chars1000','chars10000','lines100','history2000','dirtyviewport','single','sustained']
def read(folder):
    folder=pathlib.Path(folder)
    text=(folder/'benchmark.txt').read_text()
    header=next(line for line in text.splitlines() if line.startswith('columns='))
    dims={k:int(v) for k,v in re.findall(r'(columns|rows|history_supported|reserved_bytes|tsc_hz_estimate|keyboard_dropped)=(\d+)',header)}
    cases={}
    for line in text.splitlines():
        name=line.split(' ')[0]
        if name in names: cases[name]={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
    assert set(cases)==set(names)
    cols=dims['columns']
    for name,chars in [('chars1000',1000),('chars10000',10000),('lines100',100*(cols+1)),('single',1),('sustained',2000*(cols+1))]:
        assert cases[name]['chars']==chars,(name,cases[name])
    assert dims['keyboard_dropped']==0
    return {'dimensions':dims,'cases':cases,'capture':str(folder),'run':json.loads((folder/'result.json').read_text())}
b=read(a.baseline);n=read(a.after)
assert b['dimensions']['columns']==n['dimensions']['columns'] and b['dimensions']['rows']==n['dimensions']['rows']
output=pathlib.Path(a.output);output.parent.mkdir(parents=True,exist_ok=True)
report={'before':b,'after':n,'physical':'PENDING','timing':'PIT-calibrated TSC estimates; raw TSC retained; guest TCG framebuffer, not RAM mock','history_baseline':'unsupported, not a zero-cost implementation'}
output.with_suffix('.json').write_text(json.dumps(report,indent=2))
lines=['| Workload | Before ms | After ms | Before writes | After writes | Before reads | After reads |',
       '|---|---:|---:|---:|---:|---:|---:|']
for name in names:
    x,y=b['cases'][name],n['cases'][name]
    if name=='history2000': lines.append(f"| {name} | unsupported | {y['us_estimate']/1000:.3f} | N/A | {y['bytes']:,} | N/A | {y['reads']:,} |")
    else: lines.append(f"| {name} | {x['us_estimate']/1000:.3f} | {y['us_estimate']/1000:.3f} | {x['bytes']:,} | {y['bytes']:,} | {x['reads']:,} | {y['reads']:,} |")
lines+=['','| Workload | Before full copies/clears | After full cell redraws | After dirty row passes | After cells |',
        '|---|---:|---:|---:|---:|']
for name in names:
    x,y=b['cases'][name],n['cases'][name]
    lines.append(f"| {name} | {'unsupported' if name=='history2000' else x['full']} | {y['full']} | {y['rows']:,} | {y['cells']:,} |")
output.write_text('\n'.join(lines)+'\n',encoding='utf-8')
print('PASS: benchmark counts/order-size invariants, dimensions, zero keyboard drops; comparison:',output)
