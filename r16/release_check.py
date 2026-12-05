"""Test the plugin expanded from the installer, without an audio device."""
import hashlib
import subprocess
import json
import os
import sys
from pathlib import Path
import numpy as np
from verify import arch, plugin, original, fixtures, render, work, onsets
from compare_rooms import settlement, similarity

def run(module,tag,layout,case,mode=3):
    d,y=render(module,tag,layout,case,mode)
    if module==plugin and d!=959:raise RuntimeError(f"Release reports {d}")
    return d,y

def main():
    os.environ.pop("ZAURO_ROOM_DIAG",None)
    name=Path(plugin).stem
    exe=Path(plugin)/"Contents"/"MacOS"/name
    data={"sha256":hashlib.sha256(exe.read_bytes()).hexdigest(),"host":arch,"rows":[],"controls":[]}
    editors={}
    for tag,module in (("stock",original),("candidate",plugin)):
        log=work/(tag+"-editor.txt")
        subprocess.run(["/usr/bin/arch","-"+arch,sys.argv[2],module,"--editor",str(log)],check=True,timeout=60)
        owner,geometry=log.read_text().strip().splitlines()
        if tag=="candidate" and "/Contents/Resources/Engine/" not in owner:
            raise RuntimeError("Host was not given the embedded original editor")
        editors[tag]={"owner":Path(owner).name,"geometry":geometry}
    if editors["stock"]["geometry"]!=editors["candidate"]["geometry"]:
        raise RuntimeError(f"Native editor geometry mismatch {editors}")
    data["editors"]=editors
    errors=[]
    source=np.fromfile(fixtures/'probe.pcm','<f4').reshape(-1,2,256).transpose(1,0,2).reshape(2,-1)
    for layout in (5,6):
        d,test=run(plugin,'onsets',layout,'probe-AA')
        lags=[v-onsets(source)[0] for v in onsets(test[:3])]
        data.setdefault("onsets",{})[layout]=lags
        if lags!=[959]*3:errors.append(["lag",layout,lags])
        for song in ('qui','third'):
            fixed={}
            for module in (plugin,original):
                for r in 'AB':
                    lag,pc=run(module,'fixed'+str(module==plugin),layout,song+'-'+r*2)
                    fixed[module,r]=pc[:,lag:]
            for direction in ('AB','BA'):
                case=song+'-'+direction; event=int((fixtures/(case+'.automation')).read_text().split()[0])
                window=slice(event+7680,event+28800); post=slice(event+57600,event+96000)
                row={"layout":layout,"case":case,"runs":[]}
                repeats=2
                for i in range(repeats):
                    signals={}
                    for module in ((original,plugin) if i==0 else (plugin,original)):
                        lag,pc=run(module,'switch'+str(module==plugin)+str(i),layout,case)
                        a=pc[:,lag:]
                        if a.shape[1]<post.stop: raise ValueError("Insufficient post-switch window")
                        dest=fixed[module,direction[-1]]
                        t=settlement(a,dest,event)
                        finite=bool(np.isfinite(a).all())
                        if module==plugin and (t>1500 or not finite): errors.append([layout,case,"settle",t])
                        signals[module]=(a,t)
                        if module==plugin and i==0:
                            # A physical 3,392-frame FIFO on both switched and fixed paths.
                            # Crop the same common valid suffix so no padded tail affects the comparison.
                            added=4351-lag
                            if added!=3392:raise RuntimeError("Unexpected FIFO size")
                            fifo=np.pad(pc[-2:],((0,0),(added,0)))[:,:pc.shape[1]]
                            old=a[-2:,:fifo.shape[1]-4351]
                            fixedfifo=np.pad(dest[-2:],((0,0),(4351,0)))[:,:pc.shape[1]]
                            restored=fifo[:,4351:]
                            t_fifo=settlement(restored,fixedfifo[:,4351:],event)
                            diff=np.max(abs(restored-old))
                            if diff!=0 or t_fifo!=t:errors.append([layout,case,"fifo",float(diff),t,t_fifo])
                    s,st=signals[original];c,ct=signals[plugin]
                    row["runs"].append({"stock_ms":st,"candidate_ms":ct,
                           "rear_transition_pct":similarity(s[-2:,window],c[-2:,window]),
                           "rear_post_pct":similarity(s[-2:,post],c[-2:,post]),
                           "post_own_fixed_pct":similarity(c[-2:,post],fixed[plugin,direction[-1]][-2:,post]),
                           "post_center_vs_stock_pct":similarity(c[2,post],s[2,post]),
                           "fifo_aligned_max_abs":float(diff),"fifo_ms":t_fifo})
                data['rows'].append(row)
        # Original engine only: compare two center modes without changing room, fixture or host cadence.
        song,direction=('qui','BA') if layout==5 else ('third','AB')
        case=song+'-'+direction;event=int((fixtures/(case+'.automation')).read_text().split()[0])
        for mode in (1,3):
            d,f=run(original,'controlFixed'+str(mode),layout,song+'-'+direction[-1]*2,mode)
            reps=[];stable=[]
            for j in range(3):
                lag,q=run(original,'control'+str(mode)+str(j),layout,case,mode)
                if d!=lag:raise RuntimeError("Mode control changed latency")
                stable.append(settlement(q[:,d:],f[:,d:],event))
                reps.append(q[-2:,d+event+7680:d+event+28800].copy())
            data['controls'].append({"layout":layout,"center_mode":mode,"latency":d,
                            "settle_ms":stable,"stock_repeat_min_pct":min(similarity(a,b) for j,a in enumerate(reps) for b in reps[j+1:])})
        data["errors"]=errors
        (work/'release-check.json').write_text(json.dumps(data,indent=2))
    if errors:raise SystemExit(str(errors))

if __name__=='__main__':main()

