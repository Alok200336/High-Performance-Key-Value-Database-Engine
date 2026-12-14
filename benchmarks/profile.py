#!/usr/bin/env python3
"""Process resource snapshots and duration-controlled sustained C load."""
import argparse,json,os,platform,subprocess,sys,tempfile,time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tests/integration"))
from test_server import free_port,wait,connect,req
def snapshot(pid):
    process=Path(f"/proc/{pid}")
    status=dict(line.split(":",1) for line in (process/"status").read_text().splitlines() if ":" in line)
    stat=(process/"stat").read_text().rsplit(")",1)[1].split()
    ctx=[0,0]
    for thread in (process/"task").iterdir():
        try:
            t=dict(line.split(":",1) for line in (thread/"status").read_text().splitlines() if ":" in line)
            ctx[0]+=int(t["voluntary_ctxt_switches"]);ctx[1]+=int(t["nonvoluntary_ctxt_switches"])
        except FileNotFoundError:pass
    return {"rss_kib":int(status["VmRSS"].split()[0]),"peak_rss_kib":int(status["VmHWM"].split()[0]),
            "anonymous_rss_kib":int(status["RssAnon"].split()[0]),"cpu_seconds":(int(stat[11])+int(stat[12]))/os.sysconf("SC_CLK_TCK"),
            "threads":int(status["Threads"]),"fds":len(list((process/"fd").iterdir())),
            "voluntary_switches":ctx[0],"involuntary_switches":ctx[1]}
def main():
    p=argparse.ArgumentParser();p.add_argument("--duration",type=float,default=10);p.add_argument("--clients",type=int,default=64);p.add_argument("--ops",type=int,default=1000);p.add_argument("--connections",type=int,default=1000);args=p.parse_args()
    assert 0<args.duration<=3600 and 1<=args.clients<=1024 and 10<=args.ops<=1000000 and 1<=args.connections<=4096
    metadata={"date_utc":time.strftime("%Y-%m-%dT%H:%M:%SZ",time.gmtime()),"os":platform.platform(),"cpu":next(l.split(":",1)[1].strip() for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")),"logical_cpus":len(os.sched_getaffinity(0)),"compiler":subprocess.check_output(["cc","--version"],text=True).splitlines()[0],"build":"-O2 -g -std=c17 -pthread","mode":"volatile; vectored responses", "threads":4,"keys_per_client":args.ops+10,"configured_seconds":args.duration,"key_bytes":13,"value_bytes":64,"workload":"70% GET / 30% PUT, fresh connections and preload every round"}
    with tempfile.TemporaryDirectory() as d:
        port=free_port();conf=Path(d)/"test.conf";conf.write_text(f"port={port}\nworker_threads=4\nidle_timeout_seconds=120\n")
        proc=subprocess.Popen(["build/distributed-db","--config",str(conf)],stderr=subprocess.DEVNULL)
        try:
            wait(port,proc);time.sleep(.05);before=snapshot(proc.pid);sockets=[]
            try:
                for _ in range(args.connections):sockets.append(connect(port))
                for s in sockets:assert req(s,8)==(0,b"PONG")
                open_connections=snapshot(proc.pid)
            finally:
                for s in sockets:s.close()
            time.sleep(.1)
            with connect(port) as s:assert req(s,7)==(0,b"")
            load_before=snapshot(proc.pid);start=time.monotonic();runs=[]
            while time.monotonic()-start<args.duration:
                r=json.loads(subprocess.check_output(["build/db-bench",str(port),str(args.clients),str(args.ops),"mixed"],text=True,timeout=120));runs.append(r)
                print(f"Round {len(runs)}: {r['ops_sec']:.0f} ops/s P99 {r['p99_us']:.1f} us",flush=True)
            elapsed=time.monotonic()-start;load_after=snapshot(proc.pid)
            with connect(port) as s:
                count=int(req(s,6)[1]);assert count==args.clients*(args.ops+10)
                stats=dict(x.split(b"=") for x in req(s,10)[1].splitlines())
                assert int(stats[b"pool_live"])==count
            result={"environment":metadata,"connection_count":args.connections,"idle_baseline":before,"idle_open_connections":open_connections,"load_before":load_before,"load_after":load_after,"wall_seconds_including_preload":elapsed,"total_timed_ops":sum(x["operations"] for x in runs),"client_count":args.clients,"runs":runs,"keys_after":count,"cpu_percent_one_core_equivalent":100*(load_after["cpu_seconds"]-load_before["cpu_seconds"])/elapsed,"pool_stats":{k.decode():int(v) for k,v in stats.items()}}
            Path("benchmarks/profile_results.json").write_text(json.dumps(result,indent=2)+"\n")
        finally:
            proc.terminate();proc.wait(timeout=15);assert proc.returncode==0
    print("Saved benchmarks/profile_results.json")
if __name__=="__main__":main()
