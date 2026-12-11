"""Text und Bilder fuer das Display aufbereiten."""
import base64
import io
import unicodedata
import zlib

from PIL import Image

# Zeichen, die die Display-Schriften enthalten (siehe tools/make_fonts.py)
_EXTRA = {0x2013, 0x2014, 0x2019, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x20AC}
_MAP = {0x2018: "'", 0x201A: ",", 0x2032: "'", 0x00A0: " ", 0x2010: "-", 0x2011: "-", 0x2012: "-", 0x2212: "-"}


def display_text(s, limit=200):
    """Nur Zeichen behalten, die das Display darstellen kann (Emojis usw. fallen weg)."""
    if not s:
        return ""
    out = []
    for ch in str(s):
        cp = ord(ch)
        if 0x20 <= cp <= 0x7E or 0xA0 <= cp <= 0x17F or cp in _EXTRA:
            out.append(ch)
        elif cp in _MAP:
            out.append(_MAP[cp])
        elif ch in "\n\t":
            out.append(" ")
        else:
            # Akzent-Varianten ausserhalb des Bereichs (z.B. "ș") auf den Grundbuchstaben zurueckfuehren
            base = unicodedata.normalize("NFKD", ch)[:1]
            if base and (0x20 <= ord(base) <= 0x7E):
                out.append(base)
    text = " ".join("".join(out).split())
    return text[:limit]


def rgb565_chunks(img_bytes, size, chunks_hint=None, crop_square=True):
    """Bild -> (id, w, h, [base64-Stuecke]) als RGB565 little-endian, passend zu pclink.cpp."""
    im = Image.open(io.BytesIO(img_bytes)).convert("RGB")
    if crop_square:
        w, h = im.size
        s = min(w, h)
        im = im.crop(((w - s) // 2, (h - s) // 2, (w - s) // 2 + s, (h - s) // 2 + s))
    im = im.resize((size, size), Image.LANCZOS)
    raw = bytearray(size * size * 2)
    i = 0
    for r, g, b in im.getdata():
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        raw[i] = v & 0xFF
        raw[i + 1] = v >> 8
        i += 2
    img_id = zlib.crc32(raw) or 1
    total = len(raw)
    n = chunks_hint or max(1, (total + 2399) // 2400)   # ~3,2 KB base64 pro Zeile
    per = (total + n - 1) // n                           # gleiche Formel wie im Geraet
    parts = [base64.b64encode(bytes(raw[k * per:(k + 1) * per])).decode() for k in range(n)]
    return img_id, size, size, parts
