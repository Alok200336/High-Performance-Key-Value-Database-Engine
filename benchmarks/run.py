#!/usr/bin/env python3
"""Reproducible loopback runs; output retains every individual observation."""
import json, os, platform, random, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tests/integration"))
from test_server import free_port, wait, connect, req
def main():
    runs=[]
    cpu=next((l.split(":",1)[1].strip() for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")),"unknown")
    metadata={"date_utc":time.strftime("%Y-%m-%dT%H:%M:%SZ",time.gmtime()),"os":platform.platform(),"cpu":cpu,"logical_cpus":len(os.sched_getaffinity(0)),"compiler":subprocess.check_output(["cc","--version"],text=True).splitlines()[0],"build":"Make default release: -O2 -g -std=c17 -pthread","transport":"IPv4 TCP localhost, TCP_NODELAY, closed-loop one in-flight request per client","threads":4,"value_bytes":64,"key_bytes":13,"seed":2026,"repetitions":3}
    try: metadata["cpu_quota"]=Path("/sys/fs/cgroup/cpu.max").read_text().strip()
    except OSError: pass
    # All five workloads, 1/4/16 clients, three repeats. Contiguous comparisons for GET and SCAN.
    plan=[(m,w,c,r) for m,ws in (("vectored",("put","get","delete","scan","mixed")),("contiguous",("get","scan"))) for w in ws for c in (1,4,16) for r in range(3)]
    random.Random(2026).shuffle(plan)
    with tempfile.TemporaryDirectory() as d:
        for mode,work,clients,repeat in plan:
            port=free_port();conf=Path(d)/"bench.conf";conf.write_text(f"port={port}\nworker_threads=4\nio_mode={mode}\nidle_timeout_seconds=120\n")
            with open(Path(d)/"server.log","w+") as log:
                p=subprocess.Popen(["build/distributed-db","--config",str(conf)],stderr=log)
                try:
                    wait(port,p)
                    row=json.loads(subprocess.check_output(["build/db-bench",str(port),str(clients),"1500",work],text=True,timeout=120))
                    row.update(mode=mode,repeat=repeat+1,dataset_keys=clients*(1500 if work=="put" else 1510))
                    with connect(port) as s: row["remaining_keys"]=int(req(s,6)[1])
                    row["rss_kib"]=int(next(l.split()[1] for l in Path(f"/proc/{p.pid}/status").read_text().splitlines() if l.startswith("VmRSS:")))
                    runs.append(row)
                finally:
                    p.terminate();p.wait(timeout=10)
                    if p.returncode: raise RuntimeError("server failed")
            print(f"{mode} {work} {clients} clients trial {repeat+1}: {row['ops_sec']:.0f} ops/s",flush=True)
    alloc=[]
    for repeat in range(3):
        for line in subprocess.check_output(["build/allocator-bench"],text=True).splitlines():
            alloc.append(dict(json.loads(line),repeat=repeat+1))
    report={"environment":metadata,"network":runs,"allocator":alloc}
    Path("benchmarks/results.json").write_text(json.dumps(report,indent=2)+"\n")
    print("Saved benchmarks/results.json")
if __name__=="__main__":main()
