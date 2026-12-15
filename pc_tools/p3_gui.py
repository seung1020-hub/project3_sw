#!/usr/bin/env python3
"""
p3_gui.py — 지상국 관제 GUI (v1.1)

 위성에서 무선으로 받은 정보(TM, 경보, 사진)만 보여 주고, 명령(TC)은 버튼으로 보냅니다.
 지상국 Uno USB 포트 하나만 연결합니다. (각 보드 USB 로그를 보는 디버그 도구는 p3_monitor.py)

 화면 ① 위성 관제
   위: 요약 카드 (모드, 배터리, 확정 산불, 마지막 TM)
   가운데: 궤도 지도 (경도 0~360°, 위성 위치, 패스·일식 구간, 산불 위치와 현장 사진)
   왼쪽: 배터리 추이, 통신 상태 / 오른쪽: 이벤트 기록 / 아래: 명령 버튼
 화면 ② FreeRTOS 모니터
   경보 최대 지연, 고장 → SAFE 시간, 재전송·CRC 오류, 효과 비교용 기능 켬/끔

 사용:  python p3_gui.py COM7      (지상국 Uno 포트)
        python p3_gui.py --demo    (보드 없이 화면 확인용 가짜 데이터)
 필요:  pip install pyserial
"""
import os, re, sys, time, math, threading, queue, base64, datetime, random
import tkinter as tk
from tkinter import ttk

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from p3_photo import PhotoAssembler, W, H   # noqa: E402

PHOTO_DIR = os.path.join(HERE, "photos"); os.makedirs(PHOTO_DIR, exist_ok=True)
MODES = {0: "BOOT", 1: "NOMINAL", 2: "LOWPWR", 3: "SAFE"}
MODE_COLOR = {0: "#777777", 1: "#2e7d32", 2: "#1565c0", 3: "#c62828"}
FAULTS = {0: "-", 1: "PL watchdog", 2: "Nucleo HB", 3: "EPS HB", 4: "지상 명령", 5: "task watchdog"}
CMDS = {1: "SAFE 해제", 2: "강제 SAFE", 3: "사진 재요청", 7: "고장 주입", 8: "기능 설정"}
FEATS = [(0x01, "경보 SendToFront"), (0x02, "무선 Mutex"), (0x04, "Counting semaphore"), (0x08, "PL watchdog"), (0x10, "SAFE suspend")]
SITE_DEG = {"A": 60, "B": 180, "C": 300}       # Zybo 'cal'로 바꾼 값과 맞춰 주세요
ECL = (0.50, 0.35)                              # 무대 Uno 'ecl' 기본값 (시작 비율, 길이 비율)

RE_TM = re.compile(r"TM ((?:\w+=\d+ ?)+)")
RE_ALERT = re.compile(r"ALERT site=(\w) lat=([\d.\-]+) lon=([\d.\-]+) photo=(\d+)")
RE_LAP = re.compile(r"LAP period=(\d+) pass=(\d+)")
RE_FAULT = re.compile(r"SAT_FAULT reason=(\d+)(?: detail=(\d+))?")


def rgb332(v):
    r = v & 0xE0; g = (v << 3) & 0xE0; b = (v << 6) & 0xC0
    return r | (r >> 3), g | (g >> 3), b | (b >> 2)


def _png(w, h, rgb):
    import zlib, struct
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    def ch(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw)) + ch(b"IEND", b"")


def _smooth(rgb, zoom):
    """32x24를 zoom배로 쌍선형 보간 확대 (네모 블록 대신 부드럽게, 12/12)"""
    ow, oh = W * zoom, H * zoom
    out = bytearray(ow * oh * 3)
    def px(x, y, c): return rgb[(y * W + x) * 3 + c]
    for Y in range(oh):
        fy = max(0.0, min(H - 1.0, (Y + 0.5) / zoom - 0.5)); y0 = int(fy); y1 = min(H - 1, y0 + 1); ty = fy - y0
        for X in range(ow):
            fx = max(0.0, min(W - 1.0, (X + 0.5) / zoom - 0.5)); x0 = int(fx); x1 = min(W - 1, x0 + 1); tx = fx - x0
            o = (Y * ow + X) * 3
            for c in range(3):
                top = px(x0, y0, c) * (1 - tx) + px(x1, y0, c) * tx
                bot = px(x0, y1, c) * (1 - tx) + px(x1, y1, c) * tx
                out[o + c] = int(top * (1 - ty) + bot * ty + 0.5)
    return ow, oh, out


def photo_image(data, zoom):
    """반환: (원본 32x24 PNG - 저장용, 화면용 PhotoImage - 부드럽게 확대)"""
    rgb = []
    for v in data: rgb.extend(rgb332(v))
    png = _png(W, H, rgb)
    ow, oh, big = _smooth(rgb, zoom)
    return png, tk.PhotoImage(data=base64.b64encode(_png(ow, oh, big)))


class Link(threading.Thread):
    """지상국 Uno 시리얼 (또는 --demo 가짜 위성)"""
    def __init__(self, port, q):
        super().__init__(daemon=True); self.q = q; self.demo = port == "--demo"
        self.port = port
        # 받은 줄·보낸 명령을 "시각 포트 줄" 형식으로 저장 (문제 생기면 이 파일을 보내 주세요).
        # 기본: pc_tools/logs/gui_날짜_시각.log, P3_GUI_LOG=경로 로 바꿀 수 있음, --demo는 저장 안 함
        logp = os.environ.get("P3_GUI_LOG") or (None if self.demo else os.path.join(
            HERE, "logs", datetime.datetime.now().strftime("gui_%Y%m%d_%H%M%S.log")))
        if logp: os.makedirs(os.path.dirname(os.path.abspath(logp)), exist_ok=True)
        self.rawlog = open(logp, "a", encoding="utf-8") if logp else None
        if not self.demo:
            import serial
            self.ser = serial.Serial(port, 115200, timeout=0.1)
    def _raw(self, tag, s):
        if self.rawlog:
            self.rawlog.write("%s %s %s\n" % (datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3], tag, s)); self.rawlog.flush()
    def send(self, cmd):
        self._raw("SEND " + self.port, cmd)
        self.q.put(("tx", cmd))
        if not self.demo: self.ser.write((cmd + "\r\n").encode())
        else: self._demo_cmd(cmd)
    def run(self):
        if self.demo: return self._demo()
        buf = b""
        while True:
            buf += self.ser.read(self.ser.in_waiting or 1)
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                s = line.decode("utf-8", "replace").strip()
                if s: self._raw(self.port, s); self.q.put(("rx", s))
    # ---- 보드 없이 화면 확인 ----
    def _demo_cmd(self, cmd):
        if cmd == "fault": self.d["fault_at"] = time.time() + 0.6
        if cmd == "clear": self.d.update(mode=1, fault=0, detail=0)
        if cmd == "safe": self.d.update(mode=3, fault=4)
        if cmd.startswith("feat "): self.d["feat"] = int(cmd[5:], 16)
    def _demo(self):
        self.d = dict(mode=1, batt=80, fault=0, detail=0, fire=0, feat=31, fault_at=0)
        t0 = time.time(); lap = 40.0
        while True:
            t = time.time() - t0; deg = int((t % lap) / lap * 360); d = self.d
            if d["fault_at"] and time.time() > d["fault_at"]: d.update(mode=3, fault=1, detail=4, fault_at=0)
            ecl = ECL[0] * 360 <= deg < (ECL[0] + ECL[1]) * 360
            d["batt"] = max(5, min(100, d["batt"] + (-1 if ecl else 1) * random.choice([0, 1])))
            if d["mode"] != 3: d["mode"] = 2 if ecl or d["batt"] < 20 else 1
            if deg == 0: self.q.put(("rx", "[GND][INF][t=0] LAP period=40000 pass=6500 avg=40000 n=1"))
            if 55 < deg < 58 and random.random() < 0.3:
                d["fire"] += 1
                self.q.put(("rx", "[GND][INF][t=0] ALERT site=A lat=37.7500 lon=128.9000 photo=%d" % d["fire"]))
            self.q.put(("rx", "TM mode=%d batt=%d flags=%d slots=1 fault=%d detail=%d cmd=0 cmd_seq=0 cmd_res=0 fire=%d retry=%d crc=0 up=%d deg=%d alert_max=%d feat=%d next=0"
                        % (d["mode"], d["batt"], (1 if ecl else 0) | (2 if deg < 58 else 0) | 12, d["fault"], d["detail"], d["fire"],
                           int(t / 7), int(t), deg, 180 + d["fire"] * 3, d["feat"])))
            time.sleep(1)


class Gui:
    def __init__(self, root, port):
        self.root, self.q = root, queue.Queue()
        self.link = Link(port, self.q); self.link.start()
        self.photos = PhotoAssembler(); self.alerts = []; self.batt = []; self.tm = {}; self.last_tm = None
        self.lap_ms, self.pass_ms = 40000, 6500
        self.fault_click = None; self.fault_ms = []; self.img_refs = {}
        root.title("P3 지상국 관제 — " + port)
        root.configure(bg="#f4f6fb")
        nb = ttk.Notebook(root); nb.pack(fill="both", expand=True)
        self.ops = ttk.Frame(nb, padding=6); nb.add(self.ops, text="① 위성 관제")
        self.rt = ttk.Frame(nb, padding=10); nb.add(self.rt, text="② FreeRTOS 모니터")
        self._build_ops(); self._build_rt()
        root.after(100, self.poll)

    # ---------- 화면 ① ----------
    def _card(self, parent, title, col):
        f = tk.Frame(parent, bg="white", highlightbackground="#c9d0dc", highlightthickness=1, padx=10, pady=6)
        f.grid(row=0, column=col, sticky="ew", padx=4)
        tk.Label(f, text=title, bg="white", fg="#666", font=("Malgun Gothic", 9)).pack(anchor="w")
        v = tk.Label(f, text="-", bg="white", font=("Malgun Gothic", 18, "bold")); v.pack(anchor="w")
        return v

    def _build_ops(self):
        top = ttk.Frame(self.ops); top.pack(fill="x")
        for i in range(5): top.columnconfigure(i, weight=1)
        self.c_mode = self._card(top, "위성 모드", 0); self.c_batt = self._card(top, "배터리", 1)
        self.c_light = self._card(top, "조도센서 (EPS, 기준 300)", 2)
        self.c_fire = self._card(top, "확정 산불", 3); self.c_tm = self._card(top, "마지막 TM", 4)
        mid = ttk.Frame(self.ops); mid.pack(fill="both", expand=True, pady=6)
        left = ttk.Frame(mid, width=230); left.pack(side="left", fill="y")
        ttk.Label(left, text="배터리 추이", font=("Malgun Gothic", 10, "bold")).pack(anchor="w")
        self.bc = tk.Canvas(left, width=220, height=110, bg="white", highlightthickness=1, highlightbackground="#c9d0dc"); self.bc.pack()
        ttk.Label(left, text="통신 상태", font=("Malgun Gothic", 10, "bold")).pack(anchor="w", pady=(8, 0))
        self.comm = ttk.Label(left, text="-", font=("Consolas", 10), justify="left"); self.comm.pack(anchor="w")
        ttk.Label(left, text="현장 사진 (최근)", font=("Malgun Gothic", 10, "bold")).pack(anchor="w", pady=(8, 0))
        self.ph = tk.Label(left, text="(패스 때 도착)", bg="#ddd", width=28, height=8); self.ph.pack(anchor="w")
        self.map = tk.Canvas(mid, width=460, height=420, bg="white", highlightthickness=1, highlightbackground="#c9d0dc")
        self.map.pack(side="left", padx=6)
        right = ttk.Frame(mid); right.pack(side="left", fill="both", expand=True)
        ttk.Label(right, text="이벤트 기록", font=("Malgun Gothic", 10, "bold")).pack(anchor="w")
        self.ev = tk.Text(right, width=44, height=24, font=("Consolas", 9)); self.ev.pack(fill="both", expand=True)
        for tag, col in (("alert", "#c62828"), ("safe", "#c62828"), ("ok", "#2e7d32"), ("tx", "#1565c0")): self.ev.tag_config(tag, foreground=col)
        bot = ttk.Frame(self.ops); bot.pack(fill="x")
        for text, cmd in (("SAFE 해제", "clear"), ("강제 SAFE", "safe"), ("사진 재요청", "down"), ("고장 주입", "fault"), ("ping", "ping")):
            ttk.Button(bot, text=text, command=lambda c=cmd: self.cmd(c)).pack(side="left", padx=4, pady=4)

    def draw_map(self):
        c = self.map; c.delete("all"); cx, cy, r = 230, 210, 160
        def pt(deg, rr): a = math.radians(deg - 90); return cx + rr * math.cos(a), cy + rr * math.sin(a)
        c.create_oval(cx - r, cy - r, cx + r, cy + r, outline="#7aa36b", width=14)
        pass_deg = 360 * self.pass_ms / max(self.lap_ms, 1)
        c.create_arc(cx - r - 18, cy - r - 18, cx + r + 18, cy + r + 18, start=90 - pass_deg, extent=pass_deg, style="arc", outline="#00acc1", width=6)
        es, el = ECL[0] * 360, ECL[1] * 360
        c.create_arc(cx - r + 18, cy - r + 18, cx + r - 18, cy + r - 18, start=90 - es - el, extent=el, style="arc", outline="#455a64", width=6)
        c.create_text(cx, 14, text="패스(청록) · 일식(회색)  경도 0~360°", font=("Malgun Gothic", 9), fill="#555")
        for s, d in SITE_DEG.items():
            x, y = pt(d, r); c.create_oval(x - 7, y - 7, x + 7, y + 7, fill="#e53935", outline="")
            x2, y2 = pt(d, r + 26); c.create_text(x2, y2, text=s, font=("Arial", 12, "bold"), fill="#c62828")
        for a in self.alerts[-6:]:
            d = SITE_DEG.get(a["site"], 0); x, y = pt(d, r - 30)
            c.create_text(x, y, text="🔥", font=("Segoe UI Emoji", 14))
        deg = self.tm.get("deg", 0); x, y = pt(deg, r - 55)
        col = MODE_COLOR.get(self.tm.get("mode", 1), "#333")
        c.create_line(cx, cy, x, y, fill="#bbb", dash=(3, 3))
        c.create_rectangle(x - 12, y - 12, x + 12, y + 12, fill=col, outline="")
        c.create_text(x, y + 22, text="위성 %d°" % deg, font=("Malgun Gothic", 9))
        c.create_text(cx, cy, text="한 바퀴 %.1f s\n패스 %.1f s" % (self.lap_ms / 1000, self.pass_ms / 1000), font=("Malgun Gothic", 10), fill="#555")

    def draw_batt(self):
        c = self.bc; c.delete("all"); pts = self.batt[-60:]
        c.create_line(0, 110 - 20 * 1.1, 220, 110 - 20 * 1.1, fill="#ffcdd2", dash=(2, 2))
        if len(pts) > 1:
            c.create_line(*[v for i, b in enumerate(pts) for v in (i * 220 / 59, 110 - b * 1.1)], fill="#1565c0", width=2)

    # ---------- 화면 ② ----------
    def _build_rt(self):
        f = self.rt
        ttk.Label(f, text="실시간 지표 (TM)", font=("Malgun Gothic", 11, "bold")).grid(row=0, column=0, sticky="w")
        self.m_alert = self._metric(f, 1, "경보 최대 지연 (큐 → 지상 ACK)")
        self.m_fault = self._metric(f, 2, "고장 주입 → SAFE (GUI에서 잰 시간)")
        self.m_detail = self._metric(f, 3, "멈춘 task (task별 watchdog)")
        self.m_comm = self._metric(f, 4, "무선 재전송 / CRC 오류")
        self.m_cmd = self._metric(f, 5, "마지막 명령 결과")
        ttk.Separator(f).grid(row=6, column=0, columnspan=2, sticky="ew", pady=8)
        ttk.Label(f, text="효과 비교: 기능 켬/끔 (체크 해제 = 끔, '적용'을 누르면 위성에 명령)", font=("Malgun Gothic", 11, "bold")).grid(row=7, column=0, columnspan=2, sticky="w")
        self.fv = {}
        for i, (bit, name) in enumerate(FEATS):
            v = tk.IntVar(value=1); self.fv[bit] = v
            ttk.Checkbutton(f, text=name, variable=v).grid(row=8 + i, column=0, sticky="w")
        ttk.Button(f, text="적용", command=self.apply_feat).grid(row=13, column=0, sticky="w", pady=4)
        self.m_feat = ttk.Label(f, text="위성에 적용된 값: -", font=("Consolas", 10)); self.m_feat.grid(row=14, column=0, sticky="w")
        ttk.Label(f, text="우선순위 역전(inv)·공유 값 꼬임(race) 시험은 Zybo 콘솔에서 실행하고 결과를 보고서에 기록합니다.",
                  foreground="#666").grid(row=15, column=0, columnspan=2, sticky="w", pady=8)

    def _metric(self, f, row, name):
        ttk.Label(f, text=name, width=36).grid(row=row, column=0, sticky="w")
        v = ttk.Label(f, text="-", font=("Consolas", 12, "bold")); v.grid(row=row, column=1, sticky="w"); return v

    # ---------- 동작 ----------
    def log(self, s, tag=None):
        self.ev.insert("end", datetime.datetime.now().strftime("%H:%M:%S ") + s + "\n", tag); self.ev.see("end")

    def cmd(self, c):
        if c == "fault": self.fault_click = time.time()
        self.link.send(c)

    def apply_feat(self):
        mask = sum(bit for bit, v in self.fv.items() if v.get())
        self.cmd("feat %02X" % mask)

    def on_tm(self, kv):
        prev_mode = self.tm.get("mode")
        self.tm = kv; self.last_tm = time.time()
        mode = kv.get("mode", 0)
        self.c_mode.config(text=MODES.get(mode, "?"), fg=MODE_COLOR.get(mode, "#333"))
        self.c_batt.config(text="%d %%" % kv.get("batt", 0), fg="#c62828" if kv.get("batt", 0) < 20 else "#222")
        self.c_fire.config(text=str(kv.get("fire", 0)))
        if "ldr" in kv:                                   # 12/15: TM 끝에 조도센서 값 (EPS analogRead, 300 미만 = 일식)
            dark = kv.get("flags", 0) & 1
            self.c_light.config(text="%d  %s" % (kv["ldr"], "어두움" if dark else "밝음"), fg="#1565c0" if dark else "#e69500")
        else: self.c_light.config(text="(지상국 펌웨어 구버전)", fg="#999")
        self.batt.append(kv.get("batt", 0)); self.draw_batt()
        fl = kv.get("flags", 0)
        self.comm.config(text="패스 중 : %s\n일식    : %s\nNucleo  : %s\nEPS     : %s\n재전송  : %d\nCRC오류 : %d\n사진 칸 : %d (이어보낼 조각 %d)\n가동    : %d s" % (
            "예" if fl & 2 else "아니오", "예" if fl & 1 else "아니오", "연결" if fl & 4 else "끊김", "연결" if fl & 8 else "끊김",
            kv.get("retry", 0), kv.get("crc", 0), kv.get("slots", 0), kv.get("next", 0), kv.get("up", 0)))
        self.m_alert.config(text="%d ms" % kv.get("alert_max", 0))
        self.m_detail.config(text="task %d" % kv.get("detail", 0) if kv.get("detail") else "-")
        self.m_comm.config(text="%d / %d" % (kv.get("retry", 0), kv.get("crc", 0)))
        self.m_cmd.config(text="%s → %s" % (CMDS.get(kv.get("cmd", 0), "-"), {0: "성공", 1: "실패", 2: "무시(SAFE)"}.get(kv.get("cmd_res", 0), "?")))
        self.m_feat.config(text="위성에 적용된 값: 0x%02X" % kv.get("feat", 0))
        if mode == 3 and prev_mode != 3:
            self.log("SAFE 진입: %s" % FAULTS.get(kv.get("fault", 0), "?"), "safe")
            if self.fault_click:
                ms = (time.time() - self.fault_click) * 1000; self.fault_ms.append(ms); self.fault_click = None
                self.m_fault.config(text="%d ms (최대 %d, %d회)" % (ms, max(self.fault_ms), len(self.fault_ms)))
        if prev_mode == 3 and mode != 3: self.log("SAFE 해제 → %s" % MODES.get(mode), "ok")
        self.draw_map()

    def handle(self, s):
        m = RE_TM.search(s)
        if m:
            kv = {k: int(v) for k, v in (p.split("=") for p in m.group(1).split())}
            return self.on_tm(kv)
        r = self.photos.feed(s)
        if r:
            status, img, pid = r
            if img is not None and img[:2] == bytes([0xFF, 0xD8]):      # 12/12: 160x120 JPEG (Zybo가 압축)
                stamp = datetime.datetime.now().strftime("%H%M%S")
                with open(os.path.join(PHOTO_DIR, "gui_photo%s_%s.jpg" % (pid, stamp)), "wb") as f: f.write(img)
                try:
                    from PIL import Image, ImageTk
                    import io
                    im = Image.open(io.BytesIO(img)).convert("RGB").resize((W * 6, H * 6), Image.LANCZOS)
                    pi = ImageTk.PhotoImage(im)
                    self.img_refs["last"] = pi; self.ph.config(image=pi, text="", width=W * 6, height=H * 6)
                    self.log("사진 %s 도착 (%s)" % (pid, status), "ok")
                except Exception as e:
                    self.log("사진 %s JPEG 표시 실패: %s (pip install pillow)" % (pid, e), "safe")
            elif img is not None:
                png, pi = photo_image(img, 6)
                with open(os.path.join(PHOTO_DIR, "gui_photo%s_%s.png" % (pid, datetime.datetime.now().strftime("%H%M%S"))), "wb") as f: f.write(png)
                self.img_refs["last"] = pi; self.ph.config(image=pi, text="", width=W * 6, height=H * 6)
                self.log("사진 %s 도착 (%s)" % (pid, status), "ok")
            return
        m = RE_ALERT.search(s)
        if m:
            self.alerts.append(dict(site=m.group(1), lat=m.group(2), lon=m.group(3), photo=m.group(4)))
            self.log("🔥 산불 경보 %s  위도 %s 경도 %s (사진 %s)" % m.groups(), "alert"); self.draw_map(); return
        m = RE_LAP.search(s)
        if m:
            if int(m.group(1)) > 3000: self.lap_ms = int(m.group(1))
            if int(m.group(2)) > 0: self.pass_ms = int(m.group(2))
            self.draw_map(); return
        m = RE_FAULT.search(s)
        if m: self.log("위성 고장 알림: %s (task %s)" % (FAULTS.get(int(m.group(1)), "?"), m.group(2) or "-"), "safe"); return
        for key in ("PASS_START", "PASS_END", "RADIO_NO_ACK", "CMD_ACKED", "PONG"):
            if key in s: self.log(s.split("] ", 1)[-1]); return

    def poll(self):
        try:
            while True:
                kind, s = self.q.get_nowait()
                if kind == "tx": self.log("명령 → %s" % s, "tx")
                else: self.handle(s)
        except queue.Empty:
            pass
        if self.last_tm: self.c_tm.config(text="%.0f 초 전" % (time.time() - self.last_tm), fg="#c62828" if time.time() - self.last_tm > 3 else "#222")
        self.root.after(200, self.poll)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: python p3_gui.py COM7   (ground Uno port)  |  python p3_gui.py --demo")
        sys.exit(1)
    root = tk.Tk(); g = Gui(root, sys.argv[1]); g.draw_map(); root.mainloop()
