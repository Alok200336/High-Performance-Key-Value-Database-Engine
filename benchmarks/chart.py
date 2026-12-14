#!/usr/bin/env python3
"""Generate a static, accessible SVG from raw measured Phase 1 trials."""
import json,statistics
from pathlib import Path
data=json.loads(Path("benchmarks/results.json").read_text())["network"]
work=("put","get","delete","scan","mixed");clients=(1,4,16);colors=("#0f766e","#2563eb","#7c3aed")
rows={(w,c):statistics.median(x["ops_sec"] for x in data if x["mode"]=="vectored" and x["workload"]==w and x["clients"]==c) for w in work for c in clients}
top=max(rows.values());axis=350000 if top<=350000 else (int(top/100000)+1)*100000
svg=['<svg xmlns="http://www.w3.org/2000/svg" width="940" height="550" viewBox="0 0 940 550" role="img" aria-labelledby="title desc">','<title id="title">Phase 1 throughput by client concurrency</title>','<desc id="desc">Median operations per second from three measured loopback trials per workload and concurrency. Scan throughput is significantly lower.</desc>','<rect width="940" height="550" fill="#fff"/>','<g font-family="system-ui, sans-serif" fill="#142432">','<text x="28" y="34" font-size="23" font-weight="700">Phase 1 throughput · median ops/s</text>','<text x="28" y="57" font-size="14" fill="#495c69">4 server workers · 64-byte values · 1,500 operations/client · 3 measured trials</text>']
origin=152;width=650
for c,col in zip(clients,colors):
    x=28+(clients.index(c)*145);svg.append(f'<rect x="{x}" y="76" width="18" height="14" rx="3" fill="{col}"/><text x="{x+25}" y="88" font-size="13">{c} client{"s" if c>1 else ""}</text>')
for i in range(8):
    value=axis*i/7;x=origin+width*i/7
    svg.append(f'<line x1="{x}" y1="110" x2="{x}" y2="500" stroke="#dce4e9"/><text x="{x}" y="523" text-anchor="middle" font-size="12">{value/1000:.0f}k</text>')
for wi,w in enumerate(work):
    start=117+wi*77
    svg.append(f'<text x="28" y="{start+32}" font-size="16" font-weight="600">{w.upper()}</text>')
    for j,c in enumerate(clients):
        y=start+j*22;value=rows[w,c];length=value/axis*width
        svg.append(f'<rect x="{origin}" y="{y}" width="{length:.2f}" height="17" rx="3" fill="{colors[j]}"/><text x="{origin+length+7:.1f}" y="{y+13}" font-size="12" font-weight="600">{value:,.0f}</text>')
svg.append('</g></svg>')
Path("benchmarks/throughput.svg").write_text('\n'.join(svg)+'\n')
