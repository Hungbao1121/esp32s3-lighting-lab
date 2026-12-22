"""Windows / Tk desktop control for the MIAT three-board gateway."""
import argparse
import re
import math
import os
from pathlib import Path
import subprocess
import sys
import time
import tkinter as tk
from tkinter import ttk, messagebox
from protocol import Session, Journal, Lines, WAIT, counter_path

BASE=Path(__file__).resolve().parent
INK="#112e40"
MUTED="#526e7e"
TEAL="#00766c"
MINT="#68edd3"
NAVY="#0e293a"
PAPER="#f2f6f7"
WHITE="#ffffff"
LINE="#dce6ea"
RED="#ad3034"
AMBER="#935007"
STAGES={"WAIT_READY":"等候 B 準備","WAIT_FRESH":"等候 A 的新心跳","WAIT_DONE":"等候 A 設定 LED",
        "WAIT_RESULT":"等候 B 量光"}
REASONS={"OFFLINE":"節點離線","RESTART":"板子重新入網","QUEUE_FULL":"C 佇列已滿",
         "READY_TIMEOUT":"B 準備逾時","FRESH_TIMEOUT":"A 心跳逾時","DONE_TIMEOUT":"A 執行回覆逾時",
         "RESULT_TIMEOUT":"B 量測逾時","SENSOR_ERROR":"感測器讀取失敗","C_LOST":"C 心跳中斷",
         "C_REBOOT":"C 已重啟","SUPERSEDED":"命令已被取代","PC_TIMEOUT":"等待超過 10 秒",
         "INCONSISTENT":"回報不一致","DISCONNECT":"已中斷連線","SERIAL_ERROR":"序列埠異常"}


def open_uart(port):
    import serial
    ser=serial.Serial(port=None,baudrate=115200,timeout=0,write_timeout=0.25)
    ser.dtr=False
    ser.rts=False
    ser.port=port
    try:
        ser.open()
        ser.reset_input_buffer()
        return ser
    except Exception:
        ser.close()
        raise


def ports():
    from serial.tools import list_ports
    return [p.device for p in sorted(list_ports.comports())]


from observe import Witness, steps, DESCRIPTIONS
from datetime import datetime
STAGES["WAIT_RESULT"]="等待 B 回傳"
REASONS["RESULT_TIMEOUT"]="B 回覆逾時"

def devices():
    from serial.tools import list_ports
    return list(list_ports.comports())

def serial_key(d):
    if d and d.vid and d.pid and d.serial_number:
        return (d.vid,d.pid,d.serial_number)
    return None

def match_port(items,key):
    hits=[d.device for d in items if key and serial_key(d)==key]
    return hits[0] if len(hits)==1 else None

class Console:
    def __init__(self,root,port='',threshold=1470,base=BASE):
        self.root,self.base,self.threshold=root,base,threshold
        self.folder=base/'logs'
        self.counter=counter_path(base)
        self.uart=self.buart=self.session=self.journal=None
        self.previous=[]
        self.b=Witness()
        self.auart=self.alog=self.astat=None
        self.afault=''
        self.keys={'A':None,'B':None}
        self.trace=[]
        self.device_ids={}
        self.saved={}
        self.retry=set()
        self.again=0
        self.trace_key=None
        self.blog=None
        self.fault=self.bfault=''
        self.opened=0
        self.signature=None
        self.font="Microsoft JhengHei UI" if os.name=="nt" else "Noto Sans CJK TC"
        self.mono="Consolas" if os.name=="nt" else "DejaVu Sans Mono"
        root.title("MIAT   /   三板照明通訊監控")
        w,h=root.winfo_screenwidth(),root.winfo_screenheight()
        fac=min(1.4,(w-42)/1200,(h-90)/810)
        width,height=int(1200*fac),int(810*fac)
        root.geometry(f"{width}x{height}+{max(0,(w-width)//2)}+{max(0,(h-height)//2-22)}")
        root.minsize(min(950,width),min(640,height))
        root.configure(bg=PAPER)
        self.cv=tk.Canvas(root,bg=PAPER,highlightthickness=0)
        self.cv.pack(fill="both",expand=True)
        self.port=tk.StringVar(value=port)
        self.aport=tk.StringVar(value='')
        self.acombo=ttk.Combobox(root,textvariable=self.aport,state="readonly",width=10)
        self.bport=tk.StringVar(value='')
        self.combo=ttk.Combobox(root,textvariable=self.port,state="readonly",width=12)
        self.bcombo=ttk.Combobox(root,textvariable=self.bport,state="readonly",width=12)
        self.buttons={}
        for key,title,fn in (("refresh","更新",self.refresh),("connect","連線",lambda:self.toggle('C')),
                             ("watch","旁聽",lambda:self.toggle('A')),("listen","旁聽",lambda:self.toggle('B')),
                             ("on","開燈    ON",lambda:self.send("ON")),
                             ("off","關燈    OFF",lambda:self.send("OFF")),
                             ("logs","開啟紀錄",self.logs)):
            self.buttons[key]=tk.Button(root,text=title,command=fn,bd=0,relief="flat",highlightthickness=0,padx=0,pady=0)
        self.refresh()
        root.protocol('WM_DELETE_WINDOW',self.close)
        root.after(80,self.update)
        if port:root.after(100,lambda:self.toggle("C"))

    def refresh(self):
        try:
            dev=devices()
            self.device_ids={x.device:serial_key(x) for x in dev}
            names=list(self.device_ids)
            for var,combo,default in [(self.aport,self.acombo,'COM6'),(self.port,self.combo,'COM3'),(self.bport,self.bcombo,'COM7')]:
                combo.configure(values=names)
                if not var.get() and default in names:var.set(default)
            self.fault='' if names else '找不到 USB 序列埠，請檢查資料線。'
        except (OSError,ImportError):
            self.fault='無法列出序列埠，請確認使用 ESP-IDF Python。'

    def logs(self):
        try:
            self.folder.mkdir(parents=True,exist_ok=True)
            if os.name=="nt":os.startfile(str(self.folder))
            else:subprocess.Popen(["open" if sys.platform=="darwin" else "xdg-open",str(self.folder)])
        except OSError:messagebox.showinfo("紀錄位置",str(self.folder))

    def stop(self,role,reason='DISCONNECT'):
        if role in self.keys:self.keys[role]=None
        if role=='A':
            parts=(self.auart,self.alog)
            self.auart=self.alog=self.astat=None
        elif role=='C':
            self.astat=None
            parts=(self.uart,self.journal)
            if self.session and self.journal:
                try:self.session.lost(reason,time.monotonic())
                except OSError:self.fault='CSV 寫入失敗'
                self.previous=(list(self.session.history)+self.previous)[:100]
            self.uart=self.journal=self.session=None
            self.b.start(0)
            self.trace_key=None
            self.trace=[]
        else:
            parts=(self.buart,self.blog)
            self.buart=self.blog=None
            self.b=Witness()
        for p in parts:
            if p:
                try:p.close()
                except OSError:pass
        if reason=='SERIAL_ERROR' and self.saved.get(role): self.retry.add(role)
        else:
            self.saved.pop(role,None)
            self.retry.discard(role)
    def close(self):
        self.stop('A')
        self.stop('B')
        self.stop('C')
        self.root.destroy()

    def note(self,role,text):
        if role=='A':self.afault=text
        elif role=='B':self.bfault=text
        else:self.fault=text

    def toggle(self,role,auto=False):
        if not auto and role in self.retry:
            self.retry.discard(role)
            self.saved.pop(role,None)
            self.note(role,'已停止重連，可手動選埠。')
            return
        links={'A':self.auart,'B':self.buart,'C':self.uart}
        active=links[role]
        if active:
            self.stop(role)
            self.note(role,'')
            return
        name={'A':self.aport,'B':self.bport,'C':self.port}[role].get()
        if not name or any(u and u.port==name for u in links.values()):
            self.note(role,'請選不同的序列埠。')
            return
        try:
            self.folder.mkdir(parents=True,exist_ok=True)
            self.device_ids={x.device:serial_key(x) for x in devices()}
            if auto and self.device_ids.get(name)!=self.saved.get(role):return
            if role=='C':
                self.uart=open_uart(name)
                self.journal=Journal(self.folder,name)
                self.session=Session(self.counter,self.journal)
                self.framer=Lines()
                self.opened=time.monotonic()
                self.journal("RECONNECT" if auto else "CONNECT")
            elif role=='A':
                self.auart=open_uart(name)
                self.aframer=Lines()
                self.alog=(self.folder/datetime.now().strftime('A_%Y%m%d_%H%M%S_%f.log')).open('x',encoding='utf-8')
            else:
                self.buart=open_uart(name)
                self.bframer=Lines()
                self.b=Witness()
                self.blog=(self.folder/datetime.now().strftime('B_%Y%m%d_%H%M%S_%f.log')).open('x',encoding='utf-8')
            self.openkey=getattr(self,'openkey',{})
            self.openkey[role]=self.device_ids.get(name)
            self.retry.discard(role)
            self.note(role,'')
        except (OSError,ValueError,ImportError):
            self.stop(role,'SERIAL_ERROR')
            self.note(role,f'{name} 無法開啟，請關閉該埠 Monitor 或其他 GUI。')

    def reconnect(self):
        now=time.monotonic()
        if now<self.again or not self.retry:return
        self.again=now+1.5
        try: dev=devices()
        except (OSError,ImportError):return
        for role in tuple(self.retry):
            name=match_port(dev,self.saved.get(role))
            if name:
                {'A':self.aport,'B':self.bport,'C':self.port}[role].set(name)
                self.toggle(role,True)

    def receive(self):
        if self.uart is None:return
        n=self.uart.in_waiting
        if n:
            for line in self.framer.feed(self.uart.read(min(n,8192))):
                if self.session.feed(line,time.monotonic()):
                    st=self.session.state
                    self.saved['C']=self.openkey['C']
                    if self.trace_key==(st.boot,st.cid):
                        if not self.trace or self.trace[-1]!=st.phase:self.trace.append(st.phase)
                    elif self.trace_key and st.boot!=self.trace_key[0]:
                        self.trace_key=None
                        self.b.start(0)
        self.session.tick(time.monotonic())
    def key_event(self,role,line):
        if line in ('[KEY-'+role+'] 1','[KEY-'+role+'] 0'):
            self.keys[role]=(line.endswith('1'),time.monotonic())
            self.saved[role]=self.openkey[role]
            return True
        return False
    def hear_a(self):
        if self.auart is None:return
        n=self.auart.in_waiting
        if not n:return
        for line in self.aframer.feed(self.auart.read(min(n,8192))):
            key=self.key_event('A',line)
            m=re.fullmatch(r'\[ASTAT\] (\d+) ([046]) (\d+) (\d+) (\d+) (APPLY|RESEND) (ALLOW|DROP)',line)
            if m and self.trace_key and int(m[1])==self.trace_key[1]:
                self.astat=(int(m[1]),int(m[2]),int(m[3]),int(m[4]),int(m[5]),m[6])
            if key or m or line.startswith(('[A] APPLY','[A] RESEND','[A] TX DONE')):
                self.alog.write(datetime.now().isoformat(timespec="milliseconds")+' '+line+'\n')
                self.alog.flush()

    def hear(self):
        if self.buart is None:return
        n=self.buart.in_waiting
        if n:
            for line in self.bframer.feed(self.buart.read(min(n,8192))):
                if self.key_event('B',line) or self.b.feed(line):
                    self.saved['B']=self.openkey['B']
                    if 'ssid=' in line:line='[B] LINK UP'
                    self.blog.write(datetime.now().isoformat(timespec="milliseconds")+' '+line+'\n')
                    self.blog.flush()

    def send(self,target):
        if not self.uart:return
        try:
            self.receive()
            if not self.uart.in_waiting and self.session.request(target,time.monotonic(),self.uart.write):
                q=self.session.pending
                self.trace_key=(q.boot,q.cid)
                self.trace=[]
                self.astat=None
                self.b.start(q.cid)
                self.fault=''
        except (OSError,ValueError) as e:
            self.stop('C','SERIAL_ERROR')
            self.fault='送出異常，請核對燈態。未自動重送。'
        self.render()

    def update(self):
        for role,fn in [('C',self.receive),('A',self.hear_a),('B',self.hear)]:
            try:fn()
            except (OSError,ValueError):
                self.stop(role,'SERIAL_ERROR')
                self.note(role,role+' 序列埠中斷。')
        self.reconnect()
        self.render()
        self.root.after(65,self.update)
    def xy(self,*args):
        return tuple(round(self.k*v+(self.dx if i%2==0 else self.dy)) for i,v in enumerate(args))

    def box(self,x,y,w,h,fill,rad=0):
        if not rad:
            self.cv.create_rectangle(*self.xy(x,y,x+w,y+h),fill=fill,outline="")
            return
        pts=(x+rad,y,x+w-rad,y,x+w,y,x+w,y+rad,x+w,y+h-rad,x+w,y+h,
             x+w-rad,y+h,x+rad,y+h,x,y+h,x,y+h-rad,x,y+rad,x,y)
        self.cv.create_polygon(*self.xy(*pts),smooth=True,splinesteps=18,fill=fill,outline="")

    def dot(self,x,y,r,color):
        self.cv.create_oval(*self.xy(x-r,y-r,x+r,y+r),fill=color,outline="")

    def line(self,x,y,u,v,color=LINE,width=1,dash=None):
        self.cv.create_line(*self.xy(x,y,u,v),fill=color,width=max(1,self.k*width),dash=dash)

    def txt(self,x,y,s,size=15,color=INK,bold=False,anchor="w",mono=False):
        face=self.mono if mono else self.font
        self.cv.create_text(*self.xy(x,y),text=s,anchor=anchor,fill=color,
            font=(face,-max(10,round(size*self.k)),"bold" if bold else "normal"))

    def place(self,obj,x,y,w,h):
        a,b=self.xy(x,y)
        obj.place(x=a,y=b,width=round(self.k*w),height=round(self.k*h))

    def button(self,key,x,y,w,h,bg,fg,hover,enabled=True,size=15):
        b=self.buttons[key]
        b.configure(font=(self.font,-round(size*self.k),"bold"),
          state="normal" if enabled else "disabled",cursor="hand2" if enabled else "arrow",
          fg=fg,bg=bg if enabled else "#e5ebef",disabledforeground="#7b909e",
          activebackground=hover,activeforeground=fg)
        self.place(b,x,y,w,h)


    def render(self):
        now=time.monotonic()
        w,h=self.cv.winfo_width(),self.cv.winfo_height()
        s=self.session
        connected=self.uart is not None
        alive=bool(connected and s.online)
        st=s.state if alive else None
        q=s.pending if s else None
        last=s.history[0] if s and s.history else None
        recent=(s.history if s else [])+self.previous
        relevant=bool(st and self.trace_key==(st.boot,st.cid) and last and last.cid==st.cid)
        fresh=bool(relevant and not q and not s.notice and st.a==st.b=="UP")
        current=q or (last if relevant else None)
        code=('SENDING' if q and (not st or st.cid!=q.cid) else st.phase if q else
            last.result if relevant else st.phase if st else '')
        tx=current.sent if current else st.sent if st else '?'
        delay=max(0,math.ceil(s.guard-now)) if alive else 0
        ready=alive and s.ready(now)
        age=(now-self.b.last if self.b.last else 999)
        live_b=self.buart is not None and age<3
        held={r:(e[0] if e and now-e[1]<2.6 else None) for r,e in self.keys.items()}
        key=(self.astat,self.afault,tuple(held.values()),bool(self.auart),self.aport.get(),w,h,connected,st,code,tx,q.cid if q else 0,last,ready,delay,self.fault,self.bfault,
             bool(self.buart),live_b,tuple(vars(self.b).values()),tuple(self.retry),self.port.get(),self.bport.get(),
             s.notice if s else '',int(now-self.opened)>3)
        if key==self.signature or w<100:return
        self.signature=key
        self.k=min(w/1200,h/810)
        self.dx=(w-1200*self.k)/2
        self.dy=(h-810*self.k)/2
        self.cv.delete("all")
        t=self.txt
        soft="#d7f4ee"
        self.box(0,0,1200,76,NAVY)
        self.dot(47,38,20,"#104b54")
        for i in range(8):
            a=math.pi*i/4
            self.line(47+11*math.cos(a),38+11*math.sin(a),47+15*math.cos(a),38+15*math.sin(a),MINT,2)
        self.dot(47,38,7,MINT)
        t(82,37,'三板通訊實驗',20,WHITE,True)
        self.button('refresh',1098,19,76,38,'#24465a',WHITE,'#345567',True,14)
        for x,role,cbo,title,key,opened in [(242,'C',self.combo,'C 控制','connect',connected),(527,'A',self.acombo,'A 旁聽','watch',bool(self.auart)),(812,'B',self.bcombo,'B 旁聽','listen',bool(self.buart))]:
            t(x,38,title,15,WHITE,True)
            cbo.configure(state='disabled' if opened or role in self.retry else 'readonly',font=(self.mono,-round(15*self.k)))
            self.place(cbo,x+62,19,103,38)
            name='停止重連' if role in self.retry else ('中斷' if role=='C' else '停止') if opened else ('連線' if role=='C' else '旁聽')
            self.buttons[key].configure(text=name)
            self.button(key,x+174,19,87,38,MINT if role=='C' else soft,NAVY,'#adf0df',True,14)
        self.box(24,92,1152,72,WHITE,11)
        for j,(name,good,sub) in enumerate([
            ("C   閘道器",alive,f"UART   ·   開機 {st.boot}   /   序號 {st.seq}" if st else "USB UART    115200"),
            ("A   光源",st and st.a=="UP","GPIO18   ·   C 回報的心跳狀態"),
            ("B   感測器",st and st.b=="UP","GPIO4   ·   C 回報的心跳狀態")]):
            x=46+384*j
            if j:self.line(x-22,106,x-22,150)
            t(x,114,name,16,INK,True)
            if j:
                r='AB'[j-1]
                if held[r] is True:sub='BOOT 已按住  ·  '+('ON 測 4   /   OFF 測 6' if j==1 else 'OFF 測 3   /   ON 測 5')
                elif held[r] is False:sub='BOOT 已放開  ·  USB 旁聽中'
                else:sub='按鍵狀態未知  ·  檢查旁聽及版本'
            t(x,141,sub,13,AMBER if j and held[r] else MUTED,True)
            tone=TEAL if good else RED if (st or (not j and connected and now-self.opened>3)) else MUTED
            label='已連線' if good else '已離線' if st else '未確認' if j else ('等待狀態' if connected else '重連中' if 'C' in self.retry else '未連線')
            self.dot(x+256,127,5,tone)
            t(x+269,127,label,15,tone,True)
        for x,label in [(24,'照明控制'),(414,'B 板本地量測'),(804,'C 板確認結果')]:
            self.box(x,180,372,205,WHITE,12)
            t(x+21,207,label,16,INK,True)
        ident=current.cid if current else st.cid if st else 0
        t(375,207,('#'+str(ident)) if ident else '等待命令',15,MUTED,True,'e',True if ident else False)
        self.button("on",45,232,158,57,TEAL,WHITE,"#005c56",ready,18)
        self.button("off",216,232,158,57,"#244357",WHITE,"#173445",ready,18)
        if not st:msg='等候 C 板狀態' if connected else '請連線至 C 板'
        elif q:msg='等待此筆命令完成'
        elif st.a!='UP' or st.b!='UP':msg='節點離線，暫停操作'
        elif delay:msg=f'保護時間剩餘約 {delay} 秒'
        elif not ready:msg='C 正在處理命令'
        else:msg='可送出新命令'
        t(45,318,msg,15,TEAL if ready else MUTED,True)
        t(45,356,'目標   '+(current.target if current else '—'),15)
        t(375,356,('SET   '+{'0':'未交付','1':'已交付','?':'未確認'}[tx]),14,MUTED,True,'e')
        b=self.b
        local=bool(current and b.cid==current.cid and b.adc is not None and self.buart)
        reported=bool(fresh and code in ('OK','MISMATCH'))
        use_adc=b.adc if local else int(last.adc) if reported else None
        light=b.light if local else last.light if reported else 'UNKNOWN'
        origin='USB 旁聽' if local else '由 C 轉述' if reported else '等待紀錄' if self.buart else '未開旁聽'
        if self.buart and b.firmware=='DEMO' and not (reported and not local):origin='測試版 · USB'
        t(765,207,origin,13,TEAL if local else MUTED,True,'e')
        state={'ON':'燈亮','OFF':'燈滅','UNKNOWN':'讀取失敗' if use_adc==-1 else '未確認'}[light]
        color=RED if use_adc==-1 else TEAL if light=='ON' else INK if light=='OFF' else MUTED
        t(435,258,state,27,color,True)
        t(765,258,'ADC  '+(str(use_adc) if use_adc!=None and use_adc>=0 else '—'),21,INK,True,'e',True)
        self.box(435,299,330,7,'#e3ecef',3)
        if use_adc and use_adc>0:self.box(435,299,330*use_adc/4095,7,TEAL,3)
        from_board=bool(self.buart and b.device_threshold)
        threshold=b.device_threshold if from_board else self.threshold
        p=435+330*threshold/4095
        self.line(p,292,p,313,AMBER,2)
        t(435,329,('B 板門檻 ' if from_board else '參考門檻 ')+str(threshold),13,MUTED)
        t(765,329,'0 – 4095',13,MUTED,False,'e',True)
        v=b.verifies if current and b.cid==ident else None
        d=b.dropped if current and b.cid==ident else None
        foot=f'收到 VERIFY × {v}     測試丟棄 × {d}' if v is not None else 'B 串口僅供讀取，不接手控制' if self.buart else '選 B 的埠並按旁聽，可獨立看量測'
        if code=='READY_TIMEOUT' and d:foot=f'B 已略過 READY × {d}   ·   未量測'
        if code=='DONE_TIMEOUT':foot='C 未確認 DONE，尚未請求量測'
        if use_adc in (0,4095):foot='讀值到達量程端點，請檢查光路與接線'
        t(435,359,foot,13,AMBER if d or use_adc in (0,4095) else MUTED,True)
        t(1155,207,f'{last.ms} ms' if relevant and not q else '',14,MUTED,True,'e',True)
        title={'OK':'回報一致','MISMATCH':'光線不符','IDLE':'待命','SENDING':'傳送中'}.get(code,REASONS.get(code,STAGES.get(code,'尚未同步')))
        tone=TEAL if code=='OK' else RED if code=='MISMATCH' else AMBER if code not in ('','IDLE') else MUTED
        t(825,255,title,23 if len(title)>7 else 26,tone,True)
        t(825,294,code or '—',16,tone,True,'w',True)
        t(825,329,DESCRIPTIONS.get(code,'請查看下方紀錄。' if code else '尚未收到 C 的狀態。'),14,INK)
        t(825,359,'C 實測   '+(st.light+'    /    ADC  '+st.adc if st and code in ('OK','MISMATCH') else '未確認    /    ADC  —'),14,MUTED,True)
        self.box(24,401,1152,133,WHITE,12)
        t(45,427,'命令進度',16,INK,True)
        if current and self.astat and self.astat[0]==ident:
            _,test,rx,wr,drop,act=self.astat
            desc=(f'實驗 {test}    ' if test else '')+f'A 收到 SET × {rx}    ｜    GPIO 寫入 × {wr}    ｜    略過 DONE × {drop}    ｜    {act}'
            t(1155,427,desc,16,TEAL if test==6 and rx>=2 and wr==1 else AMBER if drop else INK,True,'e')
        else:t(1155,427,'進度依 C 回報  ·  A 旁聽可顯示寫入次數',13,MUTED,False,'e')
        flow=steps(code,tx,self.trace if current else [])
        for j,(label,desc) in enumerate([('REQ','C 接單'),('READY','B 準備'),('SET','交付指令'),('DONE','C 收到 A 回覆'),('RESULT','B 回覆')]):
            x=116+j*240
            if j<4:self.line(x+14,464,x+226,464,TEAL if flow[j+1]=='done' else LINE,3)
            kind=flow[j]
            c={'done':TEAL,'wait':'#ba6809','fail':RED,'idle':'#c5d3db'}[kind]
            self.dot(x,464,11,c)
            t(x,463,{'done':'✓','wait':'…','fail':'×','idle':'·'}[kind],15,WHITE,True,'center')
            t(x,501,label+'   '+desc,14,c if kind!='idle' else MUTED,True,'center')
        self.box(24,550,757,211,WHITE,12)
        t(44,577,'操作紀錄',16,INK,True)
        t(760,577,'最近 4 筆',13,MUTED,False,'e')
        self.box(42,598,720,27,PAPER)
        X=[51,148,273,338,527,619,691]
        for x,title in zip(X,['時間','命令 ID','目標','C 端結果','實測','ADC','耗時 ms']):t(x,611,title,12,MUTED,True)
        for j,r in enumerate(recent[:4]):
            y=642+j*31
            for i,(x,z) in enumerate(zip(X,[r.at,str(r.cid),r.target,r.result,r.light,r.adc,str(r.ms)])):
                t(x,y,z,14 if i!=3 or len(z)<17 else 12,(TEAL if r.result=='OK' else RED if r.result=='MISMATCH' else AMBER) if i==3 else INK,i==3,'w',True)
            if j<3:self.line(42,y+15,762,y+15)
        if not recent:t(401,681,'送出命令後，結果會顯示在這裡',15,MUTED,False,'center')
        self.box(797,550,379,211,WHITE,12)
        t(818,577,'C 收到的 ADC',16,INK,True)
        t(1155,577,'最近 10 筆有效值',12,MUTED,False,'e')
        points=[r for r in recent if r.adc.isdigit()][:10][::-1]
        for v in (0,4095,threshold):
            y=718-105*v/4095
            self.line(818,y,1154,y,AMBER if v==threshold else LINE,1,(5,4) if v==threshold else None)
        for j,r in enumerate(points):
            x=836+j*33
            y=718-105*int(r.adc)/4095
            self.line(x,718,x,y,'#cde9e4',8)
            self.dot(x,y,5,RED if r.result=='MISMATCH' else TEAL if r.light=='ON' else '#537cac')
        t(818,740,('虛線為 B 板門檻 ' if from_board else '虛線為參考門檻 ')+str(threshold),12,MUTED)
        t(1155,740,'舊 → 新',12,MUTED,False,'e')
        warn=self.fault or self.afault or self.bfault or (s.notice if s else '')
        bstate='未旁聽' if not self.buart else ('USB 正常' if live_b else '等待 B 紀錄')
        if live_b and self.b.wifi=='DOWN':bstate='B 回報 Wi-Fi 離線'
        t(27,786,warn or '按住 BOOT 後送命令     ｜     ③ B＋OFF　　④ A＋ON　　⑤ B＋ON　　⑥ A＋OFF     ｜     放開後下筆正常',14,RED if warn else MUTED,True)
        self.button('logs',1052,768,122,35,'#dcece9',TEAL,'#c7e7df',True,14)

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--port",default="",help="C board UART. Omit to choose from the list.")
    p.add_argument("--threshold",type=int,default=1470,help="Chart reference only")
    a=p.parse_args()
    if not 0<a.threshold<4095:
        p.error("Threshold must be between 1 and 4094")
    root=tk.Tk()
    Console(root,a.port,a.threshold)
    root.mainloop()


if __name__=="__main__":
    main()
