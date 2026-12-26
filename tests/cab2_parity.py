"""Compare the released pi32v2 entry to C on matching DMA8 boundaries."""
import ctypes as ct
import json
from pathlib import Path
import random
import struct
import subprocess
import tempfile

from pedal_effects import interpreted


def controls(image):
    src = Path('modules/pedal-effects')
    old = json.loads((src/'cabinet/module.json').read_text())['parameters']
    new = json.loads((src/'cab2/module.json').read_text())['parameters']
    assert len(new)==12 and old[1:]==new[1:11]
    assert new[0]['choices'][:8]==old[0]['choices']
    assert new[11]['choices']==['1','2','3']
    original = Path('web/modules/pedal-effects-v1/CABINET.llfx').read_bytes()
    assert original[32]==11 and image[32]==12
    for i in range(11):
        offset = 68+24*i
        legacy = bytearray(original[offset:offset+22])
        if i==0:
            assert legacy[14]==7
            legacy[14]=10
        assert image[offset:offset+22]==legacy
    layout = json.loads((src/'cab2/module.ui.json').read_text())
    for i in range(11):
        visible = []
        for field in layout['primary']:
            if isinstance(field,dict):
                visible.extend(field['fields'])
                continue
            condition = layout['controls'].get(field,{}).get('visible')
            if not condition or (condition[0]=='CAB' and i in condition[1]):
                visible.append(field)
        mic = 'MIC' if i<8 else 'MIC NUMBER'
        assert visible==['CAB',mic,'SHIFT','AIR','THUMP','ROOM','PRE-DELAY','WIDTH','VOLUME','MODE','DRY MIX']
    assert layout['controls']['MIC']['limit']==[['CAB',[0,1,4,5,6,7]],5]
    assert (src/'cab2/bank.h').read_bytes().split(b'.rooms = ')[1]==(src/'cabinet/bank.h').read_bytes().split(b'.rooms = ')[1]


def check(work):
    image = Path('web/modules/pedal-effects-v1/CAB2.llfx').read_bytes()
    assert image==Path('build/modules/cab/CAB2.llfx').read_bytes()
    controls(image)
    size, length, entry = struct.unpack_from('<HHH',image,26)
    start = (68+24*image[32]+int.from_bytes(image[64:68],'little')+15)&~15
    subprocess.run(['cc','-std=c11','-shared','-fPIC','-O2','-ffp-contract=off',
                    '-DLLFX_HEADROOM=1','-DLLFX_SAMPLE_RATE=48000','-Isdk/llfx',
                    'modules/pedal-effects/cab2/cab2.c','-o',work/'host.so'],check=True)
    host = ct.CDLL(str(work/'host.so')).llfx_process
    host.restype = None
    target = interpreted(image[start:start+length],entry,work,size,None)
    states = [ct.create_string_buffer(size) for _ in range(2)]
    rng = random.Random(177)
    params = (ct.c_uint8*128)()
    frames = 0
    for i in range(59):
        params[0] = i//6 if i<48 else i-46 if i<50 else 8+(i-50)//3
        params[1] = i%6 if i<48 else 6
        params[11] = (i-50)%3 if i>=50 else 0
        params[2:10] = [100 if i%2 else 0,i%11,80,100,i%3,25,90,55]
        for j in range(160):
            params[10] = [50,0,100,50][j//40]
            samples = [rng.randrange(-500000,500001) for _ in range(16)]
            outputs = []
            for fn, state in zip((host,target),states):
                data = (ct.c_int32*16)(*samples)
                fn(state,params,data,8)
                outputs.append(bytes(data))
            assert outputs[0]==outputs[1], (i,j,frames)
            frames += 8
    print(f'PASS CAB2 PI32 vs host, {frames} frames bit-identical')


if __name__=='__main__':
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        check(Path(tmp).resolve())
