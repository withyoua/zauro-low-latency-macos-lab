"""File-only VST3 comparison at 48 kHz. Retain numbers, never the music."""
import json
import os
import platform
import sys
from itertools import combinations
from pathlib import Path
import numpy as np
from verify import arch, host, plugin, original, work, fixtures, render, onsets


def aligned(module, tag, layout, case, variant):
    os.environ["ZAURO_ROOM_DIAG"] = str(variant)
    lag, pcm = render(module, tag, layout, case)
    if lag != (4351 if module == original else 959):
        raise ValueError(f"Unexpected alignment {lag} in {tag}")
    return pcm[:, lag:lag + pcm.shape[1] - 4352]


def similarity(a, b):
    a, b = (v.astype("d").ravel() for v in (a, b))
    denom = np.linalg.norm(a) * np.linalg.norm(b)
    if denom < 1e-12:
        raise ValueError("Silent or empty comparison")
    return round(float(100 * np.dot(a, b) / denom), 4)


def settlement(pcm, fixed, change):
    last = 0
    for i in range(change, min(pcm.shape[1], fixed.shape[1]) - 2399, 2400):
        a, b = pcm[-2:, i:i+2400], fixed[-2:, i:i+2400]
        if np.sqrt(np.mean((a-b)**2)) > max(1e-6, .01*np.sqrt(np.mean(b*b))):
            last = i - change + 2400
    return last / 48


def main():
    raw = np.fromfile(fixtures / "probe.pcm", "<f4").reshape(-1,2,256).transpose(1,0,2).reshape(2,-1)
    source = onsets(raw)[0]
    data = {"host": arch, "machine": platform.machine(), "rate_hz": 48000, "block": 256, "rows":[]}
    report = work / "scores.json"
    for layout in [6, 5]:
        for mode in (0, 4, 5, 6):
            os.environ["ZAURO_ROOM_DIAG"] = str(mode)
            lag, pcm = render(plugin, f"probe{mode}", layout, "probe-AA")
            got = [v-source for v in onsets(pcm[:3])]
            data.setdefault("latency", []).append([layout,mode,lag,got])
            if lag != 959 or got != [959]*3:
                raise ValueError(f"Latency {got}")
        for song in ["third", "qui"]:
            for direction in ["AB","BA"]:
                case = f"{song}-{direction}"
                fixed_case = f"{song}-{direction[-1]*2}"
                change = int((fixtures/(case+".automation")).read_text().split()[0])
                window = slice(change+7680, change+28800)
                fixed_stock = aligned(original,"fixed_stock",layout,fixed_case,0)
                stocks = [aligned(original,f"stock{i}",layout,case,0) for i in range(3)]
                refs = [s[-2:,window] for s in stocks]
                stock_scores = [similarity(a,b) for a,b in combinations(refs,2)]
                row = {"layout": "13.1" if layout==6 else "7.1.4", "case":case,
                       "stock_repeat_pct": stock_scores,
                       "stock_settle_ms":[settlement(s,fixed_stock,change) for s in stocks],"modes":{}}
                data["rows"].append(row)
                for mode in (0,4,5,6):
                    fixed = aligned(plugin,f"fixed{mode}",layout,fixed_case,mode)
                    for repeat in range(2):
                        p = aligned(plugin,f"mode{mode}r{repeat}",layout,case,mode)
                        if mode == 0 and repeat == 0:
                            center = p[2].copy()
                        row["modes"].setdefault(str(mode),[]).append({
                            "rear_pct":[similarity(a,p[-2:,window]) for a in refs],
                            "center_max_delta":float(np.max(np.abs(p[2]-center))),
                            "settle_ms":settlement(p,fixed,change)})
                report.write_text(json.dumps(data,indent=2))
                print(row["layout"], case, {m:min(min(r["rear_pct"]) for r in reps) for m,reps in row["modes"].items()},flush=True)

if __name__=="__main__":
    main()

