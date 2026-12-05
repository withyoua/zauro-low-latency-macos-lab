"""Render 768 full-bus settings and both physical wide buses with the shipped plugins.
No sound device is opened. Dynamic measurements here are offline screens; release
timing uses the independent, wall-clock-paced tests on recordings.
"""
import csv
import hashlib
import itertools
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

import numpy as np

RATE, BLOCK, CYCLE = 48000, 256, 2048
FRAMES, ANCHOR, AB, BA = 204800, 1024, 40960, 122880
PRESETS = ("5.1", "7.1", "5.1.4", "5.1.5", "5.1.6", "7.1.4", "7.1.6", "7.4.6")
CENTERS = ("Off", "Mono", "Classic", "Music", "Medium", "Dialog")
def signal(path, main, aux):
    channels = main + 3 * int(aux)
    rng = np.random.default_rng(7014 + main)
    t = np.arange(CYCLE)
    dry = np.empty((channels, FRAMES), dtype="<f4")
    for c in range(channels):
        off = 0 if c < 2 else c
        period = 0.035*np.sin((11+off)*t*2*np.pi/CYCLE) + 0.018*rng.standard_normal(CYCLE)
        if c < 2:
            period += .07 * np.sin(19*t*2*np.pi/CYCLE)
        if c >= main:
            period *= .2
        dry[c] = np.tile(period, FRAMES//CYCLE)
    dry[:, :12288] = 0
    dry[0, ANCHOR] = .5
    if aux:
        for i in range(3):
            dry[main+i, 7168+i*384] = .18
    dry.reshape(channels, -1, BLOCK).transpose(1, 0, 2).copy().tofile(path)
    path.with_suffix(".automation").write_text(f"{AB} Ambience 0.6875\n{BA} Ambience 0.125\n")

def read(path):
    lines=Path(str(path)+".meta").read_text().splitlines()
    data={k:v for k,v in (l.split("=",1) for l in lines[1:] if "=" in l)}
    labels=next(l.split() for l in lines[1:] if "=" not in l and l.strip())
    timing=lines[0].split()
    pcm=np.memmap(path,dtype="<f4",mode="r").reshape(-1,len(labels),BLOCK).transpose(1,0,2).reshape(len(labels),-1)
    # No other front content in this interval. Gate can act on the impulse itself.
    window=np.abs(pcm[0,ANCHOR:ANCHOR+6100])
    lag=int(window.argmax()) if window.max()>1e-7 and np.isfinite(window).all() else -1
    return pcm,labels,data,int(timing[1]),lag,int(timing[6])

def relation(x,y):
    # Per-channel projection and energy protect against one loud channel masking the others.
    correlations=[]
    levels=[]
    for a,b in zip(x,y):
        a,b=a.astype("d"),b.astype("d")
        aa,bb=float(a@a),float(b@b)
        if aa<=1e-10 or bb<=1e-10:
            continue
        correlations.append(float((a@b)/np.sqrt(aa*bb)))
        levels.append(10*np.log10(bb/aa))
    return (round(min(correlations),6) if correlations else None,
            round(max((abs(v) for v in levels),default=0.),4) if levels else None)

def convergence(pcm, event, end, rear):
    # Periodic synthetic test, own final complete period as reference; do not
    # report a settling time if the last four periods themselves drift by >3%.
    if not rear:return None
    count=(end-event)//CYCLE
    cycles=pcm[rear,event:event+count*CYCLE].reshape(len(rear),count,CYCLE).astype("d")
    target=cycles[:,-1]
    power=np.sum(target*target,axis=1)
    active=power>1.e-10
    if not active.any():return None
    errors=np.max(np.sqrt(np.sum((cycles[active]-target[active,None,:])**2,axis=2)/power[active,None]),axis=0)
    if np.max(errors[-4:])>.03:return None
    bad=np.flatnonzero(errors>.03)
    return round((1+int(bad[-1]))*1000*CYCLE/RATE,1) if bad.size else 0.

def analyze(stock,trial,gate):
    o,ol,og,od,om,oo=read(stock)
    n,nl,ng,nd,nm,no=read(trial)
    flags=[]
    if ol!=nl:flags.append("channel_layout")
    if not (np.isfinite(o).all() and np.isfinite(n).all()):flags.append("nonfinite")
    if any(abs(float(g["gate"])-gate)>.01 for g in (og,ng)):flags.append("gate_readback")
    if any(og.get(k)!=ng.get(k) for k in ("Center mode","Speaker layout")):flags.append("mode_readback")
    if om!=od or nm!=nd:flags.append("declared_vs_pcm_front")
    if nm<0 or nm>959:flags.append("over_959_or_missing_direct")
    row=dict(channels=" ".join(nl),stock_preset=og.get("Speaker layout"),candidate_preset=ng.get("Speaker layout"),
             stock_mode=og.get("Center mode"),candidate_mode=ng.get("Center mode"),gate_name=ng["gate_name"],
             original_gate=og["gate"],candidate_gate=ng["gate"],stock_frames=om,candidate_frames=nm,
             stock_declared=od,candidate_declared=nd,stock_overruns_unpaced=oo,candidate_overruns_unpaced=no)
    if min(nm,om)>=0 and nl==ol and "nonfinite" not in flags:
        last=FRAMES-max(nm,om)
        a,b=o[:,om:om+last],n[:,nm:nm+last]
        ap=np.abs(a).max(1);bp=np.abs(b).max(1)
        lost=[l for l,aa,bb in zip(ol,ap,bp) if aa>1e-4 and bb<1e-7]
        extra=[l for l,aa,bb in zip(ol,ap,bp) if aa<1e-7 and bb>1e-4]
        if lost or extra:flags.append("channel_activity")
        row.update(lost=" ".join(lost),extra=" ".join(extra))
        rear=[i for i,l in enumerate(nl) if l in ("Lrs","Rrs","Ls","Rs","Lss","Rss","Lsr","Rsr")]
        row["rear_labels"]=" ".join(nl[i] for i in rear)
        if not rear:flags.append("rear_labels_unknown")
        row["fixed_min_corr"],row["fixed_max_abs_db"]=relation(a[:,24576:AB],b[:,24576:AB])
        for name,event,end in (("ab",AB,BA),("ba",BA,last)):
            row[name+"_rear_min_corr"],row[name+"_rear_max_abs_db"]=relation(a[rear,event+7680:event+28800],b[rear,event+7680:event+28800])
            row[name+"_stock_periodic_settle_ms"]=convergence(a,event,end,rear)
            row[name+"_candidate_periodic_settle_ms"]=convergence(b,event,end,rear)
        if len(nl)==17:
            for i in range(3):
                loc=7168+i*384
                x=float(np.abs(a[14+i,loc-4:loc+5]).max())
                y=float(np.abs(b[14+i,loc-4:loc+5]).max())
                row[f"stock_aux{i+2}"]=round(x,7)
                row[f"candidate_aux{i+2}"]=round(y,7)
                if (x>1e-4 and y<1e-7) or (y>1e-4 and x<1e-7):flags.append("aux_tag")
    row["flags"]="|".join(dict.fromkeys(flags))
    return row

def run():
    rack,stock,candidate,results=map(lambda s:Path(s).resolve(),sys.argv[1:5])
    results.mkdir(exist_ok=True)
    arch=os.environ["TEST_ARCH"]
    expected=0
    written=[]
    ids=("layout","preset","center","dimension","noc","gate","main_inputs","bus","environment")
    with tempfile.TemporaryDirectory() as temp:
        w=Path(temp)
        shutil.copy(Path(__file__).parent/"fixtures"/"third-AA.xml",w/"reference.xml")
        for compact,layout in [(False,l) for l in range(8)]+[(True,5),(True,6)]:
            for multi in (False,True):
                main=(12 if compact and layout==5 else 14) if multi else 2
                signal(w/"signal",main,not compact)
                for mode in range(6):
                    cases=list(itertools.product(range(2),repeat=3))
                    descriptions=[]
                    for d,ph,g in cases:
                        descriptions.append(dict(zip(ids,(layout,PRESETS[layout],CENTERS[mode],2+d,ph,g,main,
                            "compact" if compact else "full17",os.environ["TEST_ENV"]))))
                    for prefix,plug in (("o",stock),("n",candidate)):
                        lines=[f"signal {prefix}{i} {layout} {mode} {BLOCK} {2 if compact else 1} {d} {ph} {14 if multi else 2} {RATE} 0 {g}\n" for i,(d,ph,g) in enumerate(cases)]
                        def launch(what):
                            (w/"cases").write_text("".join(what))
                            return subprocess.run(["/usr/bin/arch","-"+arch,str(rack),str(plug),str(w),str(w/"cases")],
                                stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,text=True,timeout=600)
                        proc=launch(lines)
                        if proc.returncode:
                            # Preserve unaffected settings if the host rejects one negotiation.
                            for i,line in enumerate(lines):
                                if not (w/f"{prefix}{i}.meta").exists():
                                    single=launch([line])
                                    if single.returncode:
                                        descriptions[i][prefix+"_host_error"]=single.stderr.strip()[-180:]
                    for i,case in enumerate(descriptions):
                        expected+=1
                        if case.get("o_host_error") or case.get("n_host_error"):
                            case["flags"]="host_rejected"
                        else:
                            case.update(analyze(w/f"o{i}",w/f"n{i}",case["gate"]))
                        written.append(case)
                        for prefix in ("o","n"):
                            for suffix in ("",".meta",".timing"):
                                (w/f"{prefix}{i}{suffix}").unlink(missing_ok=True)
                print("Rows",expected,PRESETS[layout],main,flush=True)
                columns=list(dict.fromkeys(k for row in written for k in row))
                with (results/"cases.csv").open("w",newline="") as dest:
                    export=csv.DictWriter(dest,fieldnames=columns);export.writeheader();export.writerows(written)
                summary=dict(cases=expected,flagged=sum(bool(r["flags"]) for r in written),
                    groups=dict(Counter(r["flags"] or "screen_pass" for r in written)),
                    measured_samples=dict(Counter(str(r.get("candidate_frames")) for r in written)),
                    environment=os.environ["TEST_ENV"],scope="Periodic synthetic, offline, room switch in both directions; no listening or realtime claim")
                (results/"summary.json").write_text(json.dumps(summary,indent=2))
    if expected!=960:raise RuntimeError(f"Missing rows: {expected}")
if __name__=="__main__":
    run()
