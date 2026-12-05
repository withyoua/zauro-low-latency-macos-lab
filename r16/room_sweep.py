"""One uninterrupted, wall-clock-paced VST3 process per setting; numeric output only."""
import csv
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

import numpy as np

from preset_matrix import BLOCK, RATE, CYCLE, relation

BASE=2
DWELL=60*CYCLE
ROOMS=[BASE]
for dest in range(17):
    if dest!=BASE:ROOMS.extend([dest,BASE])
N=DWELL*len(ROOMS)
def write_source(w):
    rng=np.random.default_rng(724616)
    t=np.arange(CYCLE)
    common=.09*np.sin(15*t*2*np.pi/CYCLE)+.03*np.cos(39*t*2*np.pi/CYCLE)
    cycle=np.array([common+.02*rng.standard_normal(CYCLE) for _ in range(2)],dtype="<f4")
    out=np.memmap(w/"song",dtype="<f4",mode="w+",shape=(N//BLOCK,2,BLOCK))
    template=cycle.reshape(2,-1,BLOCK).transpose(1,0,2)
    for i in range(N//CYCLE):out[i*8:(i+1)*8]=template
    out[:48]=0
    out[4,0,0]=.5
    out.flush()
    (w/"song.automation").write_text("".join(f"{i*DWELL} Ambience {room/16}\n" for i,room in enumerate(ROOMS) if i))
    (w/"paced.txt").touch()
    shutil.copyfile(Path(__file__).parent/"fixtures/third-AA.xml",w/"reference.xml")

class Capture:
    def __init__(self,w,name):
        lines=(w/(name+".meta")).read_text().splitlines()
        vals={k:v for k,v in (line.split("=",1) for line in lines[1:] if "=" in line)}
        self.labels=next(line.split() for line in lines[1:] if "=" not in line and line.strip())
        self.declared=int(lines[0].split()[1])
        self.gate=float(vals["gate"])
        self.mode=vals.get("Center mode")
        self.x=np.memmap(w/name,dtype="<f4",mode="r").reshape(-1,len(self.labels),BLOCK)
        self.lag=0
        pulse=self.window(1024,7110)[0]
        self.lag=int(abs(pulse).argmax()) if np.max(abs(pulse))>1e-6 else -1
        self.rear=[i for i,c in enumerate(self.labels) if c in ("Lrs","Rrs")]
        self.timing=np.fromfile(w/(name+".timing"),"<f8")
    def window(self,start,end):
        start+=self.lag;end+=self.lag
        off=start%BLOCK
        x=self.x[start//BLOCK:(end+BLOCK-1)//BLOCK].transpose(1,0,2).reshape(len(self.labels),-1)
        return x[:,off:off+end-start]
    def segment(self,i):
        # Use same number of complete periods at all visited rooms including the end.
        return self.window(i*DWELL,(i+1)*DWELL-3*CYCLE)
def screen(cap,i):
    audio=cap.segment(i)
    all_cycles=audio.reshape(len(cap.labels),-1,CYCLE).astype("d")
    rear=all_cycles[cap.rear]
    target=np.mean(rear[:,-4:],axis=1)
    power=np.sum(target*target,axis=1)
    active=power>1e-9
    stable=None
    floor=None
    if active.any():
        err=np.max(np.sqrt(np.sum((rear[active]-target[active,None,:])**2,axis=2)/power[active,None]),axis=0)
        floor=round(float(np.max(err[-6:])),5)
        if floor<=.03:
            bad=np.flatnonzero(err>.03)
            stable=round((1+int(bad[-1]))*CYCLE/48,2) if bad.size else 0.
    return np.mean(all_cycles[:,-4:],axis=1),stable,floor

def run():
    rack,stock,candidate,results=[Path(v).resolve() for v in sys.argv[1:5]]
    results.mkdir(exist_ok=True)
    arch=os.environ["TEST_ARCH"];env=os.environ["TEST_ENV"]
    rows=[]
    with tempfile.TemporaryDirectory() as folder:
        w=Path(folder)
        write_source(w)
        for layout,gate in [(5,0),(6,0),(6,1),(5,1)]:
            captures={}
            for name,plugin in ((("stock",stock),("trial",candidate)) if (layout+gate)%2 else (("trial",candidate),("stock",stock))):
                (w/"cases").write_text(f"song {name} {layout} 3 {BLOCK} 2 1 0 2 {RATE} 0 {gate}\n")
                subprocess.run(["/usr/bin/arch","-"+arch,str(rack),str(plugin),str(w),str(w/"cases")],check=True,timeout=170)
                captures[name]=Capture(w,name)
            o,n=captures["stock"],captures["trial"]
            if o.labels!=n.labels or len(o.rear)!=2:raise ValueError(f"Unexpected output labels {o.labels} / {n.labels}")
            if min(o.lag,n.lag)<0:raise ValueError("Direct marker missing")
            prior={}
            for i,room in enumerate(ROOMS):
                r=dict(environment=env,layout="7.1.4" if layout==5 else "13.1",gate=gate,
                    source=ROOMS[max(0,i-1)],destination=room,slot=i,stock_frames=o.lag,candidate_frames=n.lag,
                    declared=n.declared,stock_mode=o.mode,candidate_mode=n.mode,stock_gate=o.gate,candidate_gate=n.gate)
                flags=[]
                if n.lag!=959 or n.declared!=959:flags.append("latency")
                if n.gate!=gate or o.gate!=gate:flags.append("gate")
                if n.mode!=o.mode:flags.append("mode")
                windows={}
                for tag,obj in captures.items():
                    target,settled,floor=screen(obj,i)
                    if not np.all(np.isfinite(target)):flags.append(tag+"_nonfinite")
                    r[tag+"_settle_ms"]=settled;r[tag+"_late_drift"]=floor
                    if settled is None:r[tag+"_reference"]="late reference nonstationary or silent"
                    else:r[tag+"_reference"]="four late periods"
                    # Independently retain the previous room's residual as an automation-path check.
                    if tag in prior:
                        a=target[obj.rear]
                        b=prior[tag][obj.rear]
                        r[tag+"_room_change_ratio"]=round(float(np.linalg.norm(a-b)/max(np.linalg.norm(b),1e-8)),6)
                    prior[tag]=target
                    t=obj.timing[i*DWELL//BLOCK:(i+1)*DWELL//BLOCK]
                    r[tag+"_overruns"]=int(np.count_nonzero(t>BLOCK*1e6/RATE))
                    r[tag+"_slowest_us"]=round(float(t.max()),1)
                    windows[tag]=obj.window(i*DWELL+72000,i*DWELL+96000)
                if i and r["stock_room_change_ratio"]>.03 and r["trial_room_change_ratio"]<.001:
                    flags.append("unchanged_candidate_room")
                if r["trial_settle_ms"] is not None and r["trial_settle_ms"]>1500:
                    flags.append("over_1500_periodic_screen")
                a=windows["stock"];b=windows["trial"]
                rms=lambda x:np.sqrt(np.mean(x.astype("d")**2,axis=1))
                av,bv=rms(a),rms(b)
                missing=[chan for chan,aa,bb in zip(o.labels,av,bv) if aa>1e-5 and bb<1e-8]
                extra=[chan for chan,aa,bb in zip(o.labels,av,bv) if aa<1e-8 and bb>1e-5]
                r["lost"]=" ".join(missing);r["added"]=" ".join(extra)
                if missing or extra:flags.append("channel_activity")
                r["late_rear_min_corr"],r["late_rear_max_abs_db"]=relation(a[o.rear],b[n.rear])
                early=(i*DWELL+7680,i*DWELL+28800)
                r["early_rear_min_corr"],r["early_rear_max_abs_db"]=relation(o.window(*early)[o.rear],n.window(*early)[n.rear])
                r["flags"]="|".join(flags);rows.append(r)
            del o,n,captures
            for tag in ("stock","trial"):
                (w/tag).unlink()
            keys=list(dict.fromkeys(k for row in rows for k in row))
            with (results/"rooms.csv").open("w",newline="") as f:
                writer=csv.DictWriter(f,fieldnames=keys);writer.writeheader();writer.writerows(rows)
            print(env,layout,gate,"rows",len(rows),flush=True)
    (results/"rooms-summary.json").write_text(json.dumps(dict(rows=len(rows),groups=dict(Counter(r["flags"] or "pass" for r in rows)),
        method="32 paced transitions plus baseline per layout and gate; periodic synthetic; 3% of late rear waveform for settling, own tail stationarity checked."),indent=2))
if __name__=="__main__":run()

