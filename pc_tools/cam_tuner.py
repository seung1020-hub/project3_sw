#!/usr/bin/env python3
"""
cam_tuner.py — Nucleo 카메라 기준값 튜닝 툴 (v1.1, 성능 확인용)

 - Nucleo USB(ST-LINK COM)에 연결해 'stream on'을 보내고, 매 프레임 사진(32x24)과 빨강 판정 결과를 실시간 표시
 - 슬라이더로 빨강 기준(min, margin, pixels)을 바꾸면 바로 'thr' 명령으로 Nucleo에 적용
 - '기록' 켜면 프레임마다 사진(PNG)과 값(CSV)을 상황 이름과 함께 저장 → 나중에 기준값·오탐률 분석, Zybo 2차 판단 개발에 사용
 - 상황별 집계: 상황 이름마다 "빨강으로 잡힌 프레임 수 / 전체"를 보여 줌 (산불 켬 = 높아야, 산불 끔·반사 = 0이어야)

 사용:  python cam_tuner.py COM5        (Nucleo 포트)
 필요:  pip install pyserial   (tkinter는 Python에 기본 포함)
 주의:  run_monitor.bat 이나 다른 터미널이 같은 포트를 열고 있으면 먼저 닫기
"""
import os, re, sys, time, threading, queue, zlib, struct, base64, csv, datetime
import tkinter as tk
from tkinter import ttk

try:
    import serial
except ImportError:
    print("pyserial is missing. Run:  python -m pip install pyserial"); sys.exit(1)

W, H, ZOOM = 32, 24, 12
HERE = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(HERE, "tuning", datetime.datetime.now().strftime("%Y%m%d_%H%M%S"))

RE_FRAME = re.compile(r"FRAME no=(\d+) red=(\d+) cx=(\d+) cy=(\d+) sum=(\d+) max=(\d+) thr=(\d+),(\d+),(\d+)")
RE_ROW = re.compile(r"PHOTO_ROW ([0-9A-Fa-f]{64})")


def rgb332(v):
    r = v & 0xE0; g = (v << 3) & 0xE0; b = (v << 6) & 0xC0
    return r | (r >> 3), g | (g >> 3), b | (b >> 2)


def png_bytes(w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


class Reader(threading.Thread):
    """시리얼에서 FRAME 줄 + PHOTO_ROW 24줄을 모아 한 프레임으로 큐에 넣음"""
    def __init__(self, ser, q):
        super().__init__(daemon=True); self.ser, self.q = ser, q
    def run(self):
        info, rows, buf = None, [], b""
        while True:
            try:
                buf += self.ser.read(self.ser.in_waiting or 1)
            except serial.SerialException:
                self.q.put(("err", "serial closed")); return
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                s = line.decode("utf-8", "replace").strip()
                m = RE_FRAME.search(s)
                if m:
                    info, rows = [int(x) for x in m.groups()], []
                    continue
                m = RE_ROW.search(s)
                if m and info is not None:
                    rows.append(bytes.fromhex(m.group(1)))
                    if len(rows) == H:
                        self.q.put(("frame", info, b"".join(rows))); info = None
                    continue
                if s:
                    self.q.put(("log", s))


class App:
    def __init__(self, root, port):
        self.root, self.q = root, queue.Queue()
        self.ser = serial.Serial(port, 115200, timeout=0.05)
        time.sleep(0.2)
        self.send("stream on"); self.last_frame = time.time(); self.last_ask = time.time()
        Reader(self.ser, self.q).start()
        self.stats, self.recording, self.writer, self.csvf = {}, False, None, None

        root.title(f"P3 카메라 튜닝 툴 — {port}")
        left = ttk.Frame(root, padding=8); left.grid(row=0, column=0, sticky="n")
        right = ttk.Frame(root, padding=8); right.grid(row=0, column=1, sticky="nw")

        self.canvas = tk.Canvas(left, width=W * ZOOM, height=H * ZOOM, bg="black", highlightthickness=0)
        self.canvas.pack()
        self.info = ttk.Label(left, text="연결됨. 프레임 기다리는 중...", font=("Consolas", 11), width=62, anchor="w")   # 글자 수가 바뀌어도 창 크기 고정 (12/16)
        self.info.pack(anchor="w", pady=(6, 0))
        self.verdict = tk.Label(left, text="-", font=("Malgun Gothic", 16, "bold"), width=22, anchor="w")
        self.verdict.pack(anchor="w")

        ttk.Label(right, text="빨강 기준값 (바꾸면 바로 Nucleo에 적용)", font=("Malgun Gothic", 10, "bold")).pack(anchor="w")
        self.vmin = self._slider(right, "R 최소 (min)", 0, 255, 150)
        self.vmar = self._slider(right, "R − G/B 차이 (margin)", 0, 200, 125)   # 12/16 Nucleo 기본값과 같게
        self.vpix = self._slider(right, "최소 픽셀 수 (pixels)", 1, 50, 7)
        ttk.Separator(right).pack(fill="x", pady=6)
        ttk.Label(right, text="카메라 노출 (낮을수록 켜진 LED만 보임, 0 = 자동) — 놓으면 바로 적용", font=("Malgun Gothic", 10, "bold")).pack(anchor="w")
        self.vexp = self._slider(right, "노출 (exposure)", 0, 64, 8, on_release=self.apply_exp)   # 12/16: Nucleo 기본값 8

        ttk.Separator(right).pack(fill="x", pady=8)
        ttk.Label(right, text="기록 (상황 이름별로 저장·집계)", font=("Malgun Gothic", 10, "bold")).pack(anchor="w")
        self.label = tk.StringVar(value="fire_on")
        row = ttk.Frame(right); row.pack(anchor="w", pady=2)
        ttk.Label(row, text="상황:").pack(side="left")
        ttk.Combobox(row, textvariable=self.label, width=16,
                     values=["fire_on", "fire_off", "light_off", "sun_reflect", "red_object", "map_only"]).pack(side="left", padx=4)
        self.recbtn = ttk.Button(right, text="● 기록 시작", command=self.toggle_rec); self.recbtn.pack(anchor="w", pady=2)
        self.stat_lbl = ttk.Label(right, text="", font=("Consolas", 10), justify="left", width=48); self.stat_lbl.pack(anchor="w", pady=4)

        ttk.Separator(right).pack(fill="x", pady=8)
        self.log = tk.Text(right, width=60, height=10, font=("Consolas", 9)); self.log.pack()
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.img = None
        root.update_idletasks(); root.geometry("%dx%d" % (root.winfo_reqwidth() + 10, root.winfo_reqheight() + 10))   # 처음 크기로 고정
        root.after(30, self.poll)

    def apply_exp(self):
        self.send(f"exp {self.vexp.get()}")

    def _slider(self, parent, name, lo, hi, init, on_release=None):
        var = tk.IntVar(value=init)
        f = ttk.Frame(parent); f.pack(anchor="w", fill="x")
        ttk.Label(f, text=name, width=22).pack(side="left")
        val = ttk.Label(f, text=str(init), width=4); val.pack(side="right")
        s = ttk.Scale(f, from_=lo, to=hi, orient="horizontal", length=200,
                      command=lambda v: (var.set(int(float(v))), val.config(text=str(int(float(v))))))
        s.set(init); s.pack(side="right")
        s.bind("<ButtonRelease-1>", lambda e: (on_release or self.apply_thr)())
        return var

    def send(self, cmd):
        self.ser.write((cmd + "\r\n").encode())

    def apply_thr(self):
        self.send(f"thr {self.vmin.get()} {self.vmar.get()} {self.vpix.get()}")

    def toggle_rec(self):
        self.recording = not self.recording
        if self.recording and not self.writer:
            os.makedirs(OUT_DIR, exist_ok=True)
            self.csvf = open(os.path.join(OUT_DIR, "frames.csv"), "w", newline="", encoding="utf-8")
            self.writer = csv.writer(self.csvf)
            self.writer.writerow(["time", "label", "frame", "red_cnt", "cx", "cy", "red_sum", "red_max", "thr_min", "thr_margin", "thr_pixels", "png"])
        self.recbtn.config(text="■ 기록 멈춤" if self.recording else "● 기록 시작")
        self.addlog(f"기록 {'시작' if self.recording else '멈춤'} → {OUT_DIR}")

    def addlog(self, s):
        self.log.insert("end", s + "\n"); self.log.see("end")

    def show(self, info, data):
        no, red, cx, cy, ssum, smax, tmin, tmar, tpix = info
        rgb = []
        for v in data: rgb.extend(rgb332(v))
        png = png_bytes(W, H, rgb)
        self.img = tk.PhotoImage(data=base64.b64encode(png)).zoom(ZOOM)
        self.canvas.delete("all"); self.canvas.create_image(0, 0, image=self.img, anchor="nw")
        hit = red >= tpix
        if red:
            x, y = cx * ZOOM + ZOOM // 2, cy * ZOOM + ZOOM // 2
            self.canvas.create_oval(x - 18, y - 18, x + 18, y + 18, outline="yellow", width=3)
        self.info.config(text=f"frame {no}  red={red}  center=({cx},{cy})  sum={ssum}  max={smax}  thr={tmin},{tmar},{tpix}")
        self.verdict.config(text="산불 후보 (빨강 잡힘)" if hit else "빨강 없음", fg="#c62828" if hit else "#2e7d32")
        if self.recording:
            lab = self.label.get()
            name = f"{lab}_{no:05d}.png"
            with open(os.path.join(OUT_DIR, name), "wb") as f: f.write(png)
            self.writer.writerow([datetime.datetime.now().isoformat(timespec="milliseconds"), lab, no, red, cx, cy, ssum, smax, tmin, tmar, tpix, name])
            st = self.stats.setdefault(lab, [0, 0]); st[1] += 1; st[0] += 1 if hit else 0
            self.stat_lbl.config(text="\n".join(f"{k:12s} 빨강 {v[0]:4d} / {v[1]:4d}  ({100 * v[0] // max(v[1], 1)}%)" for k, v in self.stats.items()))

    def poll(self):
        try:
            while True:
                item = self.q.get_nowait()
                if item[0] == "frame": self.last_frame = time.time(); self.show(item[1], item[2])
                elif item[0] == "log":
                    if "PHOTO_" not in item[1]: self.addlog(item[1])
                else: self.addlog("!! " + item[1])
        except queue.Empty:
            pass
        now = time.time()                                   # 3초 넘게 프레임이 없으면 (Nucleo 재부팅 등) stream on 다시
        if now - self.last_frame > 3 and now - self.last_ask > 3:
            self.last_ask = now; self.send("stream on")
        self.root.after(30, self.poll)

    def close(self):
        try: self.send("stream off")
        except Exception: pass
        if self.csvf: self.csvf.close()
        self.root.destroy()


if __name__ == "__main__":
    port = sys.argv[1] if len(sys.argv) > 1 else None
    if port is None:                                   # 더블클릭: Nucleo(ST-LINK) 포트 자동으로 찾기 (12/16)
        import serial.tools.list_ports
        ports = serial.tools.list_ports.comports()
        st = [p.device for p in ports if "STLink" in (p.description or "") or "STMicro" in (p.manufacturer or "")]
        if len(st) == 1: port = st[0]
        else:
            print("Nucleo 포트를 %s. usage: cam_tuner.bat COM11" % ("못 찾았습니다" if not st else "여러 개 찾았습니다 " + ", ".join(st)))
            for p in ports: print("  ", p.device, p.description)
            sys.exit(1)
        print("Nucleo 포트:", port)
    root = tk.Tk(); App(root, port); root.mainloop()
