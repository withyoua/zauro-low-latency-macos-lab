"""On the affected build, compare identical PCM with alternative transition scheduling."""
import json, os, sys
from pathlib import Path
import numpy as np
from verify import render, work, arch
from itertools import combinations

def cosine(a,b):
    a=a.astype('d').reshape(-1)
    b=b.astype('d').reshape(-1)
    return round(float(100*np.dot(a,b)/np.sqrt(np.dot(a,a)*np.dot(b,b))),4)

host, candidate, original = sys.argv[2:5]
audio={}
stats={}
layout=6
n0=87040
def run(tag, module, case, mode):
    os.environ['ZAURO_ROOM_DIAG']=str(mode)
    tag_id=tag+str(len(audio))
    lag,raw=render(module,tag_id,layout,case)
    v=raw[:,lag:lag+raw.shape[1]-4352]
    audio[tag_id]=v[[0,1,2,-2,-1],n0-12000:n0+60000].copy()
    return tag_id
tags=[('stock',original,'third-AB',0),('base',candidate,'third-AB',0),('cold',candidate,'third-AB',4),('hot',candidate,'third-AB',5),('later',candidate,'third-AB',6)]
if arch=='arm64':tags=tags[:2]
for tick in range(3):
    for spec in (tags if tick%2==0 else reversed(tags)):
        run(*spec)
for module,label in ((original,'stock'),(candidate,'base')):
    for room in 'AB':
        run(label+room,module,'third-'+room*2,0)
src=Path(__file__).resolve().parent/'fixtures/third.pcm'
inp=np.fromfile(src,'<f4').reshape(-1,2,256).transpose(1,0,2).reshape(2,-1)
def items(label):
    return [key for key in audio if key.rstrip('0123456789')==label]
for name,*_ in tags:
    pairs=[(s,q) for s in items('stock') for q in items(name) if s!=q]
    def scores(a,b):
        sl=slice(12000+int(a*48),12000+int(b*48))
        return [cosine(audio[s][-2:,sl],audio[q][-2:,sl]) for s,q in pairs]
    stats[name]=[scores(-200,-10),scores(160,600),scores(1000,1200)]
    print(arch,name,[[min(vals),max(vals)] for vals in stats[name]],flush=True)
out=work.parent
np.savez_compressed(out/('rear-'+arch+'.npz'),**audio)
(out/('diagnosis-'+arch+'.json')).write_text(json.dumps(stats))

