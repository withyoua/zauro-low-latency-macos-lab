"""Single paced case with independent held-B and switched renders for each engine."""
import csv
import itertools
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
import numpy as np

RATE=48000
BLOCK=256
def compare(a,b,event):
    end=min(a.shape[-1], b.shape[-1])
    intervals=[]
    for i in range(event,end-2399,2400):
        x=a[:,i:i+2400];y=b[:,i:i+2400]
        norm=float(np.sqrt(np.mean(y*y)))
        delta=float(np.sqrt(np.mean((x-y)**2)))
        intervals.append((i-event+2400,delta/max(1e-6,norm),delta>max(1e-6,.01*norm)))
    bad=[(dx,e) for dx,e,hit in intervals if hit]
    post=slice(event+57600,event+96000)
    x=a[:,post].astype("d").ravel();y=b[:,post].astype("d").ravel()
    match=float(x@y)/max(1e-12,float(np.linalg.norm(x)*np.linalg.norm(y)))
    def local_ratio(time):
        return next((round(e,7) for dx,e,_ in intervals if dx==2400*int(round(time/50))),None)
    return dict(settle_ms=bad[-1][0]/48 if bad else 0.,last_bad_rms_ratio=bad[-1][1] if bad else 0.,
                late_bad_50ms_windows=sum(dx>72000 for dx,e in bad),post_corr=round(match,7),
                rms_1750=local_ratio(1750),rms_1800=local_ratio(1800),rms_1850=local_ratio(1850),rms_1900=local_ratio(1900))
def main():
    rack,stock,trial,out=map(lambda s:Path(s).resolve(),sys.argv[1:5]);out.mkdir(exist_ok=True)
    fixtures=Path(__file__).parent/"fixtures"
    event=int((fixtures/"qui-AB.automation").read_text().split()[0])
    with tempfile.TemporaryDirectory() as temp:
        w=Path(temp);(w/"paced.txt").touch();shutil.copyfile(fixtures/"qui.pcm",w/"source")
        sets={"stock":{},"diag0":{},"diag8":{}}
        budgets=[]
        groups=list(sets)
        for k,labels in enumerate((("f1","s1"),("s2","f2"))):
            for j in range(6):
                engine=groups[(j+k)%3]
                label=labels[(j//3+groups.index(engine))%2]
                env=dict(os.environ)
                if engine=="stock":env.pop("ZAURO_ROOM_DIAG",None)
                else:env["ZAURO_ROOM_DIAG"]=engine[-1]
                module=stock if engine=="stock" else trial
                if label[0]=="f":
                    shutil.copyfile(fixtures/"qui-BB.xml",w/"reference.xml")
                    (w/"source.automation").unlink(missing_ok=True)
                else:
                    shutil.copyfile(fixtures/"qui-AB.xml",w/"reference.xml")
                    shutil.copyfile(fixtures/"qui-AB.automation",w/"source.automation")
                (w/"cases").write_text("source take 5 3 256 0 1 0 2\n")
                subprocess.run(["/usr/bin/arch","-x86_64",str(rack),str(module),str(w),str(w/"cases")],env=env,check=True,timeout=35)
                lines=(w/"take.meta").read_text().splitlines()
                d=int(lines[0].split()[1]);desired=(4351 if engine=="stock" else 959)
                if d!=desired:raise ValueError((engine,label,d))
                labels_out=lines[-1].split()
                if labels_out[-2:]!=["Lrs","Rrs"]:raise ValueError(labels_out)
                audio=np.fromfile(w/"take",dtype="<f4").reshape(-1,12,256).transpose(1,0,2).reshape(12,-1)
                sets[engine][label]=audio[-2:,d:].copy()
                if not np.isfinite(sets[engine][label]).all():raise ValueError("Nonfinite")
                t=np.fromfile(w/"take.timing","<f8");deadline=BLOCK*1e6/RATE
                event_idx=(event+d)//BLOCK
                after=t[event_idx+(RATE*16//10)//BLOCK:event_idx+(RATE*2)//BLOCK+1]
                budgets.append(dict(engine=engine,take=label,samples=d,blocks=len(t),deadline_us=deadline,
                      late_callbacks=int(np.sum(t>deadline)),max_us=round(float(np.max(t)),2),
                      late_callbacks_1600_2000=int(np.sum(after>deadline)),max_us_1600_2000=round(float(after.max()),2)))
        rows=[]
        for name,takes in sets.items():
            if set(takes)!={"f1","f2","s1","s2"}:raise ValueError(list(takes))
            for left,right in (("f1","f2"),("s1","s2"),*itertools.product(("s1","s2"),("f1","f2"))):
                rows.append(dict(engine=name,left=left,right=right,**compare(takes[left],takes[right],event)))
        cross=[]
        for label in ("s1","s2","f1","f2"):
            for first,second in (("stock","diag0"),("stock","diag8"),("diag0","diag8")):
                sl=slice(event+57600,event+96000)
                a=sets[first][label][:,sl].astype("d");b=sets[second][label][:,sl].astype("d")
                cross.append(dict(take=label,first=first,second=second,rms_ratio=float(np.linalg.norm(a-b)/np.linalg.norm(a)),
                       cosine=float(np.vdot(a,b)/(np.linalg.norm(a)*np.linalg.norm(b)))))
        for filename,items in (("fixed-comparisons.csv",rows),("callback-budgets.csv",budgets),("matched-engines.csv",cross)):
            with (out/filename).open("w",newline="") as f:
                writer=csv.DictWriter(f,fieldnames=items[0]);writer.writeheader();writer.writerows(items)
        summary={n:dict(fixed_repeat_ms=next(r["settle_ms"] for r in rows if r["engine"]==n and (r["left"],r["right"])==("f1","f2")),
                       switch_x_fixed_ms=[r["settle_ms"] for r in rows if r["engine"]==n and r["left"][0]=="s" and r["right"][0]=="f"]) for n in groups}
        (out/"reference-summary.json").write_text(json.dumps(summary,indent=2));print(summary)
if __name__=="__main__":main()

