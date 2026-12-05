"""Paced music follow-up for the three representative synthetic anomalies."""
import csv
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
import xml.etree.ElementTree as ET

import numpy as np
from preset_matrix import BLOCK,RATE

def metrics(a,b):
    a=a.astype("d");b=b.astype("d")
    aa=(a*a).sum(axis=1);bb=(b*b).sum(axis=1)
    valid=(aa>1e-10)&(bb>1e-10)
    if not valid.all():return None,None,None
    cos=(a*b).sum(axis=1)/np.sqrt(aa*bb)
    delta=10*np.log10(bb/aa)
    return round(float(cos.min()),7),round(float(delta[0]),4),round(float(delta[1]),4)

def settle(x,fixed,event):
    last=0
    for start in range(event,event+100800,2400):
        a=x[:,start:start+2400];b=fixed[:,start:start+2400]
        if np.sqrt(np.mean((a-b)**2))>max(1e-6,.01*np.sqrt(np.mean(b*b))):last=start-event+2400
    return last/48

def run():
    rack,stock,candidate,d=[Path(x).resolve() for x in sys.argv[1:5]]
    d.mkdir(exist_ok=True);fx=Path(__file__).parent/"fixtures";env=os.environ["TEST_ENV"]
    records=[]
    with tempfile.TemporaryDirectory() as folder:
        w=Path(folder);(w/"paced.txt").touch()
        for layout in (5,6):
            for song in ("third","qui"):
                event=int((fx/(song+"-AB.automation")).read_text().split()[0])
                num=event+106496
                with (fx/(song+".pcm")).open("rb") as f: buf=f.read(num*2*4)
                if len(buf)!=num*8:raise RuntimeError("Insufficient stereo PCM")
                (w/"song").write_bytes(buf)
                for room,gate in [(8,1),(9,0),(0,0)]:
                    signals={}
                    lags={}
                    for name,plugin,initial,switch in (
                            ("stockfixed",stock,room,False),("trialfixed",candidate,room,False),
                            ("stock1",stock,2,True),("trial1",candidate,2,True),
                            ("trial2",candidate,2,True),("stock2",stock,2,True)):
                        root=ET.parse(fx/(song+"-AA.xml"))
                        root.find(".//*[@id='ambience']").set("value",str(initial/16))
                        root.write(w/"reference.xml",encoding="utf-8")
                        (w/"song.automation").write_text(f"{event} Ambience {room/16}\n" if switch else "")
                        (w/"cases").write_text(f"song take {layout} 3 256 2 1 0 2 48000 0 {gate}\n")
                        subprocess.run(["/usr/bin/arch","-"+os.environ["TEST_ARCH"],str(rack),str(plugin),str(w),str(w/"cases")],check=True,timeout=40)
                        lines=(w/"take.meta").read_text().splitlines()
                        lag=int(lines[0].split()[1])
                        vals={k:v for k,v in (line.split("=",1) for line in lines[1:] if "=" in line)}
                        labels=next(line.split() for line in lines[1:] if "=" not in line and line.strip())
                        if float(vals["gate"])!=gate or lag!=(4351 if name.startswith("stock") else 959):raise ValueError((name,lag,vals))
                        rear=[labels.index(k) for k in ("Lrs","Rrs")]
                        x=np.fromfile(w/"take",dtype="<f4").reshape(-1,len(labels),256).transpose(1,0,2).reshape(len(labels),-1)
                        signals[name]=x[rear,lag:]
                        if not np.isfinite(signals[name]).all():raise RuntimeError("Nonfinite PCM")
                        lags[name]=lag
                    r=dict(environment=env,layout="7.1.4" if layout==5 else "13.1",song=song,
                           source=2,destination=room,gate=gate,candidate_frames=lags["trial1"],stock_frames=lags["stock1"])
                    for side in ("trial","stock"):
                        for repeat in (1,2):
                            r[f"{side}{repeat}_settle_ms"]=settle(signals[f"{side}{repeat}"],signals[side+"fixed"],event)
                    for pair,left,right in (("trial_stock","stock1","trial1"),("stock_repeat","stock1","stock2"),("trial_repeat","trial1","trial2"),("fixed_trial_stock","stockfixed","trialfixed")):
                        for win,lo,hi in (("early",7680,28800),("late",72000,96000)):
                            region=slice(event+lo,event+hi)
                            c,l,h=metrics(signals[left][:,region],signals[right][:,region])
                            r[f"{pair}_{win}_min_cos"]=c;r[f"{pair}_{win}_left_db"]=l;r[f"{pair}_{win}_right_db"]=h
                    records.append(r)
                    with (d/"music.csv").open("w",newline="") as f:
                        writer=csv.DictWriter(f,fieldnames=records[0]);writer.writeheader();writer.writerows(records)
                    print(env,layout,song,room,gate,r["trial_stock_late_min_cos"],r["trial1_settle_ms"],flush=True)
    (d/"music-summary.json").write_text(json.dumps(dict(rows=len(records),min_late_cos=min(r["trial_stock_late_min_cos"] for r in records),
        max_trial_settle_ms=max(max(r["trial1_settle_ms"],r["trial2_settle_ms"]) for r in records)),indent=2))
if __name__=="__main__":run()

