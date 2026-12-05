"""Interleaved, paced renders. Score only after common latency compensation."""
import json
import os
import platform
import sys
from itertools import combinations
import numpy as np
from compare_rooms import aligned, settlement, similarity
from verify import arch, work, fixtures, render, onsets, original, plugin

def departure(x, source, event):
    threshold=max(1e-6,5*float(np.max(np.abs(x[-2:,event-2400:event]-source[-2:,event-2400:event]))))
    delta=np.max(np.abs(x[-2:,event:event+48000]-source[-2:,event:event+48000]),axis=0)
    hits=np.flatnonzero(delta>threshold)
    return {"ms": float(hits[0]/48) if len(hits) else None, "threshold":threshold}

def main():
    data={"host":arch,"machine":platform.machine(),"rows":[],"latency":[]}
    report=work/"scores.json"
    raw=np.fromfile(fixtures/"probe.pcm","<f4").reshape(-1,2,256).transpose(1,0,2).reshape(2,-1)
    source=onsets(raw)[0]
    for layout in [6,5]:
        for mode in (0,4,8,9):
            os.environ["ZAURO_ROOM_DIAG"]=str(mode)
            lag,pcm=render(plugin,f"probe{mode}",layout,"probe-AA")
            got=[i-source for i in onsets(pcm[:3])]
            data["latency"].append([layout,mode,lag,got])
            if lag!=959 or got!=[959]*3:raise RuntimeError(f"Latency {lag} {got}")
        for song in ("third","qui"):
            fixed={}
            for mode in (-1,0,4,8,9):
                for room in "AB":
                    fixed[mode,room]=aligned(original if mode==-1 else plugin,f"fixed{mode}",layout,f"{song}-{room*2}",max(0,mode))
            for direction in ("AB","BA"):
                case=f"{song}-{direction}"
                event=int((fixtures/(case+".automation")).read_text().split()[0])
                window=slice(event+7680,event+28800)
                recordings={mode:[] for mode in (-1,0,4,8,9)}
                calls={mode:[] for mode in recordings}
                rounds=3 if (layout,song,direction) in [(6,"third","AB"),(5,"qui","BA")] else 2
                for repeat in range(rounds):
                    order=list(recordings)
                    if repeat==1:order.reverse()
                    if repeat==2:order=order[2:]+order[:2]
                    for mode in order:
                        tag=f"mode{mode}r{repeat}"
                        pcm=aligned(original if mode==-1 else plugin,tag,layout,case,max(0,mode))
                        recordings[mode].append(pcm)
                        fields=(work/str(pcm.shape[0])/case/(tag+".meta")).read_text().splitlines()[0].split()
                        ticks=np.fromfile(work/str(pcm.shape[0])/case/(tag+".timing"),"<f8")
                        region=ticks[event//256:(event+28800)//256]
                        calls[mode].append({"misses":int(fields[6]),"p99_us":float(fields[3]),"switch_misses":int(np.sum(region>256/48000*1e6)),"switch_max_us":float(max(region))})
                stock=recordings[-1]
                comp=lambda a,b: similarity(a[-2:,window],b[-2:,window])
                row={"layout":"13.1" if layout==6 else "7.1.4","case":case,
                     "stock_repeat_pct":[comp(a,b) for a,b in combinations(stock,2)],
                     "stock_settle_ms":[settlement(a,fixed[-1,direction[-1]],event) for a in stock],
                     "stock_departure":[departure(a,fixed[-1,direction[0]],event) for a in stock],
                     "stock_callbacks":calls[-1],"modes":{}}
                for mode in (0,4,8,9):
                    reps=[]
                    for i,c in enumerate(recordings[mode]):
                        reps.append({"rear_pct":[comp(c,s) for s in stock],
                                     "center_max_delta":float(np.max(abs(c[2]-recordings[0][0][2]))),
                                     "center_repeat_delta":float(np.max(abs(c[2]-recordings[mode][0][2]))),
                                     "rear_before_pct":similarity(c[-2:,event-7200:event-2400],stock[0][-2:,event-7200:event-2400]),
                                     "rear_curve":[round(similarity(c[-2:,event+t:event+t+1920],stock[0][-2:,event+t:event+t+1920]),2) for t in range(0,28800,1920)],
                                     "depart":departure(c,fixed[mode,direction[0]],event),
                                     "settle_ms":settlement(c,fixed[mode,direction[-1]],event),"callbacks":calls[mode][i]})
                    row["modes"][str(mode)]=reps
                data["rows"].append(row);report.write_text(json.dumps(data,indent=2))
                print(row["layout"],case,{k:min(min(r["rear_pct"]) for r in v) for k,v in row["modes"].items()},flush=True)

if __name__=="__main__":main()

