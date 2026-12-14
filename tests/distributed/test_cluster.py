#!/usr/bin/env python3
import concurrent.futures, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"integration"))
from test_server import free_port, wait, connect, req, scan
SERVER=sys.argv[1]
def status(s):
    code,body=req(s,12);assert code==0;return body
def launch(root,ports,i,role=None):
    conf=root/f"node{i}.conf";conf.write_text(f"port={ports[i]}\nworker_threads=4\nstorage=lsm\nmemtable_size=4096\ndata_dir={root/f'db{i}'}\ncluster_id=integration\nnode_id={i}\nleader_id=1\nleader_port={ports[1]}\nleader_host=127.0.0.1\ncluster_nodes=1,2,3\nrole={role or ('leader' if i==1 else 'follower')}\n")
    p=subprocess.Popen([SERVER,"--config",str(conf)],stderr=subprocess.PIPE)
    try:wait(ports[i],p)
    except Exception:
        if p.poll() is None:p.kill()
        _,log=p.communicate();raise RuntimeError(log)
    return p
def stop(p,kill=False):
    if p.poll() is None:
        (p.kill if kill else p.terminate)()
    _,log=p.communicate(timeout=20)
    assert p.returncode==(-9 if kill else 0),log
    assert b"ERROR: AddressSanitizer" not in log and b"runtime error:" not in log,log
def await_state(port,fun,timeout=12):
    end=time.monotonic()+timeout
    while time.monotonic()<end:
        try:
            with connect(port) as s:
                if fun(s):return
        except (OSError,EOFError):pass
        time.sleep(.05)
    raise AssertionError(f"not converged on {port}")
def equal(port,model):
    def check(s):
        code,body=req(s,4,b"\0",b"\xff")
        return code==0 and scan(body)==sorted(model.items())
    await_state(port,check)
def test():
    with tempfile.TemporaryDirectory() as d:
        root=Path(d);ports={i:free_port() for i in (1,2,3)}
        model={};processes={}
        try:
            processes[1]=launch(root,ports,1)
            with connect(ports[1]) as s:
                for i in range(60):
                    k=f"init{i:03}".encode();v=bytes([i])*100;assert req(s,1,k,v)==(0,b"");model[k]=v
            processes[2]=launch(root,ports,2);processes[3]=launch(root,ports,3)
            equal(ports[2],model);equal(ports[3],model)
            with connect(ports[2]) as s:
                assert req(s,1,b"forbidden",b"x")== (6,b"")
                assert req(s,7)==(6,b"") and req(s,3,b"init000")== (6,b"")
                assert b"role=follower" in status(s)
            await_state(ports[1],lambda s:b"peer_2=healthy" in status(s) and b"peer_3=healthy" in status(s))
            with connect(ports[1]) as s,connect(ports[2]) as f:
                for i in range(80):
                    k=f"route{i}".encode();assert req(s,14,k)==req(f,14,k)
            stop(processes.pop(2),kill=True)
            with connect(ports[1]) as s:
                for i in range(60):
                    k=f"init{i:03}".encode()
                    if i%3==0: assert req(s,3,k)==(0,b"");del model[k]
                    else: assert req(s,1,k,b"new")== (0,b"");model[k]=b"new"
                assert req(s,11)==(0,b"")
            equal(ports[3],model)
            await_state(ports[1],lambda s:b"peer_2=unreachable" in status(s))
            processes[2]=launch(root,ports,2);equal(ports[2],model)
            stop(processes.pop(1),kill=True)
            await_state(ports[2],lambda s:b"leader_health=unreachable" in status(s))
            with connect(ports[2]) as s: assert req(s,1,b"unsafe",b"x")== (6,b"")
            processes[1]=launch(root,ports,1);equal(ports[1],model)
            await_state(ports[2],lambda s:b"leader_health=healthy" in status(s))
            with connect(ports[1]) as s:
                assert req(s,7)==(0,b"");model.clear()
                assert req(s,1,b"after",b"clear")== (0,b"");model[b"after"]=b"clear"
            equal(ports[2],model);equal(ports[3],model)
            # A restarted follower retains its exact prefix and catches up.
            stop(processes.pop(3),kill=True)
            with connect(ports[1]) as s:assert req(s,1,b"late",b"record")== (0,b"");model[b"late"]=b"record"
            processes[3]=launch(root,ports,3);equal(ports[3],model)
            assert (root/"db1/history.log").read_bytes()==(root/"db3/history.log").read_bytes()
        finally:
            for p in processes.values():stop(p)
    print("PASS cluster: 3 nodes, late join, replication, durable catch-up, heartbeat, leader restart, follower read-only")
if __name__=="__main__":test()
