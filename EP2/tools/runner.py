"""Offline referee bridge. Contest code only runs as wasm32-wasi without host capabilities."""
import hashlib
import json
import os
from pathlib import Path
import queue
import shutil
import importlib.util
import re
import struct
import subprocess as sp
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
RUNS = ROOT / "runs"
SDK = ROOT / "sdk"


def executable(name, variable):
    explicit = os.environ.get(variable)
    if explicit:
        return Path(explicit).expanduser().resolve()
    binary = shutil.which(name)
    if binary:
        return Path(binary).resolve()
    if name == "zig":
        package = importlib.util.find_spec("ziglang")
        if package and package.origin:
            return Path(package.origin).with_name("zig.exe" if os.name == "nt" else "zig")
    return None


ZIG = executable("zig", "ARENA_ZIG")
WASM = executable("wasmtime", "ARENA_WASMTIME")
HOST = RUNS / ("arena_cli.exe" if os.name == "nt" else "arena_cli")
HEADERS = set(("algorithm array bit bitset cassert cctype cfloat chrono climits cmath cstddef cstdint "
               "cstdlib cstring deque functional initializer_list iterator limits map memory numeric optional "
               "queue random set span stack string string_view tuple type_traits unordered_map unordered_set "
               "utility vector numbers ranges compare concepts ratio variant").split())
FLAGS = ["c++","-target","wasm32-wasi","-std=c++20","-O2","-fno-exceptions",
         "-Wl,-z,stack-size=4194304","-I"+str(SDK)]
MAX_PACKET = 12 + 512*16 + 200
FORFEIT = b"\x01FORFEIT"


def build_host():
    """Build the native C++20 referee when its sources change."""
    RUNS.mkdir(exist_ok=True)
    sources = [*ROOT.joinpath("arena").glob("*.*"), *SDK.glob("*.hpp"), ROOT/"build.cmd"]
    if HOST.exists() and HOST.stat().st_mtime_ns >= max(p.stat().st_mtime_ns for p in sources):
        return HOST
    if os.name == "nt":
        sp.run(["cmd.exe", "/d", "/c", "build.cmd"], cwd=ROOT, check=True)
    else:
        cxx = os.environ.get("CXX", "c++")
        sp.run([cxx, "-std=c++20", "-O2", "arena/main.cpp", "-o", HOST], cwd=ROOT, check=True)
    return HOST


def clean_env():
    # No provider keys, proxy secrets or credentials in compiler and runtime children.
    allowed = {"HOME","TMPDIR","USERPROFILE","LOCALAPPDATA","SYSTEMROOT","WINDIR","PATH","TEMP","TMP","COMSPEC","NUMBER_OF_PROCESSORS",
               "PROCESSOR_ARCHITECTURE","PATHEXT"}
    return {k:v for k,v in os.environ.items() if k.upper() in allowed}


def check_source(text):
    if len(text.encode()) > 180_000:
        raise ValueError("Source size exceeds 180 KB")
    if re.search(r'\\[ \t]*\r?\n|%:|\?\?[/=]|_Pragma|__has_include|__has_embed|\b(?:asm|__asm__?|import|module)\b|\.incbin|\x00',text):
        raise ValueError("Unsupported directive, assembly, module or escaped line")
    # Collect includes ourselves. Nothing else can name a host file.
    body = []
    includes = ['#include "arena_sdk.hpp"']
    for line in text.splitlines():
        # '#' is the public mountain tile. A character literal is not a directive.
        if "#" not in line.replace("'#'", ""):
            body.append(line)
            continue
        match = re.fullmatch(r'\s*#\s*include\s*(?:<([a-z0-9_]+)>|["<]arena_sdk\.hpp[">])\s*(?://.*)?',line)
        if not match or (match[1] and match[1] not in HEADERS):
            raise ValueError("Use only arena_sdk.hpp and whitelisted standard C++ includes; no other #")
        if match[1]:
            includes.append("#include <"+match[1]+">")
    return "\n".join(includes+body)+"\n"


def compile_bot(source, output, sdk=SDK):
    source, output = Path(source).resolve(), Path(output).resolve()
    output.parent.mkdir(exist_ok=True, parents=True)
    normalized = check_source(source.read_text(encoding="utf-8-sig"))
    # The compiler sees only a normalized single translation unit plus the trusted entry point.
    unit = output.with_suffix(".normalized.cpp")
    unit.write_text(normalized, encoding="utf8")
    target = output.with_suffix(".partial.wasm")
    env = dict(clean_env(), ZIG_GLOBAL_CACHE_DIR=str(RUNS/"zig-cache"))
    cmd = [ZIG,*FLAGS[:-1],"-I"+str(sdk),sdk/"bot_main.cpp",unit,"-o",target]
    with output.with_suffix(".build.log").open("wb") as log:
        proc = sp.run(cmd,cwd=ROOT,env=env,stdin=sp.DEVNULL,stdout=log,stderr=sp.STDOUT,timeout=600)
    if proc.returncode or not target.is_file():
        with output.with_suffix(".build.log").open("rb") as log:
            msg = log.read(3000).decode("utf8","replace")
        raise ValueError(msg.replace(str(ROOT),"<arena>") or "WASI compilation failed")
    target.replace(output)
    return output


def read_packet(stream, limit):
    header = stream.read(4)
    if not header:
        return None
    length, = struct.unpack("<I",header)
    if length < 4 or length>limit:
        raise ValueError("Invalid packet length")
    payload = stream.read(length)
    if len(payload)!=length:
        raise EOFError("Short packet")
    return payload


def packet(stream, data):
    stream.write(struct.pack("<I",len(data))+data)
    stream.flush()


def empty(turn, note=b""):
    return struct.pack("<iii",turn,0,len(note))+note


def stop(p):
    if p.poll() is None:
        p.kill()
    p.wait()
    for stream in (p.stdin,p.stdout):
        if stream:
            try:
                stream.close()
            except (BrokenPipeError,OSError):
                if p.returncode==0:
                    raise


class Seat:
    def __init__(self,path,strict,core):
        self.history=[]
        self.timeouts=[]
        self.bank=0 if strict else 200_000
        self.reason=None
        self.busy=None
        self.expired=0
        self.replies=queue.Queue(maxsize=1)
        self.jobs=queue.Queue(maxsize=1)
        self.process=sp.Popen([WASM,"run","-C","cache=n","-W","max-memory-size=536870912","-W","threads=n",
                               "-W","max-instances=1",Path(path).resolve()],
                              stdin=sp.PIPE,stdout=sp.PIPE,stderr=sp.DEVNULL,cwd=RUNS,env=clean_env())
        self.core=None
        if os.name=="nt" and core is not None:
            import ctypes
            ctypes.windll.kernel32.SetPriorityClass(ctypes.c_void_p(int(self.process._handle)),0x8000)
            if ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(self.process._handle)),
                                                             ctypes.c_size_t(1<<core)):
                self.core=core
        self.thread=threading.Thread(target=self.exchange,daemon=True)
        self.thread.start()

    def exchange(self):
        try:
            while True:
                request=self.jobs.get()
                if request is None:
                    return
                packet(self.process.stdin,request)
                reply=read_packet(self.process.stdout,MAX_PACKET)
                if not reply:
                    raise EOFError
                self.replies.put((time.perf_counter_ns(),reply))
        except (OSError,ValueError,EOFError,struct.error):
            self.replies.put((time.perf_counter_ns(),None))

    def close(self):
        if self.process.poll() is None:
            self.process.kill()
        try:
            self.jobs.put_nowait(None)
        except queue.Full:
            pass
        self.thread.join(timeout=1)
        stop(self.process)

    def forfeit(self,turn,reason):
        self.reason=reason
        if self.process.poll() is None:
            self.process.kill()
        return empty(turn,FORFEIT)

    def act(self,request,turn):
        if self.reason:
            return empty(turn,FORFEIT)
        if self.busy is not None:
            # A stale packet never becomes the answer to a new round. When a
            # worker is still late, account for one real 10 ms turn before
            # counting another miss instead of polling through eight turns.
            missed=False
            try:
                try:
                    done,late=self.replies.get_nowait()
                except queue.Empty:
                    missed=True
                    done,late=self.replies.get(timeout=.010)
                self.timeouts[-1]['reply_us']=(done-self.pending_ns+999)//1000
                if late is None:
                    return self.forfeit(turn,"process exit")
                self.busy=None
                if missed:
                    raise queue.Empty
            except queue.Empty:
                self.expired+=1
                self.timeouts[-1]['also_skipped'].append(turn)
                if self.expired>=8:
                    return self.forfeit(turn,"unresponsive")
                return empty(turn)
        base=1_000_000 if turn==1 else 10_000
        limit=base+(min(self.bank,10_000) if turn!=1 else 0)
        start=time.perf_counter_ns()
        self.jobs.put(request)
        try:
            stamp,reply=self.replies.get(timeout=limit/1e6)
        except queue.Empty:
            self.busy=turn
            self.pending_ns=start
            stamp=max(time.perf_counter_ns(),start+limit*1000+1)
            reply=None
        elapsed=(stamp-start+999)//1000
        used=min(max(elapsed-base,0),limit-base)
        self.bank-=used
        late=elapsed>limit
        self.history.append((turn,elapsed,late))
        if late:
            self.timeouts.append(dict(turn=turn,limit_us=limit,wait_us=elapsed,
                                      reply_us=elapsed if self.busy is None else None,also_skipped=[]))
            self.expired+=1
            if turn==1 or self.expired>=8:
                return self.forfeit(turn,"startup timeout" if turn==1 else "repeated timeout")
            return empty(turn)
        self.expired=0
        if not reply or len(reply)<12:
            return self.forfeit(turn,"process exit or truncated reply")
        seq,count=struct.unpack_from("<ii",reply)
        at=8+16*count
        if seq!=turn or count<0 or count>512 or len(reply)<at+4:
            return self.forfeit(turn,"invalid command frame")
        size,=struct.unpack_from("<i",reply,at)
        if not 0<=size<=200 or len(reply)!=at+4+size or reply[at+4:]==FORFEIT:
            return self.forfeit(turn,"invalid note")
        return reply

    def stats(self):
        times=sorted(us for r,us,_ in self.history if r>1)
        def percentile(n):
            return times[(len(times)-1)*n//100] if times else 0
        return dict(turns=len(self.history),timeouts=self.timeouts,p50_us=percentile(50),p95_us=percentile(95),
                    p99_us=percentile(99),max_us=max(times,default=0),over_10ms=sum(us>10000 for us in times),
                    hard=sum(int(late) for _,_,late in self.history),bank_us=self.bank,core=self.core,
                    skipped=sum(len(t["also_skipped"]) for t in self.timeouts),
                    forfeit=self.reason)


# Windows process priority is shared across all concurrent lanes. Only the
# last active lane may restore the value saved by the first one.
_priority_lock=threading.Lock()
_active_lanes=0
_previous_priority=0


def lane_priority(enter):
    global _active_lanes,_previous_priority
    if os.name!="nt":return
    import ctypes
    kernel=ctypes.windll.kernel32
    handle=ctypes.c_void_p(-1)
    with _priority_lock:
        if enter:
            if not _active_lanes:
                _previous_priority=kernel.GetPriorityClass(handle)
                if _previous_priority:kernel.SetPriorityClass(handle,0x8000)
            _active_lanes+=1
        else:
            _active_lanes-=1
            if not _active_lanes and _previous_priority:
                kernel.SetPriorityClass(handle,_previous_priority)


def play(terrain,seed,players,target,strict=False,log_commands=False,core_offset=0,host_file=HOST):
    """One private referee. Identical decision snapshots before any seat can mutate the board."""
    target=Path(target).resolve()
    target.parent.mkdir(parents=True,exist_ok=True)
    labels=[label for label,_ in players]
    if len(labels)!=(4 if terrain=="four_winds" else 2):
        raise ValueError("Wrong number of seats")
    spool=target.with_suffix(".partial.jsonl")
    lane_priority(True)
    seats=[]
    host=None
    trace=None
    try:
        if log_commands:
            trace=target.with_suffix(".orders.jsonl").open("w",encoding="utf8")
        cores=list(range(core_offset*2,min(os.cpu_count() or 1,64),2))
        for i,(_,path) in enumerate(players):
            seats.append(Seat(path,strict,cores[i] if i<len(cores) else None))
        host=sp.Popen([host_file,"host",terrain,str(seed),spool.name,*labels],cwd=target.parent,env=clean_env(),
                      stdin=sp.PIPE,stdout=sp.PIPE,
                       creationflags=sp.ABOVE_NORMAL_PRIORITY_CLASS if os.name=="nt" else 0)
        while True:
            data=read_packet(host.stdout,1048576)
            if data is None:
                break
            turn,i=struct.unpack_from("<ii",data)
            reply=seats[i].act(data,turn)
            if trace:
                count=struct.unpack_from("<i",reply,4)[0]
                trace.write(json.dumps([turn,i,list(struct.iter_unpack("<iiii",reply[8:8+16*count])),
                                        reply[12+16*count:].decode("utf8","replace")])+"\n")
            packet(host.stdin,reply)
        if host.wait(timeout=5):
            raise RuntimeError("Referee exited without a result")
    finally:
        lane_priority(False)
        if trace:
            trace.close()
        if host:
            stop(host)
        for seat in seats:
            seat.close()
    with spool.open("rb") as f:
        f.seek(max(0,spool.stat().st_size-65536))
        result=json.loads(f.read().splitlines()[-1])
    if result["type"]!="end":
        raise RuntimeError("Missing result")
    spool.replace(target.with_suffix(".jsonl"))
    result.update(terrain=terrain,seed=seed,players=labels,referee_sha256=hashlib.sha256(host_file.read_bytes()).hexdigest(),performance=[s.stats() for s in seats],
                  sha256=[hashlib.sha256(Path(p).read_bytes()).hexdigest() for _,p in players])
    staged=target.with_suffix(".result.partial.json")
    staged.write_text(json.dumps(result,indent=2),encoding="utf8")
    staged.replace(target.with_suffix(".result.json"))
    return result
