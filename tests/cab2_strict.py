"""CABINET v4 vs CAB2 on the same Legacy build and COMPUMULATOR input."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BANK = ROOT/'web/modules/pedal-effects-v1'
NAM, VERB = BANK/'NAM-DUAL.llfx', BANK/'schwarzloch.llfx'


def matrix():
    yield 'empty', [], {}, {}, 8
    for name in ('CABINET', 'CAB2'):
        cab = BANK/(name+'.llfx')
        solo = [cab]
        tone = {'AIR':100, 'THUMP':100}
        heavy = dict(tone, ROOM=100, WIDTH=100, CAB=2, **{'#1':6, 'PRE-DELAY':10, 'DRY MIX':100})
        shift = dict(mappings=[[21,0,11]], events=[
            dict(frame=700+320*i, cc=21, value=v) for i,v in enumerate([0,127]*12)])
        change = dict(mappings=[[22,0,0],[23,0,1]], events=[
            dict(frame=900+i*1200, cc=22+i%2, value=v) for i,v in enumerate([127,127,36,64,78,0,0,127])])
        yield 'default', solo, {}, {}, 8
        yield 'no-ap', solo, {'CAB':3,'#1':1}, {}, 8
        yield 'enable', solo, {}, dict(scenes=[0]*4, mappings=[[21,0,8]],
                                       events=[dict(frame=1000,cc=21,value=127)]), 8
        yield 'room', solo, {'ROOM':100}, {}, 8
        yield 'tone', solo, tone, {}, 8
        yield 'shift', solo, {}, shift, 8
        yield 'switch', solo, {}, change, 8
        yield 'max', solo, heavy, shift, 8
        if name=='CAB2':
            yield 'modern', solo, dict(heavy,CAB=10,**{'#11':2}), shift, 8
        yield 'nam', [NAM,cab], {}, {}, 8
        for dma in (8, 'minimal'):
            yield 'chain', [NAM,cab,VERB], {}, {}, dma
        yield 'chain-max', [NAM,cab,VERB], heavy, dict(shift,mappings=[[21,1,11]]), 8
        yield 'chain-enable', [NAM,cab,VERB], heavy, dict(scenes=[5]*4, mappings=[[21,1,8]],
            events=[dict(frame=1000,cc=21,value=127)]), 8
        # Run the fractional delay taps, model fade, RAW INPUT, gain and tuning together.
        motion = dict(mappings=[[21,1,11],[22,1,3],[23,1,0],[24,1,1]], events=[
            dict(frame=700+320*i, cc=21+i%4, value=127 if i%8<4 else 0) for i in range(32)])
        yield 'chain-motion', [NAM,cab,VERB], dict(heavy, MODE=2, VOLUME=200,
                                                    **{'DRY MIX':200}), motion, 8

    # One preset with both modules installed. Each scene enables only one cabinet.
    pair = [BANK/'CABINET.llfx', BANK/'CAB2.llfx']
    for name, files, masks in [('ab', pair, [1,2]), ('chain-ab', [NAM,*pair,VERB], [11,13])]:
        events = []
        for i, scene in enumerate([1,0,1,0]):
            frame = 1000+i*2700
            events.extend([dict(frame=frame, scene=scene), dict(frame=frame+1800,
                           expect={'fx_live.enabled':masks[scene], 'llp_missing':0})])
        yield name, files, {}, dict(scenes=masks*2, events=events), 8


def run(case):
    name, files, knobs, mods, dma = case
    index = int(NAM in files)
    version = files[index].stem if files else 'RAW'
    ab = name in ('ab','chain-ab')
    if ab:
        version = 'both'
    key = f'{version}-{name}-{dma}'
    mask = mods['scenes'][0] if ab else (1<<len(files))-1
    spec = dict(mods, dma=dma, overclock='off', modules=list(map(str, files)),
                require_execution=[p.name for p in files], require_cpu1_jobs=NAM in files,
                parameters={str(index):knobs} if files else {},
                pcm=[dict(start=6000, end=11000, min_rms=10)])
    spec['events'] = [*mods.get('events', []), dict(frame=11500, expect={'fx_live.enabled':mask,'llp_missing':0})]
    cfg = args.out/(key+'.json')
    cfg.write_text(json.dumps(spec, indent=2))
    dest = args.out/key
    command = [ROOT/'tools/compumulator.sh', 'run', '--mode', 'strict', '--firmware', args.firmware,
               '--out', dest, '--scenario', cfg]
    proc = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    if proc.returncode:
        print(key,proc.stdout[-800:],proc.stderr[-800:],flush=True)
        return None
    r = json.loads((dest/'report.json').read_text())
    assert r['mode']=='strict' and r['clock_mhz']==r['capture_clock_mhz']==360
    assert not r['diagnostics'] and not r['failure'] and r['minimum_slack_us']>0
    assert r['peak_dma_frames']==r['last_dma_frames']==8
    assert all(not r[k] for k in ('late_blocks','overwritten_blocks','masked_blocks','dma_gap_frames'))
    before, after = r['before'], r['after']
    assert after['fx_live.enabled']==mask and after['llp_missing']==0
    for k in ('runtime_deadline_misses','nam_lane.misses','wet.misses','spl.misses','fm1_cpu1_fault.count'):
        assert after[k]==before[k], (key,k)
    for slot, path in enumerate(files):
        assert after[f'slot{slot}.crc']==int.from_bytes(path.read_bytes()[-4:],'little')
        if path not in (NAM, VERB):
            assert after[f'slot{slot}.latency_frames']==0
    if name in ('enable','chain-enable'):
        assert before['fx_live.enabled']==(mask^(1<<index)) and before[f'slot{index}.budget_frames']==0
    print(key, round(r['irq_peak_us'],2), round(r['minimum_slack_us'],2),flush=True)
    keys = ('cpu0_firmware_percent','cpu0_irq_percent','cpu1_scheduled_percent','irq_peak_us',
            'minimum_slack_us','peak_dma_frames','last_dma_frames','impulse_latency_frames','peak_pcm24')
    return dict(module=version,case=name,request=dma,**{k:round(r[k],4) if r[k] is not None else '' for k in keys},
                output_sha256=r['output_sha256'])


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('firmware', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--jobs', type=int, default=3)
    args = parser.parse_args()
    args.firmware, args.out = args.firmware.resolve(), args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(run, matrix()))
    with (args.out/'strict.csv').open('w', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=next(row for row in results if row), lineterminator='\n')
        writer.writeheader()
        writer.writerows(r for r in results if r)
    assert all(results)
