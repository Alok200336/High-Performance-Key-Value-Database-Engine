#!/usr/bin/env python3
"""Process kill/restart, disk lookups, compaction, clear, corruption and failure tests."""
import concurrent.futures, os, random, subprocess, sys, tempfile, time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"integration"))
from test_server import free_port, wait, connect, req, scan
SERVER=sys.argv[1]
def launch(root,limit=4096,expect_error=False):
    port=free_port();conf=root/"storage.conf";conf.write_text(f"port={port}\nworker_threads=4\nstorage=lsm\ndata_dir={root/'data'}\nmemtable_size={limit}\n")
    p=subprocess.Popen([SERVER,"--config",str(conf)],stderr=subprocess.PIPE)
    if expect_error:
        _,log=p.communicate(timeout=10);assert p.returncode!=0 and b"storage_open_failed" in log,log
        return
    try:wait(port,p)
    except Exception:
        if p.poll() is None:p.kill()
        _,log=p.communicate();raise RuntimeError(log)
    return p,port
def stop(p,kill=False):
    if kill:p.kill()
    else:p.terminate()
    _,log=p.communicate(timeout=20)
    assert p.returncode==(-9 if kill else 0),log
    assert b"ERROR: AddressSanitizer" not in log and b"runtime error:" not in log,log
def verify(s,model):
    assert req(s,6)==(0,str(len(model)).encode()),req(s,6)
    status,body=req(s,4,b"\0",b"\xff");assert status==0 and scan(body)==sorted(model.items())
    for k,v in model.items():assert req(s,2,k)==(0,v)
def test():
    with tempfile.TemporaryDirectory() as d:
        root=Path(d);model={}
        p,port=launch(root)
        with connect(port) as s:
            info=req(s,9)[1]
            assert any(mode in info for mode in (b"durability=fdatasync-per-mutation",b"durability=fsync-per-mutation"))
            rand=random.Random(2026)
            for i in range(360):
                k=f"k{rand.randrange(100):03}".encode()
                if i%5==0:
                    status,_=req(s,3,k);assert status==(0 if k in model else 1);model.pop(k,None)
                else:
                    v=rand.randbytes(i%70);assert req(s,1,k,v)==(0,b"");model[k]=v
            verify(s,model);assert req(s,11)==(0,b"")
            stats=req(s,10)[1];assert b"compactions=" in stats and int(dict(x.split(b"=") for x in stats.splitlines())[b"compactions"])>0
            verify(s,model);assert (root/"data/level1.sst").exists()
        stop(p,kill=True)
        p,port=launch(root,limit=67108864)
        with connect(port) as s:
            verify(s,model)
            assert req(s,1,b"wal-only",b"survives")== (0,b"");model[b"wal-only"]=b"survives"
            assert req(s,3,next(iter(model)))==(0,b"");model.pop(next(iter(model)))
        stop(p,kill=True)
        # Append incomplete tail, recovery truncates safely.
        with (root/"data/wal.log").open("ab") as f:f.write(b"WAL")
        p,port=launch(root)
        with connect(port) as s:verify(s,model);assert req(s,7)==(0,b"");model={}
        stop(p,kill=True)
        p,port=launch(root)
        with connect(port) as s:
            verify(s,model);assert req(s,1,b"new",b"after-clear")== (0,b"");model[b"new"]=b"after-clear"
        def worker(i):
            with connect(port) as s:
                for j in range(30):
                    k=f"w{i:02}-{j:02}".encode();assert req(s,1,k,k)==(0,b"");assert req(s,2,k)==(0,k)
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:list(pool.map(worker,range(8)))
        model.update({f"w{i:02}-{j:02}".encode():f"w{i:02}-{j:02}".encode() for i in range(8) for j in range(30)})
        with connect(port) as s:verify(s,model);assert req(s,11)==(0,b"")
        stop(p);p,port=launch(root)
        with connect(port) as s:verify(s,model);assert req(s,7)==(0,b"");assert req(s,11)==(0,b"")
        stop(p)
    # Repeated kills immediately after threshold-triggering writes; the
    # background thread can be at any point in table publication.
    with tempfile.TemporaryDirectory() as d:
        root=Path(d);model={}
        for cycle in range(6):
            p,port=launch(root,limit=4096)
            with connect(port) as s:
                for k,v in model.items(): assert req(s,2,k)==(0,v)
                k=f"kill-{cycle}".encode();v=bytes([cycle])*8192
                assert req(s,1,k,v)==(0,b"");model[k]=v
            stop(p,kill=True)
        p,port=launch(root)
        with connect(port) as s: verify(s,model)
        stop(p)
    # Complete WAL corruption fails closed; SST corruption also fails closed.
    for corrupt in ("wal.log","level1.sst"):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);p,port=launch(root,limit=67108864)
            with connect(port) as s:
                assert req(s,1,b"corrupt",b"value")== (0,b"")
                if corrupt.endswith(".sst"):assert req(s,11)==(0,b"")
            stop(p,kill=True)
            path=root/"data"/corrupt
            with path.open("r+b") as f:f.seek(33 if corrupt=="wal.log" else 72);old=f.read(1);assert old;f.seek(-1,1);f.write(bytes([old[0]^1]))
            launch(root,expect_error=True)
    # Inject deterministic compaction output error without modifying acknowledged WAL.
    with tempfile.TemporaryDirectory() as d:
        root=Path(d);p,port=launch(root,limit=67108864)
        with connect(port) as s:
            assert req(s,1,b"safe",b"acknowledged")== (0,b"")
            obstacle=root/"data/level1.tmp";obstacle.mkdir()
            assert req(s,11)==(3,b"") and req(s,1,b"unsafe",b"no")== (3,b"")
        stop(p,kill=True);obstacle.rmdir()
        p,port=launch(root)
        with connect(port) as s:assert req(s,2,b"safe")== (0,b"acknowledged");assert req(s,2,b"unsafe")== (1,b"")
        stop(p)
    print("PASS storage: process-kill recovery, torn WAL, corrupted WAL/SST, concurrent compaction, FLUSH, disk error")
if __name__=="__main__":test()
