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
    old = json.loads(Path('archive/llfx/cabinet/v4/module.json').read_text())['parameters']
    new = json.loads((src/'cabinet/module.json').read_text())['parameters']
    defaults = {'CAB': 4, 'AIR': 50, 'THUMP': 50}
    assert len(new)==13
    for i, param in enumerate(old[1:], 1):
        assert new[i] == {**param, 'default': defaults.get(param['name'], param['default'])}
    assert new[0]['choices'] == [
        'V30', 'GREEN', '212V', 'G12H ANNI', 'IOMMI 412', '112',
        'BN10 410', 'BN15 115', 'M1960 VINT', 'M1960A', 'MOD CUSTOM',
    ]
    assert new[0]['choices'][new[0]['default']] == 'IOMMI 412'
    assert new[12]['default']==0 and new[12]['max']==250
    assert new[11]['choices']==['1','2','3']
    original = Path('archive/llfx/cabinet/CABINET-OLD.llfx').read_bytes()
    assert original[32]==11 and image[32]==13
    for i in range(11):
        offset = 68+24*i
        legacy = bytearray(original[offset:offset+22])
        if i==0:
            assert legacy[14]==7
            legacy[14]=10
        if old[i]['name'] in defaults:
            struct.pack_into('<H', legacy, 16, defaults[old[i]['name']])
        assert image[offset:offset+22]==legacy
    layout = json.loads((src/'cabinet/module.ui.json').read_text())
    assert all(layout['controls'][key]['widget']=='select' for key in ('MIC', 'MIC NUMBER'))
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
        assert visible==['CAB',mic,'SHIFT','LOW CUT Hz','AIR','THUMP','ROOM','PRE-DELAY','WIDTH','VOLUME','MODE','DRY MIX']
    assert layout['controls']['MIC']['limit']==[['CAB',[0,1,3,4,5,6,7]],5]
    def rooms(folder):
        return (folder/'bank.h').read_bytes().split(b'.rooms = {')[1].splitlines()[1:9]
    assert [i for i,(a,b) in enumerate(zip(rooms(src/'cabinet'),rooms(Path('archive/llfx/cabinet/v4'))))
            if a!=b]==[2,3]


def package(image, work):
    size, length, entry = struct.unpack_from('<HHH',image,26)
    start = (68+24*image[32]+int.from_bytes(image[64:68],'little')+15)&~15
    return interpreted(image[start:start+length],entry,work,size,None), size


def check(work):
    image = Path('web/modules/pedal-effects-v1/CABINET.llfx').read_bytes()
    assert image==Path('build/modules/cab/CABINET.llfx').read_bytes()
    controls(image)
    subprocess.run(['cc','-std=c11','-shared','-fPIC','-O2','-ffp-contract=off',
                    '-DLLFX_HEADROOM=1','-DLLFX_SAMPLE_RATE=48000','-Isdk/llfx',
                    'modules/pedal-effects/cabinet/cabinet.c','-o',work/'host.so'],check=True)
    host = ct.CDLL(str(work/'host.so')).llfx_process
    host.restype = None
    target, size = package(image, work)
    states = [ct.create_string_buffer(size) for _ in range(2)]
    rng = random.Random(177)
    params = (ct.c_uint8*128)()
    frames = 0
    for i in range(58):
        params[0] = i//6 if i<48 else 2 if i<49 else 8+(i-49)//3
        params[1] = i%6 if i<48 else 6
        params[11] = (i-49)%3 if i>=49 else 0
        params[2:10] = [100 if i%2 else 0,i%11,80,100,i%3,25,90,55]
        for j in range(160):
            params[12] = [0,250,85,0][j//40]
            params[10] = [50,0,100,50][j//40]
            samples = [rng.randrange(-500000,500001) for _ in range(16)]
            outputs = []
            for fn, state in zip((host,target),states):
                data = (ct.c_int32*16)(*samples)
                fn(state,params,data,8)
                outputs.append(bytes(data))
            assert outputs[0]==outputs[1], (i,j,frames)
            frames += 8
    print(f'PASS CABINET PI32 vs host, {frames} frames bit-identical')


    # Zero detent must preserve the CAB2 close mic. Modern Custom now uses
    # Orange's room, so disable the room on just that cabinet.
    archive = Path('archive/llfx/cabinet/CAB2-v1.llfx').read_bytes()
    old_dir = work/'old'
    old_dir.mkdir()
    previous, old_size = package(archive, old_dir)
    profiles = 0
    for cab in (0,1,4,5,6,7,8,9,10):
        for mic in range(6 if cab<8 else 3):
            params[:13] = [cab,mic,0 if cab==10 else 80,4,75,100,0,0,20,30,50,
                           0 if cab<8 else mic,0]
            current = ct.create_string_buffer(size)
            old = ct.create_string_buffer(old_size)
            for j in range(160):
                params[10] = [50,0,100,50][j//40]
                samples = [rng.randrange(-500000,500001) for _ in range(16)]
                a,b = [(ct.c_int32*16)(*samples) for _ in range(2)]
                target(current,params,a,8)
                previous(old,params,b,8)
                assert bytes(a)==bytes(b), (cab,mic,j)
            profiles += 1
    assert profiles==45
    print('PASS 45 retained CAB2 profiles bit-identical with LOW CUT at zero')


if __name__=='__main__':
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        check(Path(tmp).resolve())
