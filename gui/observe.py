"""Local B witness, separate from C's authoritative response."""
import re
import time
from dataclasses import dataclass
from protocol import WAIT

@dataclass
class Witness:
    cid:int=0
    adc:int|None=None
    threshold:int|None=None
    device_threshold:int|None=None
    verifies:int|None=None
    dropped:int|None=None
    wifi:str=''
    firmware:str=''
    groups:int|None=None
    ticks:int=0
    last:float=0
    def start(self,cid):
        self.cid=cid
        self.adc=self.threshold=self.verifies=self.dropped=self.groups=None
        self.ticks=0
    def feed(self,line):
        line=line.strip()
        if not line.startswith(('[B] ','[TEST-B] ','[BSTAT] ','[DEMO] ')):return False
        if line.startswith('[B] START '):
            self.start(0)
            self.device_threshold=None
            t=re.search(r'\bT=(\d+)\b',line)
            if t and 0<int(t[1])<4095:self.device_threshold=int(t[1])
            self.wifi=''
            self.firmware=''
        if 'Wi-Fi lost' in line:self.wifi='DOWN'
        if 'LINK UP' in line or line.startswith('[B] TX HB B '):self.wifi='UP'
        self.last=time.monotonic()
        # No cross-command or previous-session reuse, even with B still attached.
        m=re.fullmatch(r'\[B\] id=(\d+) ADC=(-?\d+) T=(\d+) groups=(\d+)',line)
        if m and self.cid and int(m[1])==self.cid:
            self.adc,self.threshold,self.groups=map(int,m.groups()[1:])
            if 0<self.threshold<4095:self.device_threshold=self.threshold
        m=re.fullmatch(r'\[BSTAT\] (LIVE|DEMO) (\d+) (\d+) (\d+) (\d+) (-?\d+) (\d+)',line)
        if m:
            self.firmware=m[1]
            if 0<int(m[7])<4095 and (not self.cid or int(m[2])==self.cid):
                self.device_threshold=int(m[7])
            if self.cid and int(m[2])==self.cid:
                self.verifies,self.dropped=int(m[3]),int(m[4])
                if m[5]=='1':
                    self.adc,self.threshold=int(m[6]),int(m[7])
        if self.cid and line.startswith('[TEST-B] '):
            if 'INJECT ADC failure id='+str(self.cid)==line[line.find('INJECT'):]:self.adc=-1
            if re.search(r'DROP RESULT \d+ '+str(self.cid)+r' ',line):self.dropped=(self.dropped or 0)+1
        return True
    @property
    def light(self):
        if self.adc is None or self.adc<0 or self.threshold is None:return 'UNKNOWN'
        return 'ON' if self.adc>=self.threshold else 'OFF'

# Only milestones implied by C's states, never invented packets or ACKs.
def steps(code,sent,trace):
    ok={'OK','MISMATCH','SENSOR_ERROR'}
    level={'WAIT_READY':1,'WAIT_FRESH':2,'WAIT_DONE':3,'WAIT_RESULT':4,
           'READY_TIMEOUT':1,'FRESH_TIMEOUT':2,'DONE_TIMEOUT':3,'RESULT_TIMEOUT':4}
    n=max((level.get(x,0) for x in [*trace,code]),default=0)
    if code in ok:n=5
    if sent=='1':n=max(3,n)
    if code=='SENDING':n=0
    return ['done' if i<n else 'wait' if i==n and code in WAIT+('SENDING',)
            else 'fail' if i==n and code not in ('','IDLE') else 'idle' for i in range(5)]

DESCRIPTIONS={
'READY_TIMEOUT':'未收到 B 的 READY，C 未交付 SET。',
'FRESH_TIMEOUT':'B 已準備，A 的心跳未及時更新。',
'DONE_TIMEOUT':'SET 已交付，C 尚未確認 A 的執行結果。',
'RESULT_TIMEOUT':'A 已回 DONE，C 沒有收到有效 RESULT。',
'SENSOR_ERROR':'B 回報取樣失敗，沒有有效亮度。',
'MISMATCH':'C 已收到量測，與命令目標不符。',
'OK':'C 已收到量測，與命令目標相符。',
'WAIT_READY':'等待 B 回覆 READY。',
'WAIT_FRESH':'等待 A 的新心跳。',
'WAIT_DONE':'等待 A 回覆 DONE。',
'WAIT_RESULT':'等待 B 的量測結果。',
'SENDING':'命令已送往 C，等候狀態更新。',
'OFFLINE':'節點失去連線，請核對實體燈態。',
'RESTART':'節點重新入網，請核對實體燈態。',
'PC_TIMEOUT':'電腦等待 C 超過 10 秒。',
'IDLE':'等待第一筆命令。'}
