"""Measure the Universal VST3 in the requested host architecture, with no sound device."""
from pathlib import Path
import json, shutil, subprocess, sys, platform
import numpy as np

arch, host, plugin, original, dest = sys.argv[1:]
work = Path(dest).resolve()
work.mkdir(parents=True, exist_ok=True)
fixtures = Path(__file__).resolve().parent / 'fixtures'
def render(module, tag, layout, case, center_mode=3):
    n = 12 if layout == 5 else 14
    p = work / str(n) / case
    p.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(fixtures / (case + '.xml'), p / 'reference.xml')
    shutil.copyfile(fixtures / (case.split('-')[0] + '.pcm'), p / 'signal')
    au = fixtures / (case + '.automation')
    if au.exists():
        shutil.copyfile(au, p / 'signal.automation')
    (p / 'paced.txt').touch()
    (p / 'cases').write_text(f'signal {tag} {layout} {center_mode} 256 0 1 0 2\n')
    subprocess.run(['/usr/bin/arch', '-' + arch, host, module, str(p), str(p / 'cases')],check=True,timeout=75)
    frames,delay,*_ = (p / (tag + '.meta')).read_text().splitlines()[0].split()
    y = np.fromfile(p / tag, '<f4').reshape(-1,n,256).transpose(1,0,2).reshape(n,-1)
    assert y.shape[1]==int(frames) and np.isfinite(y).all()
    return int(delay), y
def onsets(y):
    return [int(np.flatnonzero(abs(ch[23600:40000])>1e-6)[0])+23600 for ch in y]
def settle(sw, fixed):
    end = min(sw.shape[1],fixed.shape[1])
    last = 0
    for i in range(87040,end-2399,2400):
        a=sw[-2:,i:i+2400].astype('d'); b=fixed[-2:,i:i+2400].astype('d')
        if np.sqrt(np.mean((a-b)**2))>max(1e-6,.01*np.sqrt(np.mean(b*b))):last=i-87040+2400
    return last/48
def main():
    results = {}; errors=[]
    raw=np.fromfile(fixtures/'probe.pcm','<f4').reshape(-1,2,256).transpose(1,0,2).reshape(2,-1)
    source=onsets(raw)[0]
    for l in [5,6]:
        delay,y=render(plugin,'probe',l,'probe-AA')
        lag=[i-source for i in onsets(y[:3])]
        r=results[str(l)]={'latency_reported':delay,'FL_FR_C_pcm_samples':lag,'channel_order':(work/str(y.shape[0])/'probe-AA'/'probe.meta').read_text().splitlines()[-1].split()}
        if delay!=959 or lag!=[959]*3:errors.append((l,'latency',lag))
        def aligned(m,t,case):
            d,v=render(m,t,l,case)
            return v[:,d:d+v.shape[1]-4352]
        for ab in ('BA','AB'):
            case='third-'+ab
            fs='third-'+ab[-1]*2
            z=aligned(plugin,'fixed',fs);o=aligned(original,'stock',case)
            f=aligned(original,'stockfixed',fs); expected=settle(o,f)
            r[ab]={'stock_stable_ms':expected,'stock_repeats_ms':[expected],'runs':[]}
            for ref in range(2):
                original_repeat=aligned(original,'stockrepeat'+str(ref),case)
                r[ab]['stock_repeats_ms'].append(settle(original_repeat,f))
            for i in range(3):
                c=aligned(plugin,'test'+str(i),case);sl=slice(87040+7680,87040+28800)
                a=o[-2:,sl].astype('d').ravel();b=c[-2:,sl].astype('d').ravel()
                corr=100*np.dot(a,b)/(np.linalg.norm(a)*np.linalg.norm(b));ms=settle(c,z)
                r[ab]['runs'].append({'stable_ms':ms,'cosine_pct':float(corr)})
                if ms!=expected or (ab=='BA' and (ms!=450 or corr<94)) or (ab=='AB' and corr<94.5):errors.append((l,ab,ms,float(corr)))
    (work/'verification.json').write_text(json.dumps({'host_arch':arch,'hardware':platform.machine(),'rows':results,'errors':errors},indent=2))
    if errors:raise SystemExit(str(errors))
if __name__=='__main__':main()
