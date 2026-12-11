"""p3_photo.py — 지상국으로 내려온 사진 조각 조립 (v1.1: 압축(RLE)·이어 보내기 지원)

지상국 로그 형식
  [GND][INF][t=..] PHOTO_INFO id=3 chunks=12 codec=1 bytes=280
  PHOTO_CHUNK id=3 idx=0 data=0A1C...
 - codec 0 = 원본 768 B (32x24 RGB332), 1 = RLE (개수, 값) 쌍
 - 이어 보내기: 패스가 끊기면 다음 패스에서 중간 조각부터 오므로, 같은 id의 조각은 버리지 않고 모음
"""
import re

W, H = 32, 24
RE_INFO = re.compile(r"PHOTO_INFO id=(\d+) chunks=(\d+)(?: codec=(\d+) bytes=(\d+))?")


def rle_decode(data):
    out = bytearray()
    for i in range(0, len(data) - 1, 2):
        out += bytes([data[i + 1]]) * data[i]
    return bytes(out[:W * H]).ljust(W * H, b"\x00")


class PhotoAssembler:
    def __init__(self):
        self.info = {}      # id -> (chunks, codec, bytes)
        self.parts = {}     # id -> {idx: bytes}

    def feed(self, line):
        """한 줄을 넣으면 (상태 문자열, 완성된 768 B 또는 None, id) 반환. 사진 줄이 아니면 None"""
        m = RE_INFO.search(line)
        if m:
            pid = m.group(1)
            self.info[pid] = (int(m.group(2)), int(m.group(3) or 0), int(m.group(4) or W * H))
            self.parts.setdefault(pid, {})
            return ("info", None, pid)
        if line.startswith("PHOTO_CHUNK"):
            g = dict(kv.split("=", 1) for kv in line.split()[1:])
            pid, idx = g["id"], int(g["idx"])
            self.parts.setdefault(pid, {})[idx] = bytes.fromhex(g["data"])
            chunks, codec, nbytes = self.info.get(pid, (32, 0, W * H))
            got = self.parts[pid]
            if len(got) >= chunks and all(i in got for i in range(chunks)):
                raw = b"".join(got[i] for i in range(chunks))[:nbytes]
                img = rle_decode(raw) if codec == 1 else raw[:W * H].ljust(W * H, b"\x00")
                del self.parts[pid]
                self.info.pop(pid, None)
                return ("done %s %d B -> 768 B" % ("RLE" if codec == 1 else "RAW", nbytes), img, pid)
            return ("chunk %d/%d" % (len(got), chunks), None, pid)
        return None
