"""Erzeugt die LVGL-9-Schriften fuer SportDesk (src/fonts/*.c) aus den TTF/WOFF-Dateien in tools/fonts.

Ersatz fuer lv_font_conv: rendert jede Glyphe mit Pillow/FreeType als 4-bpp-Bitmap und schreibt das
Format lv_font_fmt_txt (unkomprimiert, ohne Kerning).

Aufruf:  python tools/make_fonts.py
"""
import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FDIR = os.path.join(HERE, "fonts")
OUT = os.path.join(os.path.dirname(HERE), "src", "fonts")

MED = os.path.join(FDIR, "Montserrat-Medium.ttf")
BOLD = os.path.join(FDIR, "Montserrat-Bold.ttf")
FA = os.path.join(FDIR, "FontAwesome5.woff")

# ASCII + Latin-1 + Latin Extended-A (Umlaute, Akzente: "Atlético", "Bartłomiej") + Typografie
TEXT = list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) + [
    0x2013, 0x2014, 0x2019, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x20AC]
# Icons (include/icons.h) + verwendete LV_SYMBOL_* (WIFI, SETTINGS, OK, LEFT, RIGHT, ...)
ICONS = [0xF1EB, 0xF013, 0xF021, 0xF00C, 0xF00D, 0xF053, 0xF054, 0xF015, 0xF0F3, 0xF091, 0xF11E,
         0xF1E3, 0xF21C, 0xF017, 0xF073, 0xF08D, 0xF005, 0xF1EA, 0xF186, 0xF185, 0xF03A, 0xF04B,
         0xF071, 0xF05A, 0xF067, 0xF068, 0xF1F8, 0xF093, 0xF011,
         # PC/Musik/Discord/Claude
         0xF04C, 0xF048, 0xF051, 0xF001, 0xF108, 0xF544, 0xF392, 0xF2DB, 0xF538, 0xF0A0, 0xF6FF,
         0xF0AC, 0xF2D0, 0xF004, 0xF075, 0xF062, 0xF063, 0xF2C9, 0xF254, 0xF007,
         # Shortcuts (Auswahl in der Shortcut-App, tools/pclink/shortcuts.py ICONS)
         0xF11C, 0xF028, 0xF027, 0xF6A9, 0xF130, 0xF131, 0xF023, 0xF120, 0xF0E7, 0xF07B, 0xF121, 0xF11B,
         0xF030, 0xF135, 0xF0E0, 0xF03E, 0xF03D, 0xF025, 0xF065, 0xF1BC, 0xF268, 0xF1B6, 0xF1EC, 0xF0AE,
         0xF002, 0xF0C5, 0xF0EA, 0xF044, 0xF2F5, 0xF269, 0xF282, 0xF17A, 0xF179, 0xF1E8, 0xF167, 0xF198,
         0xF09B, 0xF013]
DIGITS = [ord(c) for c in " 0123456789:+-./"]

# Name, Schrift, Groesse (px), Zeichen, Icons
FONTS = [
    ("font_14", MED, 14, TEXT, ICONS),
    ("font_18", MED, 18, TEXT, ICONS),
    ("font_24", BOLD, 24, TEXT, ICONS),
    ("font_num_34", BOLD, 34, DIGITS, []),
    ("font_clock_96", BOLD, 96, [ord(c) for c in " 0123456789:"], []),
]


def render(font, cp):
    """-> (adv_w in 1/16 px, box_w, box_h, ofs_x, ofs_y, 4-bpp-Werte zeilenweise)"""
    ch = chr(cp)
    adv = font.getlength(ch)
    x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
    w, h = x1 - x0, y1 - y0
    if w <= 0 or h <= 0:
        return round(adv * 16), 0, 0, 0, 0, []
    img = Image.new("L", (w + 4, h + 4), 0)
    ImageDraw.Draw(img).text((2 - x0, 2 - y0), ch, font=font, fill=255, anchor="ls")
    bb = img.getbbox()
    if not bb:
        return round(adv * 16), 0, 0, 0, 0, []
    img = img.crop(bb)
    bw, bh = img.size
    ofs_x = bb[0] - 2 + x0
    bottom = bb[3] - 2 + y0          # Unterkante relativ zur Grundlinie (y nach unten)
    px = [(v + 8) // 17 for v in (img.get_flattened_data() if hasattr(img, 'get_flattened_data') else img.getdata())]   # 0..255 -> 0..15
    return round(adv * 16), bw, bh, ofs_x, -bottom, px


def pack4(px):
    out = bytearray()
    for i in range(0, len(px), 2):
        hi = px[i]
        lo = px[i + 1] if i + 1 < len(px) else 0
        out.append((hi << 4) | lo)
    return out


def make(name, path, size, chars, icons):
    main = ImageFont.truetype(path, size)
    fa = ImageFont.truetype(FA, size) if icons else None
    cps = sorted(set(chars) | set(icons))

    bitmap = bytearray()
    glyphs = []   # (bitmap_index, adv, w, h, ox, oy)
    for cp in cps:
        f = fa if cp in icons else main
        adv, w, h, ox, oy, px = render(f, cp)
        glyphs.append((len(bitmap), adv, w, h, ox, oy))
        bitmap += pack4(px)

    # Zeilenhoehe wie lv_font_conv aus den tatsaechlichen Glyphen-Ausmassen
    # (nur ASCII + Icons: Akzente auf Grossbuchstaben duerfen 1-2 px ueberstehen, sonst werden alle Zeilen hoeher)
    base = [g for cp, g in zip(cps, glyphs) if g[3] and (cp < 0x7F or cp in icons)]
    asc = max(oy + h for _, _, w, h, ox, oy in base)
    desc = max(0, max(-oy for _, _, w, h, ox, oy in base))
    cap = -main.getbbox("H", anchor="ls")[1]
    xh = -main.getbbox("x", anchor="ls")[1]

    # Zeichentabellen: zusammenhaengende Bereiche als FORMAT0_TINY, Rest einzeln als SPARSE_TINY
    ranges, cur = [], [cps[0]]
    for cp in cps[1:]:
        if cp == cur[-1] + 1:
            cur.append(cp)
        else:
            ranges.append(cur)
            cur = [cp]
    ranges.append(cur)
    sparse = [cp for r in ranges if len(r) < 8 for cp in r]
    # SPARSE braucht aufsteigende glyph_ids ab glyph_id_start: deshalb Glyphen in Tabellen-Reihenfolge ordnen
    order = [cp for r in ranges if len(r) >= 8 for cp in r] + sparse
    idx = {cp: i for i, cp in enumerate(cps)}
    glyphs = [glyphs[idx[cp]] for cp in order]
    cmaps, gid = [], 1
    for r in ranges:
        if len(r) >= 8:
            cmaps.append(("range", r[0], len(r), gid))
            gid += len(r)
    if sparse:
        cmaps.append(("sparse", sparse[0], sparse[-1] - sparse[0] + 1, gid, sparse))

    L = []
    L.append(f"// {name}: {os.path.basename(path)} {size}px, 4 bpp, {len(cps)} Zeichen – erzeugt mit tools/make_fonts.py\n")
    L.append('#include "lvgl.h"\n\n')
    L.append("static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {\n")
    for i in range(0, len(bitmap), 24):
        L.append("    " + ", ".join(f"0x{b:02x}" for b in bitmap[i:i + 24]) + ",\n")
    if not bitmap:
        L.append("    0x00,\n")
    L.append("};\n\n")
    L.append("static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {\n")
    L.append("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},\n")
    for bi, adv, w, h, ox, oy in glyphs:
        L.append(f"    {{.bitmap_index = {bi}, .adv_w = {adv}, .box_w = {w}, .box_h = {h}, .ofs_x = {ox}, .ofs_y = {oy}}},\n")
    L.append("};\n\n")
    if sparse:
        L.append("static const uint16_t unicode_list[] = {\n    ")
        L.append(", ".join(f"0x{cp - sparse[0]:x}" for cp in sparse))
        L.append("\n};\n\n")
    L.append("static const lv_font_fmt_txt_cmap_t cmaps[] = {\n")
    for c in cmaps:
        if c[0] == "range":
            L.append(f"    {{.range_start = {c[1]}, .range_length = {c[2]}, .glyph_id_start = {c[3]}, "
                     ".unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, "
                     ".type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY},\n")
        else:
            L.append(f"    {{.range_start = {c[1]}, .range_length = {c[2]}, .glyph_id_start = {c[3]}, "
                     f".unicode_list = unicode_list, .glyph_id_ofs_list = NULL, .list_length = {len(c[4])}, "
                     ".type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY},\n")
    L.append("};\n\n")
    L.append("static const lv_font_fmt_txt_dsc_t font_dsc = {\n")
    L.append("    .glyph_bitmap = glyph_bitmap,\n    .glyph_dsc = glyph_dsc,\n    .cmaps = cmaps,\n")
    L.append(f"    .kern_dsc = NULL,\n    .kern_scale = 0,\n    .cmap_num = {len(cmaps)},\n")
    L.append("    .bpp = 4,\n    .kern_classes = 0,\n    .bitmap_format = 0,\n};\n\n")
    L.append(f"const lv_font_t {name} = {{\n")
    L.append("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,\n")
    L.append("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,\n")
    L.append(f"    .line_height = {asc + desc},\n    .base_line = {desc},\n")
    L.append("#if LV_VERSION_CHECK(9, 6, 0) || LVGL_VERSION_MAJOR >= 10\n")
    L.append(f"    .cap_height = {cap},\n    .x_height = {xh},\n#endif\n")
    L.append("    .subpx = LV_FONT_SUBPX_NONE,\n")
    L.append(f"    .underline_position = {-max(1, size // 12)},\n    .underline_thickness = {max(1, size // 14)},\n")
    L.append("#if LV_VERSION_CHECK(9, 3, 0)\n    .static_bitmap = 1,\n#endif\n")
    L.append("    .dsc = &font_dsc,\n    .fallback = NULL,\n    .user_data = NULL,\n};\n")

    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, name + ".c"), "w", encoding="utf-8") as fh:
        fh.write("".join(L))
    print(f"{name}: {len(cps)} Zeichen, {len(bitmap) // 1024} KB Bitmaps, Zeilenhoehe {asc + desc}")


if __name__ == "__main__":
    for args in FONTS:
        make(*args)
