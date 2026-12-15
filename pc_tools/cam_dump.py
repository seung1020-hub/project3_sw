#!/usr/bin/env python3
"""
cam_dump.py — 학습용 원본 사진(160x120) 모으기 (v1.3, 12/15)

 Nucleo USB(ST-LINK COM)에 'dump' 명령을 보내 지금 프레임 160x120 RGB565를 받아 PNG로 저장합니다.
 상황 이름(label)별 폴더에 쌓이므로 그대로 학습·평가 데이터로 씁니다.
 (32x24 판정 결과·CSV는 cam_tuner.py, 이 도구는 원본 해상도 사진)

 사용:  python cam_dump.py COM5 fire_A          → Enter 칠 때마다 1장, q + Enter 로 끝
        python cam_dump.py COM5 no_fire 20 1.0  → 1초 간격으로 20장 자동
 저장:  pc_tools/dataset/<label>/<label>_<시각>_<번호>.png
 필요:  pip install pyserial pillow
 주의:  Nucleo JP5 = U5V(USB 전원), cam_tuner·모니터가 같은 포트를 열고 있으면 먼저 닫기.
        한 장에 약 2초 (160x120x2 B를 hex로 USB 출력).
"""
import os, re, sys, time, datetime

try:
    import serial
    from PIL import Image
except ImportError:
    print("필요: python -m pip install pyserial pillow"); sys.exit(1)

HERE = os.path.dirname(os.path.abspath(__file__))
RE_BEGIN = re.compile(r"FULL_DUMP_BEGIN w=(\d+) h=(\d+)")


def rgb565_rows_to_image(w, h, rows):
    """rows: hex 문자열 리스트 (한 줄 = w*2 바이트, 픽셀마다 [상위, 하위])"""
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y, hx in enumerate(rows[:h]):
        b = bytes.fromhex(hx)
        for x in range(min(w, len(b) // 2)):
            p = (b[2 * x] << 8) | b[2 * x + 1]
            r, g, bl = (p >> 11) & 31, (p >> 5) & 63, p & 31
            px[x, y] = (r * 255 // 31, g * 255 // 63, bl * 255 // 31)
    return im


def grab(s, timeout=8.0):
    """'dump'을 보내고 한 장 받기. 실패하면 None"""
    s.reset_input_buffer()
    s.write(b"dump\n")
    t0, w, h, rows, buf = time.time(), 0, 0, [], b""
    while time.time() - t0 < timeout:
        buf += s.read(4096)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            t = line.decode("ascii", "replace").strip()
            m = RE_BEGIN.search(t)
            if m: w, h, rows = int(m.group(1)), int(m.group(2)), []
            elif t.startswith("FULLROW ") and w: rows.append(t[8:])
            elif "FULL_DUMP_END" in t and w:
                return rgb565_rows_to_image(w, h, rows) if len(rows) >= h else None
    return None


def main():
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(1)
    port, label = sys.argv[1], sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 0
    gap = float(sys.argv[4]) if len(sys.argv) > 4 else 1.0
    out = os.path.join(HERE, "dataset", label); os.makedirs(out, exist_ok=True)
    s = serial.Serial(port, 115200, timeout=0.2)
    time.sleep(0.5)
    n = 0
    while True:
        if count:
            if n >= count: break
            time.sleep(gap)
        elif input("[%s] Enter = 한 장, q = 끝: " % label).strip().lower() == "q":
            break
        im = grab(s)
        if im is None:
            print("  실패: FULL_DUMP가 안 옴 (카메라 OK? 'cam qqvga'? 다른 프로그램이 포트 사용?)"); continue
        n += 1
        name = os.path.join(out, "%s_%s_%03d.png" % (label, datetime.datetime.now().strftime("%m%d_%H%M%S"), n))
        im.save(name); print("  저장", name)
    s.close()
    print("%d장 저장 → %s" % (n, out))


if __name__ == "__main__":
    main()
