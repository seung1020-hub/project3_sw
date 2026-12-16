#!/usr/bin/env python3
"""
p3_monitor.py — Project 3 통합 모니터 (모든 보드 로그를 한 화면에)

 - PC에 연결된 모든 COM 포트를 115200으로 열고, 줄마다 보드 태그([ZYB] [NUC] [GND] [EPS] [TST])로 구분해 시간순 출력
 - ERR는 빨강, WRN은 노랑. 로그 끝의 '-> E-XXXX' 코드가 있으면 한글 원인/해결 힌트를 바로 아래에 출력
 - 모든 로그를 logs/session_날짜.log 로 저장 (문제 생기면 이 파일을 AI에게 주세요)
 - 사진(Nucleo 'snap' 또는 지상국 수신)을 photos/*.png 로 저장하고 창에 크게 표시
 - 명령 보내기: 'nuc status', 'zyb fault', 'gnd clear' 처럼 [보드태그 소문자] + 명령 입력. 'ports' = 포트 목록, 'quit' = 종료

 사용:  python p3_monitor.py              (모든 포트 자동)
        python p3_monitor.py COM5 COM7    (지정한 포트만)
        python p3_monitor.py --nogui      (사진 창 없이)
 필요:  pip install pyserial
"""
import os, re, sys, time, threading, queue, zlib, struct, datetime

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    print("pyserial is missing. Run:  python -m pip install pyserial")
    sys.exit(1)

BAUD = 115200
HERE = os.path.dirname(os.path.abspath(__file__))
LOG_DIR = os.path.join(HERE, "logs"); PHOTO_DIR = os.path.join(HERE, "photos")
os.makedirs(LOG_DIR, exist_ok=True); os.makedirs(PHOTO_DIR, exist_ok=True)

if os.name == "nt":
    os.system("")  # Windows 콘솔 ANSI 색 켜기
RED, YEL, GRN, CYA, DIM, RST = "\033[91m", "\033[93m", "\033[92m", "\033[96m", "\033[90m", "\033[0m"

# 에러 코드 → 한글 힌트 (docs/ERROR_CODES.md 와 같은 내용 요약)
HINTS = {
    "E-NUC-CAM1": "카메라가 SCCB(I2C)에 응답 없음: 3V3/GND, SIOC=PB10, SIOD=PB11, 4.7k 풀업 2개 확인",
    "E-NUC-CAM2": "카메라 ID가 다름: OV7670이 아니거나 SIOC/SIOD가 바뀜",
    "E-NUC-CAM3": "VSYNC 펄스 없음/프레임 안 옴: VSYNC=PA0, WEN=PA4, WRST=PB12, 카메라 RST=3V3, PWDN=GND 확인",
    "E-NUC-Q": "Nucleo 송신 큐가 가득: Zybo 링크가 막혔거나 너무 많이 보냄 (일시적이면 무시)",
    "E-NUC-FAULT": "Nucleo가 멈춤(HardFault/stack/heap): 로그 직전 내용과 함께 AI에게 전달",
    "E-LINK-CRC": "frame CRC 오류: 선 접촉 불량, GND 공통 연결 안 됨, 속도(baud) 불일치",
    "E-ZYB-HB": "보드 heartbeat 끊김 → SAFE: 해당 보드 전원/선(JD1~JD4) 확인, 분압 저항 확인",
    "E-ZYB-WDT": "PL watchdog 만료(정상 시연이면 OK): 결함 주입 후라면 지상국 버튼1 또는 'zyb clear'",
    "E-ZYB-PHOTO": "Zybo 사진 칸 4개가 가득: 패스가 안 와서 전송 못 함 (지상국 포토인터럽터 확인)",
    "E-ZYB-FAULT": "Zybo 소프트웨어 멈춤: run.bat 다시 실행, 로그를 AI에게",
    "E-RADIO-ACK": "무선 ACK 없음: 상대 보드 켜짐? HC-12 선(TX↔RX 교차), SET=HIGH, 두 모듈 채널/속도 같음?",
    "E-RADIO-AT": "HC-12 AT 응답 없음: VCC/GND, TXD/RXD 교차, SET 핀, 모듈 속도 9600인지",
    "E-UNO-RAM": "Uno RAM 부족: 다른 스케치/라이브러리 섞였는지 확인, 원본 .hex로 다시 업로드",
}

lines_q = queue.Queue()
photo_q = queue.Queue()
tag_port = {}          # 'NUC' -> serial object
ang_on_sent = {}       # 무대 Uno에 ang on을 보냈는지 (포트별)
show_ang = {"n": 0}    # 'tst ang' 직후 화면에 보여 줄 각도 줄 수
ports = {}             # name -> serial object
logf = open(os.path.join(LOG_DIR, datetime.datetime.now().strftime("session_%Y%m%d_%H%M%S.log")), "w", encoding="utf-8")
state = {"mode": "?", "alert": "-", "pass": "-", "last_err": "-"}


def png_bytes(w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def rgb332_to_rgb(data, scale=10):
    w, h = 32, 24
    out = []
    for y in range(h * scale):
        for x in range(w * scale):
            v = data[(y // scale) * w + (x // scale)] if (y // scale) * w + (x // scale) < len(data) else 0
            out += [(v & 0xE0), ((v << 3) & 0xE0), ((v << 6) & 0xC0)]
    return w * scale, h * scale, out


def save_photo(src, pid, data):
    w, h, rgb = rgb332_to_rgb(data)
    fn = os.path.join(PHOTO_DIR, "%s_photo%s_%s.png" % (src, pid, datetime.datetime.now().strftime("%H%M%S")))
    with open(fn, "wb") as f:
        f.write(png_bytes(w, h, rgb))
    photo_q.put(fn)
    return fn


class PhotoAsm:
    def __init__(self): self.rows = []; self.chunks = {}; self.pid = None


asm = PhotoAsm()
sys.path.insert(0, HERE)
from p3_photo import PhotoAssembler   # noqa: E402
ground_photos = PhotoAssembler()


def handle_line(port, line):
    m = re.match(r"\[(ZYB|NUC|GND|EPS|TST)\]", line)
    if m:
        tag_port[m.group(1)] = ports.get(port)
    elif line.startswith("P3 TESTBED") or re.match(r"\[(ANG|PASS|SUN|FIRE)\]", line):   # v1.3 AS5600 테스트베드는 [TST] 태그 없이 출력
        tag_port["TST"] = ports.get(port)
        if line.startswith("P3 TESTBED") or not ang_on_sent.get(port):     # 12/16: 대시보드가 실제 각도를 쓰도록 0.2초마다 각도 출력 켜기
            ang_on_sent[port] = True
            try: ports[port].write(b"ang on\r\n"); logf.write("SEND TST ang on (auto)\n")
            except Exception: pass
    # 사진: Nucleo 콘솔 형식
    if line.startswith("PHOTO_BEGIN"):
        asm.rows = []; asm.pid = re.search(r"id=(\d+)", line).group(1); return None
    if line.startswith("PHOTO_ROW "):
        asm.rows.append(bytes.fromhex(line.split()[1])); return None
    if line.startswith("PHOTO_END"):
        fn = save_photo("nuc", asm.pid, b"".join(asm.rows)); return "%s[PHOTO] saved %s%s" % (GRN, fn, RST)
    # 사진: 지상국 무선 수신 형식 (v1.1: 압축·이어 보내기는 p3_photo가 처리)
    r = ground_photos.feed(line)
    if r and r[0] != "info":
        status, img, pid = r
        if img is not None and img[:2] == bytes([0xFF, 0xD8]):          # 12/12: JPEG 그대로 저장
            fn = os.path.join(PHOTO_DIR, "ground_photo%s_%s.jpg" % (pid, datetime.datetime.now().strftime("%H%M%S")))
            with open(fn, "wb") as f: f.write(img)
            return "%s[PHOTO] downlink complete id=%s (%s) -> %s%s" % (GRN, pid, status, fn, RST)
        if img is not None:
            fn = save_photo("ground", pid, img)
            return "%s[PHOTO] downlink complete id=%s (%s) -> %s%s" % (GRN, pid, status, fn, RST)
        return "%s[PHOTO] %s id=%s%s" % (DIM, status, pid, RST)
    if "ALERT site=" in line: state["alert"] = line.split("ALERT ", 1)[1]
    if "SAT_MODE " in line: state["mode"] = line.split("SAT_MODE ", 1)[1]
    if "PASS_START" in line: state["pass"] = "IN PASS"
    if "PASS_END" in line: state["pass"] = "-"
    color = RED if "][ERR]" in line else YEL if "][WRN]" in line else CYA if "ALERT" in line or "FIRE" in line else ""
    out = "%s%-6s %s%s" % (color, port, line, RST if color else "")
    code = re.search(r"-> (E-[A-Z0-9-]+)", line)
    if code and code.group(1) in HINTS:
        out += "\n%s        ↳ %s: %s%s" % (YEL, code.group(1), HINTS[code.group(1)], RST)
        if "][ERR]" in line: state["last_err"] = code.group(1)
    return out


def reader(name, ser):
    buf = b""
    while True:
        try:
            data = ser.read(256)
        except Exception as e:
            lines_q.put((name, "[MON][ERR] port closed: %s" % e)); return
        if not data: continue
        buf += data
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            lines_q.put((name, raw.decode("utf-8", "replace").rstrip("\r")))


def printer():
    while True:
        name, line = lines_q.get()
        if not line.strip(): continue
        ts = datetime.datetime.now().strftime("%H:%M:%S.%f")[:-3]
        logf.write("%s %s %s\n" % (ts, name, line)); logf.flush()
        out = handle_line(name, line)
        if line.startswith("[ANG] deg="):                                   # 0.2초마다 오는 각도는 로그에만 (대시보드가 읽음)
            if not show_ang["n"]: continue                                 # 단, 직접 'tst ang'을 치면 다음 한 줄은 보여 줌
            show_ang["n"] -= 1
        if out: print("%s%s%s %s" % (DIM, ts, RST, out), flush=True)


def send_cmd(cmd):
    """'tst run 100', 'COM6 ang' 같은 명령을 보드로 보냄. 결과 한 줄을 돌려줌 (명령 창·검은 창 공용, 12/16)"""
    cmd = cmd.strip()
    if not cmd: return ""
    if cmd == "quit": os._exit(0)
    if cmd == "ports":
        return "  ".join("%s -> %s" % (t, s.port if s else "?") for t, s in tag_port.items()) or "(아직 보드 없음)"
    parts = cmd.split(" ", 1)
    tag = parts[0].upper()
    if len(parts) > 1 and parts[1].strip() == "ang": show_ang["n"] = 1
    if tag in tag_port and tag_port[tag] and len(parts) > 1:
        tag_port[tag].write((parts[1] + "\r\n").encode()); logf.write("SEND %s %s\n" % (tag, parts[1])); logf.flush()
        return "보냄 → %s: %s" % (tag, parts[1])
    if tag in ports and ports[tag] and len(parts) > 1:                        # 'COM6 run 100'처럼 포트 이름으로도
        ports[tag].write((parts[1] + "\r\n").encode()); logf.write("SEND %s %s\n" % (tag, parts[1])); logf.flush()
        return "보냄 → %s: %s" % (tag, parts[1])
    return "알 수 없는 보드 '%s' (아직 그 보드 로그가 안 보였거나 철자 확인: nuc zyb gnd eps tst)" % parts[0]


def stdin_loop():
    for cmd in sys.stdin:
        r = send_cmd(cmd)
        if r: print("%s%s%s" % (DIM, r, RST))


QUICK = [("무대", ["tst run 100", "tst run 150", "tst stop", "tst sun on", "tst sun off", "tst status"]),
         ("산불", ["tst s 0", "tst s 1", "tst s 2", "tst s 3", "tst s 4"]),
         ("확인", ["tst ang", "nuc status", "zyb status", "eps status", "ports"])]


def cmd_window():
    """명령만 치는 작은 창 (로그는 검은 창). 닫으면 모니터도 끝남 (포트 놓아 줌)"""
    import tkinter as tk
    root = tk.Tk(); root.title("P3 명령 입력 (로그는 검은 창)"); root.geometry("620x360"); root.configure(bg="#11223a")
    hist, pos = [], [0]
    out = tk.Text(root, height=10, bg="#06101b", fg="#e6eef8", font=("Consolas", 10), relief="flat")
    def show(msg):
        out.insert("end", time.strftime("%H:%M:%S ") + msg + "\n"); out.see("end")
    def do(c):
        c = c.strip()
        if not c: return
        hist.append(c); pos[0] = len(hist); show(send_cmd(c) or c)
    top = tk.Frame(root, bg="#11223a"); top.pack(fill="x", padx=8, pady=8)
    tk.Label(top, text="명령:", bg="#11223a", fg="#22c3e6", font=("Malgun Gothic", 11, "bold")).pack(side="left")
    ent = tk.Entry(top, font=("Consolas", 13), bg="#06101b", fg="white", insertbackground="white", relief="flat")
    ent.pack(side="left", fill="x", expand=True, padx=6, ipady=4); ent.focus_set()
    def enter(e=None): do(ent.get()); ent.delete(0, "end")
    def up(e):
        if hist and pos[0] > 0: pos[0] -= 1; ent.delete(0, "end"); ent.insert(0, hist[pos[0]])
    def down(e):
        if pos[0] < len(hist) - 1: pos[0] += 1; ent.delete(0, "end"); ent.insert(0, hist[pos[0]])
        else: pos[0] = len(hist); ent.delete(0, "end")
    ent.bind("<Return>", enter); ent.bind("<Up>", up); ent.bind("<Down>", down)
    tk.Button(top, text="보내기", command=enter, bg="#1f6b45", fg="white", relief="flat", font=("Malgun Gothic", 10, "bold")).pack(side="left")
    for name, cmds in QUICK:
        row = tk.Frame(root, bg="#11223a"); row.pack(fill="x", padx=8, pady=2)
        tk.Label(row, text=name, width=5, bg="#11223a", fg="#7f93ad", font=("Malgun Gothic", 9, "bold")).pack(side="left")
        for c in cmds:
            tk.Button(row, text=c.split(" ", 1)[1] if " " in c else c, command=lambda c=c: do(c), bg="#1f3a5c", fg="white",
                      relief="flat", font=("Consolas", 9), padx=6).pack(side="left", padx=2)
    out.pack(fill="both", expand=True, padx=8, pady=(6, 8))
    show("예: tst run 100 / tst stop / tst s 1 / nuc status / COM6 ang   (↑↓ = 이전 명령)")
    root.protocol("WM_DELETE_WINDOW", lambda: os._exit(0))
    root.mainloop()


def gui():
    try:
        import tkinter as tk
    except Exception:
        print("tkinter not available, photos are still saved in", PHOTO_DIR); return
    root = tk.Tk(); root.title("P3 monitor - latest photo / status")
    img_label = tk.Label(root, text="(no photo yet)\nNucleo: 'nuc snap' / ground downlink", width=40, height=12); img_label.pack()
    info = tk.Label(root, justify="left", font=("Consolas", 11)); info.pack(fill="x")
    holder = {}

    def tick():
        try:
            while True:
                fn = photo_q.get_nowait()
                holder["img"] = tk.PhotoImage(file=fn); img_label.configure(image=holder["img"], text="", width=320, height=240)
                root.title("P3 monitor - " + os.path.basename(fn))
        except queue.Empty:
            pass
        info.configure(text="satellite mode : %s\npass           : %s\nlast alert     : %s\nlast error     : %s\nboards seen    : %s" %
                       (state["mode"], state["pass"], state["alert"], state["last_err"], " ".join(sorted(tag_port))))
        root.after(300, tick)
    tick(); root.mainloop()


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    names = args or [p.device for p in serial.tools.list_ports.comports()]
    if not args:                                      # 12/16: 대시보드가 쓰는 지상국 포트와 Nucleo(카메라 튜닝 툴용)는 남겨 둠
        try:
            dash = open(os.path.join(HERE, "dashboard_port.txt"), encoding="utf-8").read().strip()
        except OSError:
            dash = ""
        skip = {dash} | {p.device for p in serial.tools.list_ports.comports() if "STLink" in (p.description or "")}
        skip.discard("")
        if skip: print("  (대시보드·튜닝 툴용으로 건너뜀: %s — 쓰려면 run_monitor.bat COMx 로 직접 지정)" % ", ".join(sorted(skip)))
        names = [n for n in names if n not in skip]
    print("P3 monitor — log file:", logf.name)
    for p in serial.tools.list_ports.comports():
        print("  found %-8s %s" % (p.device, p.description))
    if not names:
        print("%sCOM 포트가 없습니다. USB 케이블/드라이버 확인 (Nucleo: ST-LINK, Zybo: FTDI, Uno: CH340/16U2)%s" % (RED, RST))
    for n in names:
        try:
            s = serial.Serial(n, BAUD, timeout=0.1)
            ports[n] = s
            threading.Thread(target=reader, args=(n, s), daemon=True).start()
            print("  opened", n)
        except Exception as e:
            print("%s  cannot open %s: %s (다른 프로그램이 쓰는 중? Arduino IDE/Vitis 터미널 닫기)%s" % (YEL, n, e, RST))
    threading.Thread(target=printer, daemon=True).start()
    threading.Thread(target=stdin_loop, daemon=True).start()
    if "--nogui" in sys.argv:
        if "--nocmd" not in sys.argv: cmd_window()             # 12/16: 명령은 별도 창에서
        while True: time.sleep(1)
    gui()
    os._exit(0)


if __name__ == "__main__":
    main()
