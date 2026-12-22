"""MIAT lighting v2.2. No GUI or serial dependencies, no automatic replay."""
from dataclasses import dataclass
from pathlib import Path
from datetime import datetime
import csv

WAIT = ("WAIT_READY", "WAIT_FRESH", "WAIT_DONE", "WAIT_RESULT")
FAIL = ("OFFLINE", "RESTART", "QUEUE_FULL", "READY_TIMEOUT", "FRESH_TIMEOUT",
        "DONE_TIMEOUT", "RESULT_TIMEOUT", "SENSOR_ERROR")
PHASES = WAIT + FAIL + ("IDLE", "OK", "MISMATCH")
MAX_ID = 4294967295


@dataclass(frozen=True)
class State:
    boot: int
    seq: int
    cid: int
    phase: str
    a: str
    b: str
    light: str
    adc: str
    sent: str

    @classmethod
    def parse(cls, line):
        if len(line)>128 or not line.isascii():
            return None
        p = line.split(" ")
        if len(p)!=10 or p[0]!="STATE" or not all(x.isdigit() for x in p[1:4]):
            return None
        s = cls(*map(int,p[1:4]), *p[4:])
        if not (0<s.boot<=MAX_ID and 0<s.seq<2**64 and s.cid<=MAX_ID and
                s.phase in PHASES and s.a in ("UP","DOWN") and s.b in ("UP","DOWN")
                and s.sent in ("0","1") and (s.phase=="IDLE")==(s.cid==0)):
            return None
        if s.phase in ("OK","MISMATCH"):
            if not (s.light in ("ON","OFF") and s.adc.isdigit() and
                    0<=int(s.adc)<=4095 and s.sent=="1"):
                return None
        elif (s.light,s.adc)!=("UNKNOWN","NA"):
            return None
        if s.phase in ("WAIT_DONE","WAIT_RESULT","DONE_TIMEOUT","RESULT_TIMEOUT","SENSOR_ERROR") and s.sent!="1":
            return None
        if s.phase in ("IDLE","WAIT_READY","WAIT_FRESH","READY_TIMEOUT","FRESH_TIMEOUT") and s.sent!="0":
            return None
        return s


@dataclass
class Request:
    boot: int
    cid: int
    target: str
    start: float
    sent: str = "?"


@dataclass
class Result:
    at: str
    cid: int
    target: str
    result: str
    light: str
    adc: str
    ms: int
    sent: str


def counter_path(base):
    for root in (base.parent,base.parent.parent):
        pc=root/"B_Sensor"/"pc"
        if (pc/"check_abc.py").is_file():
            return pc/"last_id.txt"
    return base/"last_id.txt"


def reserve(path, floor):
    saved=0
    if path.exists():
        raw=path.read_text(encoding="ascii").strip()
        if not raw.isdigit():
            raise ValueError("last_id.txt 格式異常，請先核對原命令編號。")
        saved=int(raw)
    cid=max(saved,floor)+1
    if cid>MAX_ID:
        raise ValueError("命令 ID 已用盡，已停止送出。")
    temp=path.with_suffix(".gui.tmp")
    temp.write_text(str(cid),encoding="ascii")
    temp.replace(path)
    return cid


class Journal:
    def __init__(self,folder,port):
        folder.mkdir(parents=True,exist_ok=True)
        self.path=folder/datetime.now().strftime("Lighting_%Y%m%d_%H%M%S_%f.csv")
        self.f=self.path.open("x",newline="",encoding="utf-8-sig")
        self.writer=csv.writer(self.f)
        self.writer.writerow(["local_time","port","event","boot","seq","id","target","phase",
                              "A","B","light","adc","set_sent","elapsed_ms","wire"])
        self.port=port
        self.f.flush()

    def __call__(self,event,st=None,req=None,res=None,wire=""):
        self.writer.writerow([datetime.now().isoformat(timespec="milliseconds"),self.port,event,
            req.boot if req else st.boot if st else "",st.seq if st else "",
            req.cid if req else st.cid if st else "",req.target if req else "",
            res.result if res else st.phase if st else "",st.a if st else "",st.b if st else "",
            res.light if res else st.light if st else "",res.adc if res else st.adc if st else "",
            res.sent if res else st.sent if st else req.sent if req else "",
            res.ms if res else "",wire])
        self.f.flush()

    def close(self):
        self.f.close()


class Session:
    def __init__(self, counter, log):
        self.counter=Path(counter)
        self.log=log
        self.state=None
        self.last=None
        self.pending=None
        self.guard=0
        self.floor=0
        self.online=False
        self.history=[]
        self.notice=""

    def tick(self,now):
        if self.online and now-self.last>=3:
            self.lost("C_LOST",now)
        elif self.pending and now-self.pending.start>=10:
            self.finish("PC_TIMEOUT",now)

    def lost(self,why,now):
        self.online=False
        if self.pending:
            self.finish(why,now)
        self.log(why)

    def ready(self,now):
        s=self.state
        return bool(self.online and now-self.last<3 and not self.pending and now>=self.guard
                    and s.a==s.b=="UP" and s.phase not in WAIT)

    def request(self,target,now,write):
        self.tick(now)
        if target not in ("ON","OFF") or not self.ready(now):
            return False
        cid=reserve(self.counter,self.floor)
        self.floor=cid
        req=Request(self.state.boot,cid,target,now)
        line=f"REQ {req.boot} {cid} {target}"
        self.log("TX_INTENT",req=req,wire=line)
        self.pending=req
        self.notice=""
        data=(line+"\n").encode("ascii")
        if write(data)!=len(data):
            raise OSError("序列埠寫入不完整")
        self.log("TX",req=req,wire=line)
        return True

    def finish(self,code,now,st=None):
        q=self.pending
        valid=code in ("OK","MISMATCH") and st is not None
        result=Result(datetime.now().strftime("%H:%M:%S"),q.cid,q.target,code,
            st.light if valid else "UNKNOWN",st.adc if valid else "NA",
            round((now-q.start)*1000),q.sent)
        self.history.insert(0,result)
        del self.history[100:]
        self.pending=None
        # Conservatively wait 2.1 s after completion; C protects its own 2 s window from SET.
        self.guard=now+2.1
        self.log("RESULT",st,q,result)

    def feed(self,line,now):
        self.tick(now)
        s=State.parse(line)
        if s is None:
            return False
        prev=self.state
        if prev and (s.boot,s.seq)<=(prev.boot,prev.seq):
            return False
        if prev and s.boot==prev.boot and s.cid<prev.cid:
            return False
        reboot=prev and s.boot!=prev.boot
        if not self.online or reboot:
            self.guard=now+2.1
            if reboot:
                self.notice="C 已重新啟動，請核對實體燈態"
            elif prev:
                self.notice="C 已恢復連線，請核對實體燈態"
        if prev and (s.a!="UP" or s.b!="UP") and self.history and not reboot:
            self.notice="節點曾離線，請重新核對燈態"
        self.online=True
        self.last=now
        self.state=s
        self.floor=max(self.floor,s.cid)
        q=self.pending
        same=q and (s.boot,s.cid)==(q.boot,q.cid)
        self.log("RX",st=s,req=q if same else None,wire=line)
        if q:
            if reboot:
                self.finish("C_REBOOT",now)
            elif s.cid>q.cid:
                self.finish("SUPERSEDED",now)
            elif same:
                q.sent=s.sent
                if s.phase in ("OK","MISMATCH") and ((s.light==q.target)!=(s.phase=="OK")):
                    self.finish("INCONSISTENT",now,s)
                elif s.phase not in WAIT:
                    self.finish(s.phase,now,s)
        elif prev and s.cid!=prev.cid and not reboot:
            self.guard=max(self.guard,now+2.1)
        return True


class Lines:
    """Decode LF-framed UART even if reads split a line or contain boot diagnostics."""
    def __init__(self):
        self.buf=bytearray()
        self.skip=False

    def feed(self,data):
        for b in data:
            if b==10:
                if not self.skip and self.buf:
                    yield self.buf.decode("ascii","replace").rstrip("\r")
                self.buf.clear()
                self.skip=False
            elif not self.skip:
                if len(self.buf)>=160:
                    self.skip=True
                    self.buf.clear()
                else:
                    self.buf.append(b)
