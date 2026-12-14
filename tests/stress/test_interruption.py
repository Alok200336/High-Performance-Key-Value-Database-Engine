#!/usr/bin/env python3
"""Sustained multi-client writes survive follower outage and leader restart.
Retry only idempotent identical PUTs, including ambiguous network failures."""
import concurrent.futures, socket, sys, tempfile, threading, time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"distributed"))
from test_cluster import launch,stop,equal
from test_server import free_port,connect,req
def test():
    with tempfile.TemporaryDirectory() as d:
        root=Path(d);ports={i:free_port() for i in (1,2,3)}
        processes={};condition=threading.Condition();acks=0;retries=0
        def writer(i):
            nonlocal acks,retries
            s=None
            try:
                for j in range(160):
                    k=f"worker{i:02}-{j:04}".encode();v=k+b":value"
                    deadline=time.monotonic()+20
                    while True:
                        try:
                            if s is None:s=connect(ports[1])
                            assert req(s,1,k,v)==(0,b"")
                            break
                        except (OSError,EOFError):
                            if s:s.close()
                            s=None
                            with condition:retries+=1
                            if time.monotonic()>deadline:raise
                            time.sleep(.025)
                    with condition:acks+=1;condition.notify_all()
                    time.sleep(.002)
            finally:
                if s:s.close()
        def wait_acks(n):
            with condition:assert condition.wait_for(lambda:acks>=n,timeout=15),acks
        try:
            processes[1]=launch(root,ports,1);processes[2]=launch(root,ports,2);processes[3]=launch(root,ports,3)
            start=time.monotonic()
            with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
                futures=[pool.submit(writer,i) for i in range(8)]
                wait_acks(50);stop(processes.pop(2),kill=True)
                wait_acks(150);stop(processes.pop(1),kill=True)
                time.sleep(.25);processes[1]=launch(root,ports,1)
                processes[2]=launch(root,ports,2)
                for f in futures:f.result(timeout=25)
            model={f"worker{i:02}-{j:04}".encode():f"worker{i:02}-{j:04}:value".encode() for i in range(8) for j in range(160)}
            assert acks==1280 and retries>0
            for node in (1,2,3):equal(ports[node],model)
            elapsed=time.monotonic()-start
            print(f"PASS interruption stress: {acks} acknowledged PUTs, {retries} reconnect/retries, 3 nodes converged in {elapsed:.3f}s")
        finally:
            for p in processes.values():stop(p)
if __name__=="__main__":test()
