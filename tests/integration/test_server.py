#!/usr/bin/env python3
import concurrent.futures, os, resource, socket, struct, subprocess, sys, tempfile, time
from pathlib import Path
H = struct.Struct("!4sBBHII")
def frame(op, key=b"", value=b""):
    return H.pack(b"KVDB", 1, op, 0, len(key), len(value)) + key + value
def exact(s,n):
    x=bytearray()
    while len(x)<n:
        y=s.recv(n-len(x))
        if not y: raise EOFError("short reply")
        x+=y
    return bytes(x)
def reply(s):
    magic,version,status,res,k,v=H.unpack(exact(s,H.size))
    assert (magic,version,res,k)==(b"KVDB",1,0,0) and v<=1048576
    return status,exact(s,v)
def req(s,op,k=b"",v=b""):
    s.sendall(frame(op,k,v));return reply(s)
def scan(body):
    result=[];i=0
    while i<len(body):
        k,v=struct.unpack_from("!II",body,i);i+=8
        result.append((body[i:i+k],body[i+k:i+k+v]));i+=k+v
    assert i==len(body)
    return result
def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1",0));return s.getsockname()[1]
def connect(port):
    s=socket.create_connection(("127.0.0.1",port),timeout=5)
    s.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
    return s
def wait(port,p):
    for _ in range(100):
        if p.poll() is not None: raise RuntimeError("server exited")
        try:
            with connect(port) as s:
                assert req(s,8)==(0,b"PONG")
            return
        except OSError: time.sleep(.02)
    raise RuntimeError("server not ready")
def test(server,cli,mode):
    port=free_port()
    with tempfile.TemporaryDirectory() as d:
        conf=Path(d)/"node.conf"
        conf.write_text(f"host=127.0.0.1\nport={port}\nworker_threads=4\nidle_timeout_seconds=2\nio_mode={mode}\n")
        p=subprocess.Popen([server,"--config",str(conf)],stderr=subprocess.PIPE)
        try:
            wait(port,p)
            with connect(port) as s:
                assert req(s,7)==(0,b"")
                raw=frame(1,b"binary\0key",b"\xff\0value")
                for byte in raw: s.sendall(bytes([byte]))
                assert reply(s)==(0,b"")
                assert req(s,2,b"binary\0key")== (0,b"\xff\0value")
                assert req(s,1,b"b",b"old")== (0,b"")
                assert req(s,1,b"b",b"new")== (0,b"")
                assert req(s,1,b"a",b"")== (0,b"")
                assert req(s,5,b"b")== (0,b"1")
                status,body=req(s,4,b"a",b"b");assert status==0 and scan(body)==[(b"a",b""),(b"b",b"new")]
                s.sendall(frame(2,b"b")+frame(2,b"missing")+frame(8))
                assert reply(s)==(0,b"new") and reply(s)==(1,b"") and reply(s)==(0,b"PONG")
                assert req(s,3,b"b")== (0,b"") and req(s,3,b"b")== (1,b"")
                assert req(s,2,b"a",b"bad")== (2,b"")
                assert req(s,11)== (5,b"") and req(s,12)== (5,b"")
                assert req(s,6)==(0,b"2")
                assert b"durability=volatile" in req(s,9)[1]
                assert b"pool_live=" in req(s,10)[1]
                assert req(s,7)==(0,b"")
                val=b"x"*65536
                for i in range(17): assert req(s,1,f"big{i:02}".encode(),val)==(0,b"")
                assert req(s,4,b"big00",b"big99")== (4,b"")
                assert req(s,2,b"big00")== (0,val)
                assert req(s,7)==(0,b"")
            with connect(port) as s:
                s.sendall(H.pack(b"KVDB",1,1,0,1025,0))
                assert s.recv(1)==b""
            with connect(port) as s:
                s.sendall(frame(8));s.shutdown(socket.SHUT_WR);assert reply(s)==(0,b"PONG");assert s.recv(1)==b""
            with connect(port) as s:
                s.sendall(b"KV")
                time.sleep(3.2);assert s.recv(1)==b""
            def worker(i):
                with connect(port) as s:
                    for j in range(120):
                        k=f"{i:04}/{j:03}".encode();v=bytes([i%256])*32
                        assert req(s,1,k,v)==(0,b"") and req(s,2,k)==(0,v)
                        if j%2==0: assert req(s,3,k)==(0,b"")
            with concurrent.futures.ThreadPoolExecutor(max_workers=32) as pool:
                list(pool.map(worker,range(64)))
            with connect(port) as s: assert req(s,6)==(0,b"3840")
            # 1000 simultaneous connections, ping every socket.
            connections=[]
            try:
                for _ in range(1000): connections.append(connect(port))
                for s in connections: assert req(s,8)==(0,b"PONG")
            finally:
                for s in connections:s.close()
            out=subprocess.check_output([cli,"127.0.0.1",str(port)],input=b"PUT username Alok\nGET username\nDELETE username\nGET username\nQUIT\n")
            assert out==b"OK\nAlok\nOK\nNOT_FOUND\n",out
        finally:
            p.terminate();_,log=p.communicate(timeout=10)
            assert p.returncode==0,log.decode(errors="replace")
            assert b"event=shutdown" in log and b"ERROR: AddressSanitizer" not in log and b"runtime error:" not in log,log
    print(f"PASS integration ({mode}): binary/fragmented/pipelined, limits, idle, 64 clients, 1000 simultaneous, CLI, shutdown")
if __name__=="__main__":
    soft,hard=resource.getrlimit(resource.RLIMIT_NOFILE)
    target=4096 if hard==resource.RLIM_INFINITY else min(hard,4096)
    if soft<target:resource.setrlimit(resource.RLIMIT_NOFILE,(target,hard))
    if resource.getrlimit(resource.RLIMIT_NOFILE)[0]<1100:
        raise RuntimeError("1000-connection test needs a file descriptor limit of at least 1100; try ulimit -n 4096")
    for mode in ("vectored","contiguous"): test(sys.argv[1],sys.argv[2],mode)
