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
        if out: print("%s%s%s %s" % (DIM, ts, RST, out), flush=True)


def stdin_loop():
    print("%s명령: 'nuc status' / 'zyb fault' / 'gnd clear' / 'eps status' / 'tst run 100' / 'COM6 ang' / 'ports' / 'quit'%s" % (DIM, RST))
    for cmd in sys.stdin:
        cmd = cmd.strip()
        if not cmd: continue
        if cmd == "quit": os._exit(0)
        if cmd == "ports":
            for t, s in tag_port.items(): print("  %s -> %s" % (t, s.port if s else "?"))
            print("  state:", state); continue
        parts = cmd.split(" ", 1)
        tag = parts[0].upper()
        if tag in tag_port and tag_port[tag] and len(parts) > 1:
            tag_port[tag].write((parts[1] + "\r\n").encode()); logf.write("SEND %s %s\n" % (tag, parts[1]))
        elif tag in ports and ports[tag] and len(parts) > 1:                  # 'COM6 run 100'처럼 포트 이름으로도
            ports[tag].write((parts[1] + "\r\n").encode()); logf.write("SEND %s %s\n" % (tag, parts[1]))
        else:
            print("%s알 수 없는 보드 '%s' (아직 그 보드 로그가 안 보였거나 철자 확인: nuc zyb gnd eps tst)%s" % (YEL, parts[0], RST))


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
        while True: time.sleep(1)
    gui()
    os._exit(0)


if __name__ == "__main__":
    main()
