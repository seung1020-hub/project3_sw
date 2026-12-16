#!/usr/bin/env python3
"""
p3_dashboard.py — 지상국 관제 대시보드 (12/16, 관제실 화면 배치)

 위: 왼쪽 큰 지상 궤적 지도 (위도 약 10~62°N 띠, 경도 0~360°, 한국 포함) / 오른쪽 현장 사진
 아래: 이벤트 기록 · 위성 모드 · 태양 감지(조도센서) · 통신 상태 · 현재 위성 궤도(원형)
 맨 위 줄: 명령 버튼 (SAFE 해제, 강제 SAFE, 사진 재요청, 고장 주입, ping)

 위성 위치는 p3_gui.py와 같은 방식으로 예측합니다 (지상국 패스 신호로 0°에 맞추고, 패스 시간으로 속도 계산).
 지도 경도 = 패스 구간 가운데가 지상국(경희대) 위에 오도록 회전판 각도를 옮긴 값 (GS_LON).

 사용:  run_dashboard.bat 더블클릭 (지상국 Uno 포트를 자동으로 찾음, 마지막 포트는 dashboard_port.txt에 기억)
        python p3_dashboard.py            (포트 자동)
        python p3_dashboard.py COM12
        python p3_dashboard.py --demo
        python p3_dashboard.py --replay 로그파일 [HH:MM:SS] [배속]
 필요:  pip install pyserial pillow   (지도: map/ne_110m_land.geojson, Natural Earth 공개 데이터)
"""
import os, sys, json, time, math, queue, datetime, collections
import tkinter as tk

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p3_gui as G                                   # noqa: E402  (Link, Orbit, 사진 조립, 상수 재사용)

# ---- 색 (어두운 관제실 화면) ----
BG, PANEL, EDGE, TXT, DIM = "#0a1420", "#11223a", "#1f3a5c", "#e6eef8", "#7f93ad"
CYAN, GREEN, RED, AMBER, BLUE = "#22c3e6", "#3ddc84", "#ff5252", "#ffb300", "#5aa9ff"
OCEAN, LAND, GRID = "#0d2a45", "#2f5d43", "#1c3d5e"
MODE_COL = {0: DIM, 1: GREEN, 2: BLUE, 3: RED}
FONT = "Malgun Gothic"

# ---- 지도 (메르카토르: 실제 지구 비율, 가로 = 경도 360°, 위아래는 창 높이만큼만 보임) ----
CENTER_LAT = 28.0                                    # 지도 세로 가운데 위도 (한국 33~43°N이 가운데보다 조금 위)
LAT_LIMIT = (-75.0, 82.0)                            # 이 밖은 안 보이게 (지도 끝)
LON_LEFT = -30.0                                     # 지도 왼쪽 끝 경도 (대서양 가운데에서 자름)


def merc(lat):
    lat = max(-85.0, min(85.0, lat)); return math.log(math.tan(math.pi / 4 + math.radians(lat) / 2))
GS_LON, GS_LAT = 127.08, 37.24                       # 지상국 위치 (경희대 국제캠퍼스, 용인)
GS_NAME = "지상국 (경희대)"
TRACK_LAT = 37.0                                     # 위성 지상 궤적을 그릴 위도 (회전판 = 적도 궤도처럼 한 줄)
MAP_FILE = os.path.join(HERE, "map", "ne_110m_land.geojson")
PHOTO_ROTATE = 90                                    # 현장 사진 화면 회전 (시계 방향 도: 0, 90, 180, 270). 카메라가 옆으로 달려 있어 90 (12/16)

# ---- 무선 속도 추정 ----
# 지상국 Uno는 무선 프레임을 해석한 글자 줄만 PC로 보내므로, 줄 종류마다 무선 프레임 크기를 더해 bps를 추정
# 프레임 = 0xAA, TYPE, SEQ, LEN (4 B) + 데이터 + CRC8 (1 B)   (common/p3_proto.h)
FIRE_MERGE_DEG = 30.0                                # 이 각도 안의 새 경보는 같은 산불로 봄 (아이콘 하나)
FIRE_CHECK_S = 6.0                                   # 위성이 산불 지점을 다시 지난 뒤 이 시간 안에 경보가 없으면 "꺼짐"으로 지움
RADIO_BPS = 9600                                     # HC-12 설정 (FU3, 9600 bps)
BPS_WINDOW = 10.0                                    # 최근 몇 초로 계산할지


def frame_bytes(s):
    if " TM " in " " + s and "mode=" in s: return 5 + 23                  # P3_TM_LEN = 23
    if s.startswith("PHOTO_ROW") or "PHOTO_CHUNK" in s:
        m = s.rsplit("data=", 1)
        return 5 + 2 + (len(m[1].strip()) // 2 if len(m) == 2 else 24)    # 사진 번호·조각 번호 + 데이터
    for key, n in (("ALERT", 5 + 12), ("SAT_FAULT", 5 + 2), ("PHOTO_END", 5 + 2), ("PHOTO_INFO", 5 + 6),
                   ("PONG", 5 + 4), ("CMD_ACKED", 5 + 2), ("SAT_MODE", 5 + 1)):
        if key in s: return n
    return 0


def deg_to_lon(deg):
    """회전판 각도(0 = 패스 입구) → 지도 경도. 패스 구간 가운데가 지상국 위"""
    return (GS_LON - G.PASS_W_DEG / 2.0 + deg) % 360


def load_land():
    try:
        with open(MAP_FILE, encoding="utf-8") as f: d = json.load(f)
    except Exception:
        return []
    rings = []
    for ft in d["features"]:
        g = ft["geometry"]
        polys = g["coordinates"] if g["type"] == "MultiPolygon" else [g["coordinates"]]
        for poly in polys:
            ring = poly[0]
            if max(p[1] for p in ring) < LAT_LIMIT[0]: continue             # 남극은 건너뜀
            rings.append(ring)
    return rings


class Panel(tk.Frame):
    def __init__(self, parent, title, **kw):
        super().__init__(parent, bg=PANEL, highlightbackground=EDGE, highlightthickness=1, **kw)
        tk.Label(self, text=title, bg=PANEL, fg=CYAN, font=(FONT, 10, "bold"), anchor="w").pack(fill="x", padx=8, pady=(5, 2))
        self.body = tk.Frame(self, bg=PANEL); self.body.pack(fill="both", expand=True, padx=8, pady=(0, 6))


class Dashboard:
    def __init__(self, root, port, replay=None):
        self.root, self.q = root, queue.Queue()
        self.link = G.Link(port, self.q, replay); self.link.start()
        self.photos = G.PhotoAssembler(); self.alerts = []; self.alert_seen = {}
        self.tm, self.last_tm, self.tm_times = {}, None, collections.deque(maxlen=120)
        self.rx_log = collections.deque(maxlen=5000); self.rx_peak = 0      # (시각, 무선 바이트 추정)
        self.light = []; self.lap_ms = self.pass_ms = 0; self.lap_at = 0
        self.orbit = G.Orbit(self.link.clock()); self.land = load_land()
        self.orbit.moving = False                    # 켜면 지상국 위에 멈춰 있음 → 'tst run'(모니터)이나 첫 패스 때 돌기 시작
        self.photo_list = []; self.img_refs = {}; self.last_draw = 0; self.passing = False
        self.mon_path = self.mon_f = None; self.mon_pwm = None; self.last_run_t = -99
        self.fault_click = self.clear_click = self.safe_click = None; self.meas = []; self.rt_win = None; self.last_alert_max = None
        self.meas_csv = os.path.join(HERE, "logs", datetime.datetime.now().strftime("freertos_meas_%Y%m%d.csv"))
        os.makedirs(os.path.dirname(self.meas_csv), exist_ok=True)
        self.real = None; self.tb_dir = -1; self.tb_ecl = (131, 126)   # 무대 Uno 실제 각도 (GUI 각도, 받은 시각), 회전 방향, 일식 설정   # 모니터 로그 따라 읽기 (tst run/stop)
        root.title("P3 위성 관제 대시보드 — " + port); root.configure(bg=BG); root.geometry("1400x860")
        try: root.state("zoomed")                    # 화면 가득 (윈도우)
        except tk.TclError: pass
        self._build(); root.after(100, self.poll)

    # ================= 화면 =================
    def _build(self):
        r = self.root
        head = tk.Frame(r, bg=BG); head.pack(fill="x", padx=10, pady=(8, 4))
        tk.Label(head, text="🛰  P3 위성 관제", bg=BG, fg=TXT, font=(FONT, 16, "bold")).pack(side="left")
        self.h_mode = tk.Label(head, text="-", bg=BG, fg=DIM, font=(FONT, 13, "bold")); self.h_mode.pack(side="left", padx=16)
        self.h_clock = tk.Label(head, text="", bg=BG, fg=DIM, font=("Consolas", 12)); self.h_clock.pack(side="left", padx=8)
        self.force_pass = False                       # 지상국 'pol'로 포토인터럽터 판정을 뒤집어 패스를 강제로 켬 (정지 시험용, 12/16)
        self.fp_btn = tk.Button(head, text="강제 패스: 끔", command=self.toggle_force_pass, bg=EDGE, fg=TXT, activebackground=CYAN,
                                relief="flat", font=(FONT, 10, "bold"), padx=12, pady=3)
        self.fp_btn.pack(side="right", padx=(4, 16))
        for text, cmd, col in (("ping", "ping", EDGE), ("고장 주입", "fault", EDGE), ("사진 재요청", "down", EDGE),
                               ("강제 SAFE", "safe", "#7a2a2a"), ("SAFE 해제", "clear", "#1f6b45")):
            tk.Button(head, text=text, command=lambda c=cmd: self.cmd(c), bg=col, fg=TXT, activebackground=CYAN,
                      relief="flat", font=(FONT, 10, "bold"), padx=12, pady=3).pack(side="right", padx=4)

        top = tk.Frame(r, bg=BG); top.pack(fill="both", expand=True, padx=10)
        top.columnconfigure(0, weight=1); top.columnconfigure(1, weight=0, minsize=300); top.rowconfigure(0, weight=1)   # 사진 칸은 사진 폭만큼, 나머지는 지도 (12/16)
        pm = Panel(top, "지상 궤적 지도  ·  위성 위치는 예상값 (패스 때 보정)"); pm.grid(row=0, column=0, sticky="nsew", padx=(0, 5), pady=4)
        self.map = tk.Canvas(pm.body, bg=OCEAN, highlightthickness=0); self.map.pack(fill="both", expand=True)
        self.map.bind("<Configure>", lambda e: self.draw_land())
        pp = Panel(top, "현장 사진  ·  패스 때 도착"); pp.grid(row=0, column=1, sticky="nsew", padx=(5, 0), pady=4)
        self.ph = tk.Label(pp.body, text="(아직 받은 사진 없음)", bg=PANEL, fg=DIM, font=(FONT, 11)); self.ph.pack(fill="y", expand=True)
        self.ph_cap = tk.Label(pp.body, text="", bg=PANEL, fg=TXT, font=(FONT, 9), anchor="w", wraplength=290, justify="left"); self.ph_cap.pack(fill="x", pady=(4, 2))
        thumbs = tk.Frame(pp.body, bg=PANEL); thumbs.pack(fill="x")
        self.thumbs = []
        for i in range(4):
            l = tk.Label(thumbs, bg=PANEL); l.pack(side="left", expand=True, padx=2)
            self.thumbs.append(l)

        bot = tk.Frame(r, bg=BG, height=300); bot.pack(fill="x", padx=10, pady=(4, 10)); bot.pack_propagate(False)
        for i, w in enumerate((7, 5, 6, 5, 5)): bot.columnconfigure(i, weight=w, uniform="b")
        bot.rowconfigure(0, weight=1)
        p = Panel(bot, "이벤트 기록"); p.grid(row=0, column=0, sticky="nsew", padx=(0, 4))
        self.ev = tk.Text(p.body, bg="#06101b", fg=TXT, font=("Consolas", 9), relief="flat", wrap="word", height=10)
        self.ev.pack(fill="both", expand=True)
        for tag, col in (("alert", RED), ("safe", RED), ("ok", GREEN), ("tx", BLUE), ("pass", CYAN), ("dim", DIM)):
            self.ev.tag_config(tag, foreground=col)
        p = Panel(bot, "위성 모드"); p.grid(row=0, column=1, sticky="nsew", padx=4)
        self.m_mode = tk.Label(p.body, text="-", bg=PANEL, fg=DIM, font=(FONT, 22, "bold")); self.m_mode.pack(anchor="w", pady=(6, 0))
        self.m_info = tk.Label(p.body, text="", bg=PANEL, fg=TXT, font=(FONT, 10), justify="left", anchor="w"); self.m_info.pack(fill="x", pady=4)
        p = Panel(bot, "태양 감지 (EPS 조도센서, 기준 %d)" % G.LIGHT_THR); p.grid(row=0, column=2, sticky="nsew", padx=4)
        row = tk.Frame(p.body, bg=PANEL); row.pack(fill="x")
        self.s_val = tk.Label(row, text="-", bg=PANEL, fg=AMBER, font=("Consolas", 26, "bold")); self.s_val.pack(side="left")
        self.s_state = tk.Label(row, text="", bg=PANEL, fg=TXT, font=(FONT, 12, "bold")); self.s_state.pack(side="left", padx=10)
        self.s_chart = tk.Canvas(p.body, bg="#06101b", highlightthickness=0, height=150); self.s_chart.pack(fill="both", expand=True, pady=(4, 0))
        p = Panel(bot, "통신 상태"); p.grid(row=0, column=3, sticky="nsew", padx=4)
        self.c_txt = tk.Label(p.body, text="-", bg=PANEL, fg=TXT, font=(FONT, 9), justify="left", anchor="nw"); self.c_txt.pack(fill="both", expand=True)
        p = Panel(bot, "현재 위성 궤도 (회전판)"); p.grid(row=0, column=4, sticky="nsew", padx=(4, 0))
        self.orb = tk.Canvas(p.body, bg="#06101b", highlightthickness=0); self.orb.pack(fill="both", expand=True)

    # ================= 지도 =================
    def _fit(self, w, h):
        """메르카토르 축척: 가로 360° = 창 너비, 세로는 같은 축척으로 CENTER_LAT 중심 (지도 끝을 넘지 않게)"""
        self._s = w / (2 * math.pi); half = h / 2 / self._s
        top = merc(CENTER_LAT) + half
        top = min(top, merc(LAT_LIMIT[1])); top = max(top, merc(LAT_LIMIT[0]) + 2 * half)
        self._ytop = top

    def proj(self, lon, lat):
        w = self.map.winfo_width()
        return (lon - LON_LEFT) % 360 / 360 * w, (self._ytop - merc(lat)) * self._s

    def lat_at(self, y):
        return math.degrees(2 * math.atan(math.exp(self._ytop - y / self._s)) - math.pi / 2)

    def draw_land(self):
        c = self.map; c.delete("all"); w, h = c.winfo_width(), c.winfo_height()
        if w < 50: return
        self._fit(w, h)
        from PIL import Image, ImageDraw, ImageTk                        # 육지는 PIL로 그려 한 장으로 붙임 (Tk 다각형은 큰 대륙을 잘못 칠함)
        im = Image.new("RGB", (w, h), OCEAN); dr = ImageDraw.Draw(im)
        for ring in self.land:
            lons = [ring[0][0]]
            for p in ring[1:]:                                            # 경도 이어 붙이기 (날짜변경선 넘어도 끊기지 않게)
                d = p[0] - lons[-1]; lons.append(lons[-1] + d - 360 * round(d / 360))
            xs = [(lo - LON_LEFT) / 360 * w for lo in lons]
            ys = [(self._ytop - merc(p[1])) * self._s for p in ring]
            for k in (-1, 0, 1):
                pts = [(x + k * w, y) for x, y in zip(xs, ys)]
                if max(p[0] for p in pts) < 0 or min(p[0] for p in pts) > w: continue
                dr.polygon(pts, fill=LAND, outline="#4f8a63")
        im = self._zones(im, w, h)
        self.img_refs["land"] = ImageTk.PhotoImage(im)
        c.create_image(0, 0, image=self.img_refs["land"], anchor="nw")
        for lat in range(-60, 81, 15):                                    # 위도선
            y = self.proj(0, lat)[1]
            if 0 < y < h:
                c.create_line(0, y, w, y, fill=GRID)
                c.create_text(4, y - 2, text="%d°%s" % (abs(lat), "N" if lat >= 0 else "S"), anchor="sw", fill=DIM, font=("Arial", 8))
        for lon in range(-30, 330, 30):                                   # 경도선
            x = self.proj(lon, 0)[0]; c.create_line(x, 0, x, h, fill=GRID)
            c.create_text(x + 3, h - 3, text="%d°%s" % (abs((lon + 180) % 360 - 180), "E" if 0 <= (lon % 360) <= 180 else "W"), anchor="sw", fill=DIM, font=("Arial", 8))
        self.draw_dyn()

    def _zones(self, im, w, h):
        """고정 구간을 지도 배경에 반투명으로: 통신 구간(패스) 청록, 일식 구간 검정 (점무늬 대신)"""
        from PIL import Image, ImageDraw
        ov = Image.new("RGBA", (w, h), (0, 0, 0, 0)); dr = ImageDraw.Draw(ov)
        def band(d0, d1, rgba):
            x0 = (deg_to_lon(d0) - LON_LEFT) % 360 / 360 * w; x1 = x0 + (d1 - d0) / 360 * w
            for k in (0, -1): dr.rectangle([x0 + k * w, 0, x1 + k * w, h], fill=rgba)
        es, el = self.ecl_gui()
        band(es, es + el, (0, 0, 0, 110))                                  # 일식: 어둡게
        band(0, G.PASS_W_DEG, (34, 195, 230, 70))                          # 패스: 청록
        return Image.alpha_composite(im.convert("RGBA"), ov).convert("RGB")

    def draw_dyn(self):
        c = self.map; c.delete("dyn"); w, h = c.winfo_width(), c.winfo_height()
        if w < 50 or not hasattr(self, "_ytop"): return
        o, now = self.orbit, self.link.clock()
        es, el = self.ecl_gui()                                          # 구간 이름표 (색은 배경에 칠해 둠)
        x = min(max(self.proj(deg_to_lon(es + el / 2), 0)[0], 90), w - 90)   # 지도 끝에 걸리면 안쪽으로
        c.create_text(x, 10, text="일식 구간 (태양 안 보임)", anchor="n", fill=TXT, font=(FONT, 9, "bold"), tags="dyn")
        x = self.proj(deg_to_lon(G.PASS_W_DEG / 2), 0)[0]
        c.create_text(x, 10, text="통신 구간\n(패스)", anchor="n", fill=CYAN, font=(FONT, 9, "bold"), justify="center", tags="dyn")
        gx, gy = self.proj(GS_LON, GS_LAT)
        c.create_polygon(gx, gy - 9, gx - 7, gy + 5, gx + 7, gy + 5, fill=CYAN, outline="white", tags="dyn")
        c.create_text(gx + 10, gy + 8, text=GS_NAME, anchor="nw", fill="white", font=(FONT, 9, "bold"), tags="dyn")
        ty = self.proj(0, TRACK_LAT)[1]
        c.create_line(0, ty, w, ty, fill="#9fb7d1", dash=(2, 6), tags="dyn")      # 지상 궤적
        lg = [(CYAN, "통신 구간: 위성이 지상국과 교신 (사진 다운링크)"), ("#000000", "일식 구간: 태양이 안 보여 LOWPWR"),
              ("#9fb7d1", "점선: 위성 궤적 · 🛰 예상 위치 · 🔥 산불 경보 위치")]
        y0 = h - 64
        c.create_rectangle(6, y0 - 6, 330, h - 20, fill=PANEL, outline=EDGE, tags="dyn")   # 범례
        for i, (col, txt) in enumerate(lg):
            yy = y0 + i * 14
            c.create_rectangle(12, yy - 4, 22, yy + 5, fill=col, outline="#9fb7d1", tags="dyn")
            c.create_text(28, yy, text=txt, anchor="w", fill=TXT, font=(FONT, 8), tags="dyn")
        for a in self.alerts[-12:]:                                       # 산불: 경보 순간의 예상 위치
            if a["deg"] is None: continue
            fx = self.proj(deg_to_lon(a["deg"]), 0)[0]
            c.create_text(fx, ty - 16, text="🔥", font=("Segoe UI Emoji", 15), tags="dyn")
            c.create_text(fx, ty + 14, text="#%s" % a["photo"], fill=AMBER, font=("Arial", 8), tags="dyn")
        deg, real = self.sat_deg(now)
        if deg is not None:
            tail = 80                                                     # 지나온 궤적 80°를 밝게
            pts = []
            for i in range(21):
                d = deg - tail + tail * i / 20; x = self.proj(deg_to_lon(d), 0)[0]
                if pts and abs(x - pts[-2]) > w / 2: c.create_line(*pts, fill=CYAN, width=3, tags="dyn") if len(pts) > 3 else None; pts = []
                pts += [x, ty]
            if len(pts) > 3: c.create_line(*pts, fill=CYAN, width=3, tags="dyn")
            sx = self.proj(deg_to_lon(deg), 0)[0]; col = MODE_COL.get(self.tm.get("mode", 1), TXT)
            c.create_oval(sx - 16, ty - 16, sx + 16, ty + 16, outline=col, width=2, tags="dyn")
            c.create_text(sx, ty, text="🛰", font=("Segoe UI Emoji", 14), tags="dyn")
            c.create_text(sx, ty - 26, text=("위성 %.0f°E" % deg_to_lon(deg) if deg_to_lon(deg) <= 180 else "위성 %.0f°W" % (360 - deg_to_lon(deg))) + (" (실제 각도)" if real else " (예상)"),
                          fill=TXT, font=(FONT, 9, "bold"), tags="dyn")

    # ================= 원형 궤도 =================
    def draw_orbit(self):
        c = self.orb; c.delete("all"); w, h = c.winfo_width(), c.winfo_height()
        if w < 50: return
        r = max(20, min(w - 40, h - 70) / 2); cx, cy = w / 2, r + 16          # 아래 두 줄 글씨 자리 남김
        def pt(d, rr): a = math.radians(d - 90); return cx + rr * math.cos(a), cy + rr * math.sin(a)
        c.create_oval(cx - r, cy - r, cx + r, cy + r, outline=LAND, width=10)
        c.create_arc(cx - r - 12, cy - r - 12, cx + r + 12, cy + r + 12, start=90 - G.PASS_W_DEG, extent=G.PASS_W_DEG, style="arc", outline=CYAN, width=5)
        es, el = self.ecl_gui()
        c.create_arc(cx - r + 12, cy - r + 12, cx + r - 12, cy + r - 12, start=90 - es - el, extent=el, style="arc", outline=DIM, width=5)
        for a in self.alerts[-12:]:
            if a["deg"] is None: continue
            x, y = pt(a["deg"], r - 24); c.create_text(x, y, text="🔥", font=("Segoe UI Emoji", 10))
        o, now = self.orbit, self.link.clock(); deg = self.sat_deg(now)[0]
        if deg is not None:
            x, y = pt(deg, r); col = MODE_COL.get(self.tm.get("mode", 1), TXT)
            c.create_line(cx, cy, x, y, fill=EDGE, dash=(2, 3))
            c.create_oval(x - 8, y - 8, x + 8, y + 8, fill=col, outline="white")
            c.create_text(cx, cy - 8, text="%.0f°" % deg, fill=TXT, font=("Consolas", 14, "bold"))
        c.create_text(cx, cy + 12, text="패스 청록 · 일식 회색", fill=DIM, font=(FONT, 7))
        s = "%.1f°/s · 한 바퀴 %.1f s %s" % (o.speed, 360 / o.speed, "(패스 기준)" if o.calibrated else "(기본값)")
        if not o.moving: s = "회전 정지 (모터 멈춤)"
        s2 = ("마지막 패스 %.0f s 전" % (now - o.last_pass_t)) if o.last_pass_t else "패스 기다리는 중"
        if self.lap_ms: s2 += " · 실측 %.1f s" % (self.lap_ms / 1000)
        c.create_text(cx, h - 22, text=s, fill=TXT, font=(FONT, 9), anchor="s"); c.create_text(cx, h - 4, text=s2, fill=DIM, font=(FONT, 8), anchor="s")

    def draw_light(self):
        c = self.s_chart; c.delete("all"); w, h = c.winfo_width(), c.winfo_height(); pts = self.light[-60:]
        if w < 20: return
        top = max(400, max(pts) * 1.15 if pts else 0)
        def y(v): return h - 6 - v / top * (h - 12)
        c.create_line(0, y(G.LIGHT_THR), w, y(G.LIGHT_THR), fill=RED, dash=(4, 3))
        c.create_text(w - 4, y(G.LIGHT_THR) - 2, text="기준 %d" % G.LIGHT_THR, anchor="se", fill=RED, font=(FONT, 8))
        c.create_text(4, 3, text="최근 60초", anchor="nw", fill=DIM, font=(FONT, 8))
        if len(pts) > 1: c.create_line(*[v for i, b in enumerate(pts) for v in (i * w / 59, y(b))], fill=AMBER, width=2)

    # ================= 동작 =================
    def log(self, s, tag=None):
        if self.link._rt0 is None: ts = datetime.datetime.now().strftime("%H:%M:%S ")
        else: t = int(self.link.clock()); ts = "%02d:%02d:%02d " % (t // 3600 % 24, t // 60 % 60, t % 60)
        self.ev.insert("end", ts, "dim"); self.ev.insert("end", s + "\n", tag); self.ev.see("end")

    def toggle_force_pass(self):
        """정지 상태에서도 사진을 받게 패스를 강제로 켬/끔. 지상국 Uno 'pol' = 포토인터럽터 판정 뒤집기 (누를 때마다 바뀜)"""
        self.force_pass = not self.force_pass; self.link.send("pol")
        self.fp_btn.config(text="강제 패스: 켬" if self.force_pass else "강제 패스: 끔", bg="#8a5a00" if self.force_pass else EDGE)
        self.log("강제 패스 %s (지상국 pol, 시험용)" % ("켬 → 사진이 바로 내려옴" if self.force_pass else "끔 → 원래 패스 판정"), "pass")

    def cmd(self, c):
        now = self.link.clock()
        if c == "fault": self.fault_click = now; self.safe_click = None; self._fa_done = False  # 고장 주입 → SAFE 시간 재기
        if c == "safe": self.safe_click = now; self.fault_click = None; self._fa_done = False   # 강제 SAFE → SAFE 시간 재기
        if c == "clear": self.clear_click = now                       # SAFE 해제 → 복귀 시간 재기
        self.link.send(c)

    # ================= FreeRTOS 측정: 화면에는 안 띄우고 logs/freertos_meas_날짜.csv 에만 기록 (12/16) =================
    # 지상국에서 잴 수 있는 것: 버튼 → 무선 → 위성 → 무선 → 지상국 왕복 시간 (Zybo 내부 ms는 Zybo USB 콘솔 로그 필요)
    MEAS_KINDS = [("fault_alert", "고장 주입 → 지상국이 고장 알림 받음"), ("fault_safe", "고장 주입 → TM에 SAFE 표시"),
                  ("safe_alert", "강제 SAFE → 지상국이 SAFE 알림 받음"), ("safe_safe", "강제 SAFE → TM에 SAFE 표시"),
                  ("clear_ok", "SAFE 해제 명령 → 정상 모드 복귀"), ("alert_max", "산불 경보 최대 지연 (위성 큐 → 지상 ACK, TM)")]

    def feat_name(self, f):
        return "모두 켬" if f == 0x1F else "끔: " + ", ".join(n for b, n in G.FEATS if not f & b) if f is not None else "?"

    def record(self, kind, ms):
        feat = self.tm.get("feat")
        self.meas.append(dict(kind=kind, ms=ms, feat=feat, t=self.link.clock()))
        try:
            new = not os.path.exists(self.meas_csv)
            with open(self.meas_csv, "a", encoding="utf-8-sig") as f:
                if new: f.write("시각,측정,ms,기능(feat),기능 설명\n")
                f.write("%s,%s,%d,0x%02X,%s\n" % (datetime.datetime.now().strftime("%H:%M:%S"), dict(self.MEAS_KINDS)[kind], ms, feat or 0, self.feat_name(feat)))
        except OSError:
            pass

    def open_rt(self):
        if self.rt_win and self.rt_win.winfo_exists(): self.rt_win.lift(); return
        w = tk.Toplevel(self.root, bg=BG); w.title("FreeRTOS 측정 — 실시간"); w.geometry("900x620"); self.rt_win = w
        tk.Label(w, text="FreeRTOS 적용 효과 측정 (지상국 기준, 실시간)", bg=BG, fg=TXT, font=(FONT, 14, "bold")).pack(anchor="w", padx=12, pady=(10, 2))
        tk.Label(w, text="기능을 끄고 켜면서 같은 시험을 반복 → 아래 표에 조건별로 모임. 모든 값은 %s 에 자동 저장" % os.path.basename(self.meas_csv),
                 bg=BG, fg=DIM, font=(FONT, 9)).pack(anchor="w", padx=12)
        top = Panel(w, "지금 값 (TM)"); top.pack(fill="x", padx=10, pady=6)
        self.rt_now = tk.Label(top.body, text="-", bg=PANEL, fg=TXT, font=("Consolas", 10), justify="left", anchor="w"); self.rt_now.pack(fill="x")
        ctl = Panel(w, "기능 켬/끔 (체크 해제 = 끔) → '적용'을 누르면 위성에 명령"); ctl.pack(fill="x", padx=10, pady=6)
        row = tk.Frame(ctl.body, bg=PANEL); row.pack(fill="x")
        self.fv = {}
        for bit, name in G.FEATS:
            v = tk.IntVar(value=1 if (self.tm.get("feat", 0x1F) & bit) else 0); self.fv[bit] = v
            tk.Checkbutton(row, text=name, variable=v, bg=PANEL, fg=TXT, selectcolor=BG, activebackground=PANEL, font=(FONT, 9)).pack(side="left", padx=4)
        row2 = tk.Frame(ctl.body, bg=PANEL); row2.pack(fill="x", pady=(6, 0))
        for text, fn in (("적용", lambda: self.cmd("feat %02X" % sum(b for b, v in self.fv.items() if v.get()))),
                         ("고장 주입 (SAFE 시험)", lambda: self.cmd("fault")), ("SAFE 해제", lambda: self.cmd("clear")),
                         ("표 지우기", lambda: (self.meas.clear(), self.update_rt()))):
            tk.Button(row2, text=text, command=fn, bg=EDGE, fg=TXT, relief="flat", font=(FONT, 9, "bold"), padx=10).pack(side="left", padx=4)
        tb = Panel(w, "조건별 결과 (n = 횟수, ms)"); tb.pack(fill="both", expand=True, padx=10, pady=(6, 10))
        self.rt_tbl = tk.Text(tb.body, bg="#06101b", fg=TXT, font=("Consolas", 10), relief="flat"); self.rt_tbl.pack(fill="both", expand=True)
        self.update_rt()

    def update_rt(self):
        if not (self.rt_win and self.rt_win.winfo_exists()): return
        kv, now = self.tm, self.link.clock()
        n30 = sum(1 for t in self.tm_times if now - t <= 30)
        self.rt_now.config(text="위성 모드 %-8s  적용된 기능 0x%02X (%s)\n경보 최대 지연 %d ms   무선 재전송 %d   CRC 오류 %d   TM 수신률 %d %%   멈춘 task %s" % (
            G.MODES.get(kv.get("mode", 0), "?"), kv.get("feat", 0), self.feat_name(kv.get("feat")), kv.get("alert_max", 0),
            kv.get("retry", 0), kv.get("crc", 0), min(100, n30 * 100 // 30), kv.get("detail") or "-"))
        lines = ["%-36s %-28s %3s %7s %7s %7s" % ("측정", "조건(기능)", "n", "평균", "최소", "최대"), "-" * 96]
        for kind, label in self.MEAS_KINDS:
            groups = {}
            for m in self.meas:
                if m["kind"] == kind: groups.setdefault(m["feat"], []).append(m["ms"])
            for feat, v in sorted(groups.items(), key=lambda x: -(x[0] or 0)):
                lines.append("%-36s %-28s %3d %7d %7d %7d" % (label[:36], self.feat_name(feat)[:28], len(v), sum(v) / len(v), min(v), max(v)))
        if len(lines) == 2: lines.append("(아직 측정 없음: '고장 주입' → SAFE → 'SAFE 해제'를 기능 켬/끔으로 몇 번씩)")
        self.rt_tbl.delete("1.0", "end"); self.rt_tbl.insert("end", "\n".join(lines))

    def on_tm(self, kv):
        prev = self.tm.get("mode"); now = self.link.clock()
        self.tm = kv; self.last_tm = now; self.tm_times.append(now)
        mode = kv.get("mode", 0); col = MODE_COL.get(mode, TXT); name = G.MODES.get(mode, "?")
        self.m_mode.config(text=name, fg=col); self.h_mode.config(text="● " + name, fg=col)
        self.m_info.config(text="고장 원인 : %s\n확정 산불 : %d 건\n가동 시간 : %d s\n사진 칸   : %d / 4" % (
            G.FAULTS.get(kv.get("fault", 0), "?") if mode == 3 else "-", kv.get("fire", 0), kv.get("up", 0), kv.get("slots", 0)))
        if "ldr" in kv:
            dark = kv.get("flags", 0) & 1
            self.s_val.config(text=str(kv["ldr"]))
            self.s_state.config(text="일식 (태양 안 보임)" if dark else "☀ 태양 감지", fg=BLUE if dark else AMBER)
            self.light.append(kv["ldr"]); self.draw_light()
        if mode == 3 and prev != 3:
            self.log("SAFE 진입: %s" % G.FAULTS.get(kv.get("fault", 0), "?"), "safe")
            if self.fault_click and now - self.fault_click < 15: self.record("fault_safe", (now - self.fault_click) * 1000)
            if self.safe_click and now - self.safe_click < 15: self.record("safe_safe", (now - self.safe_click) * 1000)
            self.fault_click = self.safe_click = None
        if prev == 3 and mode != 3:
            self.log("SAFE 해제 → %s" % name, "ok")
            if self.clear_click and now - self.clear_click < 15: self.record("clear_ok", (now - self.clear_click) * 1000)
            self.clear_click = None
        am = kv.get("alert_max", 0)
        if am and am != self.last_alert_max and self.last_alert_max is not None: self.record("alert_max", am)
        self.last_alert_max = am
        self.update_rt()

    def comm_text(self):
        kv, now = self.tm, self.link.clock(); fl = kv.get("flags", 0)
        n30 = sum(1 for t in self.tm_times if now - t <= 30)
        age = "%.0f s 전" % (now - self.last_tm) if self.last_tm else "-"
        nb = sum(b for t, b in self.rx_log if now - t <= BPS_WINDOW)
        bps = nb * 8 / BPS_WINDOW; self.rx_peak = max(self.rx_peak, bps)
        return ("무선 수신 : %4.0f bps  (최근 %d초 추정)\n          %.0f %% / %d bps, 최고 %.0f\nTM 수신률 : %3d %%  (30초)\n마지막 TM : %s\n패스 중   : %s\nNucleo · EPS : %s · %s\n재전송 · CRC : %d · %d\n경보 지연 : %d ms (최대)" % (
            bps, BPS_WINDOW, bps * 100 / RADIO_BPS, RADIO_BPS, self.rx_peak,
            min(100, n30 * 100 // 30), age, "예" if self.passing else "아니오", "연결" if fl & 4 else "끊김", "연결" if fl & 8 else "끊김",
            kv.get("retry", 0), kv.get("crc", 0), kv.get("alert_max", 0)))

    @staticmethod
    def enhance(im, out_w, out_h):
        """보여 주는 사진만 보정 (12/16): 위성 원본·탐지에는 영향 없음.
        JPEG 블록 문지르기 → 밝기 범위 늘리기(색 톤 유지) → 어두우면 밝게 → 부드럽게 확대 → 조금 선명하게"""
        from PIL import Image, ImageFilter, ImageOps, ImageEnhance, ImageStat
        im = im.convert("RGB")
        im = im.resize((im.width * 4, im.height * 4), Image.BICUBIC).filter(ImageFilter.GaussianBlur(3.5))
        im = ImageOps.autocontrast(im, cutoff=1, preserve_tone=True)
        mean = ImageStat.Stat(im.convert("L")).mean[0]
        if mean < 110: im = ImageEnhance.Brightness(im).enhance(min(2.5, 120.0 / max(mean, 10)))
        im = ImageEnhance.Color(im).enhance(1.1)
        s = min(out_w / im.width, out_h / im.height)
        im = im.resize((max(1, int(im.width * s)), max(1, int(im.height * s))), Image.LANCZOS)
        return im.filter(ImageFilter.UnsharpMask(radius=2, percent=60, threshold=2))

    def show_photo(self, pid, img):
        from PIL import Image, ImageTk
        import io
        if img[:2] == bytes([0xFF, 0xD8]):
            im = Image.open(io.BytesIO(img)).convert("RGB")
            with open(os.path.join(G.PHOTO_DIR, "dash_photo%s_%s.jpg" % (pid, datetime.datetime.now().strftime("%H%M%S"))), "wb") as f: f.write(img)
        else:
            rgb = [];  [rgb.extend(G.rgb332(v)) for v in img]
            im = Image.frombytes("RGB", (G.W, G.H), bytes(rgb))
        if PHOTO_ROTATE: im = im.rotate(-PHOTO_ROTATE, expand=True)   # 보여 주는 사진만 돌림 (저장 파일은 원본)
        self.photo_list.append((pid, im))
        bh = max(200, self.ph.winfo_height()); bw = 2000                  # 높이에 맞춰 키우고, 폭은 사진 비율대로 (검은 여백 없음)
        s = min(bw / im.width, bh / im.height)
        big = ImageTk.PhotoImage(self.enhance(im, int(im.width * s), int(im.height * s)))   # 보정은 화면용만 (저장은 원본)
        self.img_refs["big"] = big; self.ph.config(image=big, text="")
        a = next((x for x in reversed(self.alerts) if str(pid) in x["photos"]), None)
        where = ("  ·  경보 위치 %.0f°" % deg_to_lon(a["deg"])) if a and a["deg"] is not None else ""
        self.ph_cap.config(text="사진 #%s  ·  %s 도착%s" % (pid, datetime.datetime.now().strftime("%H:%M:%S"), where))
        for i, (tp, tim) in enumerate(reversed(self.photo_list[-4:])):
            th = ImageTk.PhotoImage(self.enhance(tim, 66, 88)); self.img_refs["t%d" % i] = th
            self.thumbs[i].config(image=th, width=112, height=84)
        self.log("사진 #%s 도착" % pid, "ok")

    def handle(self, s):
        n = frame_bytes(s)
        if n: self.rx_log.append((self.link.clock(), n))
        m = G.RE_TM.search(s)
        if m: return self.on_tm({k: int(v) for k, v in (p.split("=") for p in m.group(1).split())})
        r = self.photos.feed(s)
        if r:
            status, img, pid = r
            if img is not None and "info missing" in status:          # 머리 정보를 못 받아 형식을 모르는 사진은 버림 (깨진 화면 방지)
                self.log("사진 #%s 정보 누락 → 다시 받을 때까지 표시 안 함" % pid, "dim"); return
            if img is not None:
                try: self.show_photo(pid, img)
                except Exception as e: self.log("사진 %s 표시 실패: %s (pip install pillow)" % (pid, e), "safe")
            return
        m = G.RE_ALERT.search(s)
        if m:
            pid = m.group(4)
            if pid in self.alert_seen: self.alert_seen[pid] += 1; return     # 재전송은 한 번만
            self.alert_seen[pid] = 0; now = self.link.clock(); deg = self.sat_deg(now)[0]
            lon = deg_to_lon(deg) if deg is not None else None
            near = None
            if deg is not None:
                near = next((a for a in self.alerts if a["deg"] is not None and abs((a["deg"] - deg + 180) % 360 - 180) <= FIRE_MERGE_DEG), None)
            if near:                                                   # 같은 산불을 다시 확인: 아이콘은 그대로, 확인 시각만 갱신
                near.update(photo=pid, last=now, check_at=None); near["photos"].append(pid)
                self.log("🔥 산불 다시 확인 #%s (같은 지점, 경도 %.0f°)" % (pid, lon), "alert"); return
            self.alerts.append(dict(photo=pid, photos=[pid], deg=deg, first=now, last=now, check_at=None))
            self.log("🔥 산불 경보 #%s — 예상 위치 경도 %s" % (pid, "%.0f°" % lon if lon is not None else "?"), "alert"); return
        m = G.RE_LAP.search(s)
        if m:
            if int(m.group(1)) > 3000: self.lap_ms = int(m.group(1))
            if int(m.group(2)) > 0: self.pass_ms = int(m.group(2))
            self.lap_at = self.link.clock(); return
        m = G.RE_FAULT.search(s)
        if m:
            self.log("위성 고장 알림: %s" % G.FAULTS.get(int(m.group(1)), "?"), "safe")
            now = self.link.clock()
            if self.fault_click and now - self.fault_click < 15 and not getattr(self, "_fa_done", False):
                self.record("fault_alert", (now - self.fault_click) * 1000); self._fa_done = True
            if self.safe_click and now - self.safe_click < 15 and not getattr(self, "_fa_done", False):
                self.record("safe_alert", (now - self.safe_click) * 1000); self._fa_done = True
            return
        if "PASS_START" in s:
            self.orbit.aos(self.link.clock()); self.passing = True; self.log("패스 시작 (AOS) — 위치 보정", "pass"); return
        if "PASS_END" in s:
            now = self.link.clock(); o = self.orbit; self.passing = False
            pm = self.pass_ms if self.lap_at and now - self.lap_at < 1.0 else None
            before = o.rejected; o.los(now, pm)
            if o.rejected > before: self.log("패스 끝 (LOS) — 잡음으로 보고 속도 유지", "dim")
            else: self.log("패스 끝 (LOS) — 다음 한 바퀴 약 %.1f s" % (360 / o.speed), "pass")
            return
        if "SAT_SIGNAL_LOST" in s: self.log("위성 신호 끊김 (3.5 s 이상)", "safe"); return
        for key in ("RADIO_NO_ACK", "CMD_ACKED", "PONG"):
            if key in s: self.log(s.split("] ", 1)[-1][:70], "dim"); return

    # ---- 모니터(run_monitor.bat) 로그로 무대 모터 출발·정지 알기 ----
    # 모니터가 무대 Uno(COM6)를 쓰므로 대시보드는 그 포트를 못 엶 → 같은 logs 폴더의 session_*.log를 따라 읽음
    def on_motor(self, run, why):
        now = self.link.clock(); o = self.orbit
        if run:
            if now - self.last_run_t < 2.0: return                     # 명령 줄과 응답 줄이 둘 다 와도 한 번만
            self.last_run_t = now; o.start(now)
            self.log("회전 시작 (%s) → 위성 위치를 지상국 바로 위로" % why, "pass")
        elif o.moving:
            o.stop(now); self.log("회전 정지 (%s) → 위치 멈춤" % why, "dim")

    # ---- 무대 Uno 실제 각도 (모니터 로그의 [ANG] deg=…, 0.2초마다) ----
    # 무대 각도: 패스 = 0 ~ PASSW°, 회전하면 각도가 줄어듦 (27°쪽으로 들어와 0°에서 나감, 12/16 로그)
    # GUI 각도: 0 = 패스 입구(AOS), 진행 방향으로 늘어남 → 줄어드는 방향이면 GUI = PASSW − 무대 각도
    def tb_to_gui(self, a):
        return (G.PASS_W_DEG - a) % 360 if self.tb_dir < 0 else a % 360

    def ecl_gui(self):
        es, el = self.tb_ecl
        return ((G.PASS_W_DEG - (es + el)) % 360, el) if self.tb_dir < 0 else (es % 360, el)

    def sat_deg(self, now):
        """(각도, 실제 여부): 1.5초 안에 받은 무대 각도가 있으면 그 값, 없으면 예측"""
        if self.real and now - self.real[1] <= 1.5: return self.real[0], True
        return self.orbit.deg(now), False

    def on_tb_line(self, line):
        import re
        now = self.link.clock()
        m = re.search(r"\[ANG\] deg=([\d.]+)", line) or re.search(r"\bANG=([\d.]+)", line)
        if m and "ERR" not in line.split("deg=")[-1][:30]:
            g = self.tb_to_gui(float(m.group(1)))
            self.real = (g, now)
            o = self.orbit; o.t0, o.deg0 = now, g                        # 각도가 끊겨도 그 자리에서 예측을 이어 가게
        m = re.search(r"PASSW=(\d+)", line)
        changed = False
        if m and int(m.group(1)) != G.PASS_W_DEG: G.PASS_W_DEG = int(m.group(1)); changed = True
        m = re.search(r"ECL=(\d+)\+(\d+)deg", line)
        if m and (int(m.group(1)), int(m.group(2))) != self.tb_ecl: self.tb_ecl = (int(m.group(1)), int(m.group(2))); changed = True
        m = re.search(r"\[PASS\] AOS deg=([\d.]+)", line)              # 패스 입구 각도로 회전 방향 판단
        if m:
            d = -1 if float(m.group(1)) > G.PASS_W_DEG / 2 else 1
            if d != self.tb_dir: self.tb_dir = d; changed = True
        if changed: self.draw_land()

    def follow_monitor(self):
        import glob, re
        if self.link._rt0 is not None: return                          # 재생 중에는 안 함
        files = glob.glob(os.path.join(HERE, "logs", "session_*.log"))
        if not files: return
        newest = max(files, key=os.path.getmtime)
        if newest != self.mon_path:
            if self.mon_f: self.mon_f.close()
            self.mon_path = newest; self.mon_f = open(newest, encoding="utf-8", errors="replace")
            self.mon_f.seek(0, 2); return                              # 예전 줄은 건너뜀
        for line in self.mon_f.readlines():
            if "[ANG]" in line or "ANG=" in line or "[PASS]" in line: self.on_tb_line(line)
            low = line.lower()
            if low.startswith("send") and re.search(r"\b(tst|com\d+)\s+(run|speed\s+[1-9]|jog)", low):
                self.on_motor(True, line.split(None, 2)[-1].strip())
            elif low.startswith("send") and re.search(r"\b(tst|com\d+)\s+(stop|all off|speed\s+0\b)", low):
                self.on_motor(False, line.split(None, 2)[-1].strip())
            m = re.search(r"\bPWM=(\d+)", line)
            if m:                                                      # 무대 Uno 응답: PWM 0 ↔ 양수 바뀔 때
                pwm = int(m.group(1))
                if self.mon_pwm == 0 and pwm > 0: self.on_motor(True, "PWM %d" % pwm)
                if self.mon_pwm and pwm == 0: self.on_motor(False, "PWM 0")
                self.mon_pwm = pwm

    def check_fires(self):
        """위성이 산불 지점을 다시 지나가면 확인 시작 → FIRE_CHECK_S 안에 그 근처 경보가 없으면 꺼진 것으로 보고 지움"""
        o, now = self.orbit, self.link.clock(); deg, real = self.sat_deg(now); prev = getattr(self, "_prev_deg", None)
        self._prev_deg = deg
        if deg is None or prev is None or not (o.moving or real): return
        step = (deg - prev) % 360
        if step > 180: return                                          # 위치가 크게 뛰면(패스 보정 등) 건너뜀
        lap = 360 / o.speed
        for a in self.alerts:
            if a["deg"] is None or a["check_at"] is not None or now - a["last"] < lap * 0.5: continue
            if (a["deg"] - prev) % 360 <= step:                        # 이번에 산불 지점을 지나감
                a["check_at"] = now + FIRE_CHECK_S
        for a in [a for a in self.alerts if a["check_at"] is not None and now >= a["check_at"]]:
            self.alerts.remove(a)
            self.log("산불 꺼짐 확인 — 다시 지났는데 경보 없음 (경도 %.0f°, 마지막 #%s)" % (deg_to_lon(a["deg"]), a["photo"]), "ok")

    def poll(self):
        try:
            while True:
                kind, s = self.q.get_nowait()
                if kind == "tx": self.log("명령 → %s" % s, "tx")
                else: self.handle(s)
        except queue.Empty:
            pass
        if time.time() - self.last_draw > 0.5:
            self.last_draw = time.time(); now = self.link.clock()
            try: self.follow_monitor()
            except Exception: pass
            self.check_fires()
            if self.link._rt0 is None: self.h_clock.config(text=datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"))
            else: t = int(now); self.h_clock.config(text="재생 %02d:%02d:%02d" % (t // 3600 % 24, t // 60 % 60, t % 60))
            self.draw_dyn(); self.draw_orbit(); self.c_txt.config(text=self.comm_text())
            if not self.light: self.draw_light()
        self.root.after(200, self.poll)


PORT_FILE = os.path.join(HERE, "dashboard_port.txt")       # 마지막으로 찾은 지상국 포트


def find_ground_port(wait_s=3.0):
    """연결된 COM 포트 중 지상국 Uno 찾기: 1초마다 오는 'TM mode=' 또는 '[GND]' 줄이 보이면 그 포트.
    DTR을 내린 채 열어서 Uno가 리셋되지 않게 함. ST-LINK(Nucleo)와 이미 열린 포트는 건너뜀."""
    import serial
    from serial.tools import list_ports
    ports = [p for p in list_ports.comports() if "STLink" not in (p.description or "") and "STMicro" not in (p.manufacturer or "")]
    names = [p.device for p in ports]
    try:
        saved = open(PORT_FILE, encoding="utf-8").read().strip()
        if saved in names: names.remove(saved); names.insert(0, saved)
    except OSError:
        pass
    busy = []
    for name in names:
        try:
            s = serial.Serial(); s.port, s.baudrate, s.timeout = name, 115200, 0.2
            s.dtr = False; s.rts = False; s.open()
        except Exception:
            busy.append(name); continue                            # 다른 프로그램이 쓰는 중
        buf, t0, asked = b"", time.time(), False
        while time.time() - t0 < wait_s:
            buf += s.read(256)
            if b"TM mode=" in buf or b"[GND]" in buf or b"beacon" in buf:   # beacon = 지상국 help 응답에만 있는 단어
                s.close(); open(PORT_FILE, "w", encoding="utf-8").write(name); return name, busy
            if not asked and time.time() - t0 > 1.2:                # 위성이 꺼져 TM이 없으면 help로 물어봄
                s.write(b"help\r\n"); asked = True
        s.close()
    return None, busy


if __name__ == "__main__":
    arg = sys.argv[1] if len(sys.argv) > 1 else None
    rp = None
    if arg == "--replay":
        rp = (sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None, float(sys.argv[4]) if len(sys.argv) > 4 else 1.0)
    root = tk.Tk()
    if arg is None:                                                # 더블클릭: 지상국 포트 자동으로 찾기
        root.withdraw()
        arg, busy = find_ground_port()
        if arg is None:
            from tkinter import messagebox
            try: saved = open(PORT_FILE, encoding="utf-8").read().strip()
            except OSError: saved = ""
            if saved and saved in busy:
                messagebox.showinfo("P3 관제 대시보드", "지상국 포트 %s를 다른 프로그램이 이미 쓰고 있습니다.\n\n"
                                    "대시보드가 이미 열려 있으면 그 창을 쓰세요 (작업 표시줄 확인).\n"
                                    "아니면 시리얼 모니터, p3_gui, 모니터 창을 닫고 다시 실행해 주세요." % saved)
            else:
                messagebox.showerror("P3 관제 대시보드", "지상국 Uno를 찾지 못했습니다.\n\n"
                                     "1) 지상국 Uno USB가 꽂혀 있는지\n2) 다른 프로그램(시리얼 모니터, p3_gui, 모니터 창)이 그 포트를 열고 있지 않은지%s\n"
                                     "확인한 뒤 다시 실행해 주세요.\n\n포트를 직접 지정: run_dashboard.bat COM12"
                                     % ("\n   (지금 쓰는 중인 포트: %s)" % ", ".join(busy) if busy else ""))
            sys.exit(1)
        root.deiconify()
    elif not arg.startswith("--"):
        try: open(PORT_FILE, "w", encoding="utf-8").write(arg)
        except OSError: pass
    Dashboard(root, arg, rp); root.mainloop()
