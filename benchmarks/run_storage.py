#!/usr/bin/env python3
"""Strict durability benchmarks: acknowledge each mutation only after fdatasync."""
import json, os, platform, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tests/integration"))
from test_server import free_port, wait, connect, req
runs=[]
meta={"date_utc":time.strftime("%Y-%m-%dT%H:%M:%SZ",time.gmtime()),"os":platform.platform(),"cpu":next(l.split(":",1)[1].strip() for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")),"logical_cpus":len(os.sched_getaffinity(0)),"compiler":subprocess.check_output(["cc","--version"],text=True).splitlines()[0],"build":"-O2 -g -std=c17 -pthread","threads":4,"storage":"LSM, fdatasync per mutation","memtable_limit":65536,"key_bytes":13,"value_bytes":64,"transport":"IPv4 loopback, one in-flight request/client"}
for work in ("put","get","delete","mixed","scan"):
    for clients in (1,4):
        for trial in range(3):
            with tempfile.TemporaryDirectory() as d:
                root=Path(d);port=free_port();conf=root/"node.conf"
                conf.write_text(f"port={port}\nworker_threads=4\nstorage=lsm\ndata_dir={root/'data'}\nmemtable_size=65536\n")
                p=subprocess.Popen(["build/distributed-db","--config",str(conf)],stderr=subprocess.DEVNULL)
                try:
                    wait(port,p)
                    r=json.loads(subprocess.check_output(["build/db-bench",str(port),str(clients),"300",work],text=True,timeout=120))
                    with connect(port) as s:
                        assert req(s,11)==(0,b"")
                        stats=dict(line.split(b"=") for line in req(s,10)[1].splitlines())
                    runs.append(dict(r,repeat=trial+1,dataset_keys=clients*(300 if work=="put" else 310),compactions=int(stats[b"compactions"])))
                    print(work,clients,trial+1,r["ops_sec"],flush=True)
                finally:
                    p.terminate();p.wait(timeout=15);assert p.returncode==0
Path("benchmarks/storage_results.json").write_text(json.dumps({"environment":meta,"network":runs},indent=2)+"\n")
