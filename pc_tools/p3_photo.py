"""p3_photo.py — 지상국으로 내려온 사진 조각 조립 (v1.1: 압축(RLE)·이어 보내기, 12/12: JPEG)

지상국 로그 형식
  [GND][INF][t=..] PHOTO_INFO id=3 chunks=12 codec=1 bytes=280 [w=160 h=120 q=10]
  PHOTO_CHUNK id=3 idx=0 data=0A1C...
 - codec 0 = 원본 768 B (32x24 RGB332), 1 = RLE (개수, 값) 쌍
 - codec 2 = JPEG 본문만 (160x120). 머리(양자화·Huffman 표)는 Zybo zjpeg.c와 같은 표준 표로 여기서 다시 만듦
 - 이어 보내기: 패스가 끊기면 다음 패스에서 빠진 조각만 오므로, 같은 id의 조각은 버리지 않고 모음
 반환: ("done ...", 데이터, id)  — 데이터는 codec 0/1이면 768 B RGB332, codec 2면 JPEG 파일 바이트
"""
import re

W, H = 32, 24
CODEC_JPEG = 2
RE_INFO = re.compile(r"PHOTO_INFO id=(\d+) chunks=(\d+)(?: codec=(\d+) bytes=(\d+))?(?: w=(\d+) h=(\d+) q=(\d+))?")

# ---- JPEG 머리 (zybo/sw/src/zjpeg.c 와 바이트까지 같아야 함) ----
_ZZ = [0, 1, 5, 6, 14, 15, 27, 28, 2, 4, 7, 13, 16, 26, 29, 42, 3, 8, 12, 17, 25, 30, 41, 43, 9, 11, 18, 24, 31, 40, 44, 53,
       10, 19, 23, 32, 39, 45, 52, 54, 20, 22, 33, 38, 46, 51, 55, 60, 21, 34, 37, 47, 50, 56, 59, 61, 35, 36, 48, 49, 57, 58, 62, 63]
_QL = [16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
       18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99]
_QC = [17, 18, 24, 47] + [99] * 4 + [18, 21, 26, 66] + [99] * 4 + [24, 26, 56] + [99] * 5 + [47, 66] + [99] * 6 + [99] * 32
_DC_L = [0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0]
_DC_C = [0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0]
_DC_V = list(range(12))
_AC_L = [0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d]
_AC_LV = bytes.fromhex(
    "01020300041105122131410613516107227114328191a1082342b1c11552d1f0"
    "2433627282090a161718191a25262728292a3435363738393a434445464748494a"
    "535455565758595a636465666768696a737475767778797a838485868788898a"
    "92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7"
    "c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9fa")
_AC_C = [0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77]
_AC_CV = bytes.fromhex(
    "000102031104052131061241510761711322328108144291a1b1c109233352f0"
    "156272d10a162434e125f11718191a262728292a35363738393a434445464748"
    "494a535455565758595a636465666768696a737475767778797a828384858687"
    "88898a92939495969798999aa2a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3"
    "c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8f9fa")


def jpeg_header(q, w, h):
    q = max(1, min(100, q))
    scale = 5000 // q if q < 50 else 200 - q * 2
    ql = [max(1, min(255, (v * scale + 50) // 100)) for v in _QL]
    qc = [max(1, min(255, (v * scale + 50) // 100)) for v in _QC]
    def zz(t):
        o = [0] * 64
        for i in range(64): o[_ZZ[i]] = t[i]
        return bytes(o)
    def u16(v): return bytes([v >> 8, v & 255])
    out = b"\xff\xd8" + b"\xff\xe0" + u16(16) + b"JFIF\x00" + u16(0x0101) + b"\x00" + u16(1) + u16(1) + b"\x00\x00"
    out += b"\xff\xdb" + u16(2 + 2 * 65) + b"\x00" + zz(ql) + b"\x01" + zz(qc)
    out += b"\xff\xc0" + u16(17) + b"\x08" + u16(h) + u16(w) + b"\x03" + b"\x01\x22\x00" + b"\x02\x11\x01" + b"\x03\x11\x01"
    out += b"\xff\xc4" + u16(2 + 4 * 17 + 12 + 162 + 12 + 162)
    out += b"\x00" + bytes(_DC_L) + bytes(_DC_V) + b"\x10" + bytes(_AC_L) + _AC_LV
    out += b"\x01" + bytes(_DC_C) + bytes(_DC_V) + b"\x11" + bytes(_AC_C) + _AC_CV
    out += b"\xff\xda" + u16(12) + b"\x03\x01\x00\x02\x11\x03\x11\x00\x3f\x00"
    return out


def rle_decode(data):
    out = bytearray()
    for i in range(0, len(data) - 1, 2):
        out += bytes([data[i + 1]]) * data[i]
    return bytes(out[:W * H]).ljust(W * H, b"\x00")


class PhotoAssembler:
    def __init__(self):
        self.info = {}      # id -> (chunks, codec, bytes, w, h, q)
        self.parts = {}     # id -> {idx: bytes}

    def feed(self, line):
        """한 줄을 넣으면 (상태 문자열, 완성된 데이터 또는 None, id) 반환. 사진 줄이 아니면 None"""
        m = RE_INFO.search(line)
        if m:
            pid = m.group(1)
            self.info[pid] = (int(m.group(2)), int(m.group(3) or 0), int(m.group(4) or W * H),
                              int(m.group(5) or W), int(m.group(6) or H), int(m.group(7) or 50))
            self.parts.setdefault(pid, {})
            return ("info", None, pid)
        if line.startswith("PHOTO_CHUNK"):
            g = dict(kv.split("=", 1) for kv in line.split()[1:])
            pid, idx = g["id"], int(g["idx"])
            self.parts.setdefault(pid, {})[idx] = bytes.fromhex(g["data"])
            known = pid in self.info                      # PHOTO_INFO를 못 받았으면 형식을 짐작한 것 (12/16)
            chunks, codec, nbytes, pw, ph, pq = self.info.get(pid, (32, 0, W * H, W, H, 50))
            got = self.parts[pid]
            if len(got) >= chunks and all(i in got for i in range(chunks)):
                raw = b"".join(got[i] for i in range(chunks))[:nbytes]
                del self.parts[pid]
                self.info.pop(pid, None)
                if codec == CODEC_JPEG:
                    return ("done JPEG %dx%d q=%d %d B (+header)" % (pw, ph, pq, nbytes), jpeg_header(pq, pw, ph) + raw, pid)
                img = rle_decode(raw) if codec == 1 else raw[:W * H].ljust(W * H, b"\x00")
                return ("done %s %d B -> 768 B%s" % ("RLE" if codec == 1 else "RAW", nbytes, "" if known else " (info missing)"), img, pid)
            return ("chunk %d/%d" % (len(got), chunks), None, pid)
        return None


def is_jpeg(data):
    return data[:2] == b"\xff\xd8"
