"""Team-pack logos: one PNG/JPG per team -> the game's 5 logo files for the team's art id (LOCAL_PATCHES #333).

    python tools/nhl_teampack_logos.py --cache <install>/USRDIR/cache.big --ini <pack>.ini [--logos <dir>] --out <mod>/USRDIR

For every [team] in the pack .ini with an `abbr` and an `art` id, <logos>/<abbr>.png (or .jpg) becomes
    fe/ion/artassets/teamlogos/t<art>.big          big crest (menus, scoreboard)
    fe/ion/artassets/teamlogossmall/s<art>.big     small crest (lists)
    fe/ion/artassets/teamlogoswide/w<art>.big      wide backdrop (team select)
    fe/ion/artassets/teamlogoscalendar/c<art>.big  calendar icon
    fe/ion/artassets/teamlogosdynasty/d<art>.big   franchise screens
under <out>. Each file is a copy of the game's own file for art id 2 (Boston), read from YOUR cache.big,
with its texture swapped: the repository ships no game files. A white background that touches the image
border (JPG crests) is made transparent. The textures are RefPack-compressed so each file stays under the
biggest stock one (bigger files overran the game's logo buffer, #333 tmplay24/30); the calendar icon is
5-bit colour for the same reason. A preview sheet (<out>/logo_preview.png) shows all of them.

Small crest as banner: with a second colour (`color2 = RRGGBB` next to `color` in the team's [team] section) the
small logo (kind s) is drawn like the game's own list logos: a rounded glossy strip in the team's `color`
(slightly mixed towards `color2` at the bottom), a faint rim tinted with `color2`, and the crest scaled up to
the strip's full width so only a horizontal band of it shows (cut off above and below). Gloss and dark ends lie over
the crest too. Optional per team: `banner_focus = 0..1` (which band: 0 top of the crest, 0.5 middle, 1 bottom,
default 0.5) and `banner_zoom` (crest width relative to the strip, default 1.0; larger crops the sides, too).
Without `color2` the small logo stays the plain crest. `--kinds s` (any of t d c s w) builds only those kinds, for example
    python tools/nhl_teampack_logos.py --cache ... --ini <pack>.ini --logos <dir> --out <mod>/USRDIR --existing --kinds s
(with --kinds the jersey previews and logo_preview.png are not written).

A team without an image (or every team, without --logos) gets a placeholder logo (#336): a disc in the
team's `color` (RRGGBB, default light grey) with its `abbr` on it.

Needs numpy and Pillow.
"""
import argparse
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

# folder, file prefix, size of the crest inside the texture (None: the wide backdrop)
KINDS = [("teamlogos", "t", 0.68), ("teamlogosdynasty", "d", 0.72), ("teamlogoscalendar", "c", 0.80),
         ("teamlogossmall", "s", 0.86), ("teamlogoswide", "w", None)]
TEMPLATE_ART = 2


# ---- the game's archives -------------------------------------------------------------------------
def eb_index(path):
    """{inner path: (offset, size)} of an EA 'EB' archive (cache.big)."""
    f = open(path, "rb")
    h = f.read(0x30)
    cnt = struct.unpack(">I", h[4:8])[0]
    tbl = struct.unpack(">I", h[12:16])[0]
    nlen, dlen = h[20], h[21]
    ndir = struct.unpack(">H", h[22:24])[0]
    dirs_at = (tbl + cnt * nlen + 15) & ~15
    f.seek(0)
    meta = f.read(dirs_at + ndir * dlen)
    dirs = [meta[dirs_at + i * dlen:dirs_at + (i + 1) * dlen].split(b"\0")[0].decode("latin-1") for i in range(ndir)]
    idx = {}
    for i in range(cnt):
        raw = meta[tbl + i * nlen:tbl + (i + 1) * nlen]
        di = struct.unpack(">H", raw[:2])[0]
        name = raw[2:].split(b"\0")[0].decode("latin-1")
        e = meta[0x30 + i * 16:0x30 + i * 16 + 16]
        idx[(dirs[di] if di < ndir else "?") + "/" + name] = (struct.unpack(">I", e[:4])[0] * 16, struct.unpack(">I", e[8:12])[0])
    return f, idx


def bigf_entries(b):
    """[(name, offset, size, offset of the entry's header field)] of a BIGF file."""
    cnt = struct.unpack(">I", b[8:12])[0]
    pos, out = 16, []
    for _ in range(cnt):
        off, sz = struct.unpack(">II", b[pos:pos + 8])
        e = b.index(b"\0", pos + 8)
        out.append((b[pos + 8:e].decode(), off, sz, pos))
        pos = e + 1
    return out


def texture_entry(b):
    return [e for e in bigf_entries(b) if e[2] > 1000 and b[e[1]:e[1] + 2] == b"\x10\xfb"][0]


def refpack_decode(src):
    p = 2
    if src[0] & 0x80:
        usize = int.from_bytes(src[p:p + 4], "big"); p += 4
    else:
        usize = int.from_bytes(src[p:p + 3], "big"); p += 3
    out = bytearray()
    while p < len(src):
        b0 = src[p]
        if b0 < 0x80:
            b1 = src[p + 1]; p += 2
            lit = b0 & 3; out += src[p:p + lit]; p += lit
            n = ((b0 >> 2) & 7) + 3; off = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = src[p + 1], src[p + 2]; p += 3
            lit = b1 >> 6; out += src[p:p + lit]; p += lit
            n = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = src[p + 1], src[p + 2], src[p + 3]; p += 4
            lit = b0 & 3; out += src[p:p + lit]; p += lit
            n = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            lit = ((b0 & 0x1F) + 1) * 4; p += 1; out += src[p:p + lit]; p += lit
            continue
        else:
            lit = b0 & 3; p += 1; out += src[p:p + lit]
            break
        for _ in range(n):
            out.append(out[-off])
    return bytes(out[:usize])


def refpack_compress(data):
    """Greedy EA RefPack, the format refpack_decode reads."""
    n = len(data)
    out = bytearray([0x10, 0xFB]) + n.to_bytes(3, "big")
    heads = {}
    i = lit = 0

    def flush_lits(upto):
        nonlocal lit
        while upto - lit >= 4:
            k = min(112, (upto - lit) & ~3)
            out.append(0xE0 + (k - 4) // 4); out.extend(data[lit:lit + k]); lit += k

    while i < n:
        best_len = best_off = 0
        if i + 3 <= n:
            cand = heads.get(data[i:i + 3])
            if cand:
                for p in reversed(cand[-24:]):
                    off = i - p
                    if off > 131072:
                        break
                    ln, m = 3, min(1028, n - i)
                    while ln < m and data[p + ln] == data[i + ln]:
                        ln += 1
                    if ln > best_len or (ln == best_len and off < best_off):
                        best_len, best_off = ln, off
                        if ln == m:
                            break
            if not (best_len >= 3 and (best_off <= 1024 or (best_len >= 4 and best_off <= 16384) or best_len >= 5)):
                best_len = 0
        if best_len:
            flush_lits(i)
            r, o, L = i - lit, best_off - 1, best_len
            if best_off <= 1024 and L <= 10:
                out += bytes([((o >> 3) & 0x60) | ((L - 3) << 2) | r, o & 0xFF])
            elif best_off <= 16384 and 4 <= L <= 67:
                out += bytes([0x80 | (L - 4), (r << 6) | (o >> 8), o & 0xFF])
            else:
                L = min(L, 1028)
                out += bytes([0xC0 | ((o >> 12) & 0x10) | (((L - 5) >> 6) & 0x0C) | r, (o >> 8) & 0xFF, o & 0xFF, (L - 5) & 0xFF])
            out.extend(data[lit:lit + r])
            for j in range(i, min(i + L, n - 2)):
                heads.setdefault(data[j:j + 3], []).append(j)
            i += L
            lit = i
        else:
            if i + 3 <= n:
                heads.setdefault(data[i:i + 3], []).append(i)
            i += 1
    flush_lits(n)
    out.append(0xFC + (n - lit)); out.extend(data[lit:n])
    return bytes(out)


def with_texture(tmpl, tex):
    """The template BIGF with its texture entry replaced (later entries moved, sizes fixed)."""
    es = bigf_entries(tmpl)
    t = texture_entry(tmpl)
    old_end = (t[1] + t[2] + 63) & ~63
    new_end = (t[1] + len(tex) + 63) & ~63
    end = max(e[1] + e[2] for e in es)
    out = bytearray(tmpl[:t[1]]) + tex
    out += b"\0" * (new_end - len(out))
    out += tmpl[old_end:end]
    for name, off, _sz, field in es:
        if (name, off) == (t[0], t[1]):
            out[field + 4:field + 8] = struct.pack(">I", len(tex))
        elif off >= old_end:
            out[field:field + 4] = struct.pack(">I", off - old_end + new_end)
    out[4:8] = struct.pack("<I", len(out))
    return bytes(out)


# ---- images ----------------------------------------------------------------------------------------
def load_logo(path):
    im = Image.open(path).convert("RGBA")
    a = np.array(im)
    if a[..., 3].min() == 255:   # no transparency: clear the near-white area connected to the border
        h, w = a.shape[:2]
        white = a[..., :3].min(axis=2) > 235
        mask = np.zeros((h, w), bool)
        stack = [(y, x) for y in (0, h - 1) for x in range(w)] + [(y, x) for x in (0, w - 1) for y in range(h)]
        while stack:
            y, x = stack.pop()
            if 0 <= y < h and 0 <= x < w and white[y, x] and not mask[y, x]:
                mask[y, x] = True
                stack += [(y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)]
        a[mask, 3] = 0
        im = Image.fromarray(a, "RGBA")
        im.putalpha(im.getchannel("A").filter(ImageFilter.GaussianBlur(0.6)))   # soften the cut edge
    bb = im.getchannel("A").point(lambda v: 255 if v > 8 else 0).getbbox()
    return im.crop(bb) if bb else im


def placeholder_logo(abbr, rgb):
    """A disc in the team colour, a darker ring, the abbreviation in black or white (whichever reads)."""
    S = 512
    r, g, b = rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255
    lum = (r * 299 + g * 587 + b * 114) // 1000
    text = (20, 20, 20, 255) if lum > 140 else (240, 240, 240, 255)
    ring = tuple(int(c * 0.55) for c in (r, g, b)) + (255,)
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((8, 8, S - 8, S - 8), fill=ring)
    d.ellipse((40, 40, S - 40, S - 40), fill=(r, g, b, 255))
    font = None
    for size in range(220, 40, -8):
        for name in ("arialbd.ttf", "DejaVuSans-Bold.ttf", "Arial Bold.ttf"):
            try:
                font = ImageFont.truetype(name, size)
                break
            except OSError:
                font = None
        if font is None:
            font = ImageFont.load_default(size=size)
        x0, y0, x1, y1 = d.textbbox((0, 0), abbr, font=font)
        if x1 - x0 <= S * 0.66 and y1 - y0 <= S * 0.5:
            break
    d.text(((S - (x1 - x0)) / 2 - x0, (S - (y1 - y0)) / 2 - y0), abbr, font=font, fill=text)
    return im


def fit(im, bw, bh):
    s = min(bw / im.width, bh / im.height)
    return im.resize((max(1, round(im.width * s)), max(1, round(im.height * s))), Image.LANCZOS)


def _mix(a, b, t):
    return a * (1 - t) + b * t


def banner(logo, c1, c2, W=128, H=64, focus=0.5, zoom=1.0):
    """The small-list banner (kind s) as the game's own ones, measured from them: a strip x 7..120, y 9..54
    (114 x 46) with corner radius about 6. The crest is NOT shown whole: it is trimmed to its opaque box, scaled
    to the strip width times `zoom` and only a horizontal band of it shows, cut off above and below by the strip
    (`focus` 0 = top of the crest at the top of the strip, 1 = bottom at the bottom, 0.5 = middle). The strip colour
    shows where the crest is transparent. Over strip and crest lies the game's shading: a gloss on the upper half
    (brightest at the seam y 31), slightly darker lower half, both ends fading to dark, a thin rim.
    c1, c2: (r, g, b) primary / secondary colour."""
    SS = 4
    x0, x1, y0, y1, rad, seam = 7, 121, 9, 55, 6.0, 31
    m = Image.new("L", (W * SS, H * SS), 0)
    ImageDraw.Draw(m).rounded_rectangle((x0 * SS, y0 * SS, x1 * SS - 1, y1 * SS - 1), rad * SS, fill=255)
    mask = np.array(m.resize((W, H), Image.LANCZOS), np.float32) / 255.0
    inner = np.array(m.filter(ImageFilter.MinFilter(2 * SS + 1)).resize((W, H), Image.LANCZOS), np.float32) / 255.0
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    c1 = np.array(c1, np.float32)[None, None]
    c2 = np.array(c2, np.float32)[None, None]
    t = np.clip((yy - y0) / (y1 - y0), 0, 1)[..., None]
    col = _mix(c1, c2, 0.15 * t)                       # strip colour, mixes towards the accent at the bottom
    # the crest: trimmed, full strip width x zoom, only a band visible
    box = logo.getchannel("A").point(lambda v: 255 if v > 24 else 0).getbbox()
    if box:
        logo = logo.crop(box)
    cw = max(1, round((x1 - x0) * zoom))
    ch = max(1, round(cw * logo.height / logo.width))
    lg = logo.resize((cw, ch), Image.LANCZOS)
    sh = y1 - y0
    top = y0 + (sh - ch) / 2 if ch <= sh else y0 - focus * (ch - sh)
    layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    _paste_clipped(layer, lg, round((W - cw) / 2), round(top))
    la = np.array(layer, np.float32)
    ca = (la[..., 3:4] / 255.0)
    col = col * (1 - ca) + la[..., :3] * ca
    # shading over everything
    g = np.clip((yy - 12) / (seam - 12 - 1), 0, 1)[..., None]            # gloss: 0 at the top, 1 at the seam
    shade = (1.0 - 0.10 * np.clip((yy - seam) / (y1 - seam), 0, 1))[..., None]
    gl = 0.08 + 0.20 * g
    col = np.where((yy < seam)[..., None], col * (1 - gl) + 255 * gl, col * shade)
    d = np.minimum(xx - x0, x1 - 1 - xx)                                  # both ends fade to dark within ~26 px
    f = (0.28 + 0.72 * np.clip(d / 26.0, 0, 1) ** 1.2)[..., None]
    col = col * f
    rim = np.clip(mask - inner, 0, 1)[..., None]                          # 1 px outer ring
    rimcol = _mix(np.full(3, 255, np.float32), c2[0, 0], 0.3)[None, None]
    col = col * (1 - 0.15 * rim) + rimcol * 0.15 * rim
    out = np.concatenate([col.clip(0, 255), mask[..., None] * 255], -1).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def _paste_clipped(layer, im, x, y):
    """alpha_composite of im at (x, y) where parts may lie outside the layer."""
    cx0, cy0 = max(0, -x), max(0, -y)
    cx1, cy1 = min(im.width, layer.width - x), min(im.height, layer.height - y)
    if cx1 > cx0 and cy1 > cy0:
        layer.alpha_composite(im.crop((cx0, cy0, cx1, cy1)), (x + cx0, y + cy0))


def compose(logo, prefix, frac, W, H, colors=None):
    if prefix == "s" and colors:
        return banner(logo, colors[0], colors[1], W, H, colors[2], colors[3])
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    if frac is None:   # wide: the crest large, faded, right of centre
        big = fit(logo, W * 1.6, H * 1.6)
        big.putalpha(big.getchannel("A").point(lambda v: v * 45 // 100))
        canvas.paste(big, (W // 2 - big.width // 2 + W // 4, H // 2 - big.height // 2), big)
        return canvas
    lg = fit(logo, W * frac, H * frac)
    canvas.alpha_composite(lg, ((W - lg.width) // 2, (H - lg.height) // 2))
    if prefix == "c":   # calendar: 5-bit colour keeps the file under the stock maximum
        a = np.array(canvas); a[..., :3] &= 0xF8; canvas = Image.fromarray(a, "RGBA")
    return canvas


def dds_bytes(tmpl_dds, img):
    """The template DDS header + img as A8R8G8B8 (the stock logos' format)."""
    a = np.array(img).astype(np.uint32)
    a[a[..., 3] == 0, :3] = 0
    px = (a[..., 3] << 24) | (a[..., 0] << 16) | (a[..., 1] << 8) | a[..., 2]
    return tmpl_dds[:128] + px.astype("<u4").tobytes()


def pack_teams(ini):
    teams, cur = [], None
    for raw in open(ini, encoding="utf-8-sig", errors="replace"):
        line = raw.split(";")[0].split("#")[0].strip()
        if line.lower() == "[team]":
            cur = {}
            teams.append(cur)
        elif line.startswith("["):
            cur = None
        elif cur is not None and "=" in line:
            k, v = line.split("=", 1)
            cur[k.strip().lower()] = v.strip()
    def colour(t):
        try:
            return int(t.get("color", t.get("colour", "")), 16) & 0xFFFFFF
        except ValueError:
            return 0xE0E0E0
    # plain = the game dresses the team in plain uniforms: a `color`, or no `source` of its own
    def colour2(t):   # (primary, secondary, focus, zoom) when both colours are given, else None
        try:
            c1, c2 = int(t.get("color", t.get("colour", "")), 16), int(t.get("color2", t.get("colour2", "")), 16)
        except ValueError:
            return None
        def num(k, default):
            try:
                return float(t.get(k, default))
            except ValueError:
                return default
        rgb = tuple((c >> 16 & 255, c >> 8 & 255, c & 255) for c in (c1, c2))
        return rgb + (min(1.0, max(0.0, num("banner_focus", 0.5))), max(0.2, num("banner_zoom", 1.0)))
    return [(t["abbr"], int(t["art"]), colour(t), "color" in t or "colour" in t or "source" not in t, colour2(t))
            for t in teams if "abbr" in t and "art" in t]


# ---- jersey select previews of plain teams (#336) ---------------------------------------------------
PREVIEW_TEMPLATES = ["fe/ion/artassets/jerseys/jersey_0_2_0.big", "fe/ion/artassets/jerseys/jersey_0_2_1.big",
                     "fe/ion/artassets/jerseys/jersey_0_10_0.big", "fe/ion/artassets/jerseys/jersey_0_10_1.big"]


def preview_template(f, idx):
    """(BIGF bytes, DDS bytes, size, jersey mask 0..1): the mannequin is the same in every stock preview,
    so the pixels that differ between teams / home-away are the jersey."""
    imgs, first = [], None
    for k in PREVIEW_TEMPLATES:
        off, sz = idx[k]
        f.seek(off)
        b = f.read(sz)
        e = texture_entry(b)
        d = refpack_decode(b[e[1]:e[1] + e[2]])
        h, w = struct.unpack("<II", d[12:20])
        px = np.frombuffer(d[128:128 + w * h * 4], "<u4").reshape(h, w)
        imgs.append(np.stack([(px >> 16) & 255, (px >> 8) & 255, px & 255, px >> 24], -1).astype(np.int32))
        if first is None:
            first = (b, d, w, h)
    diff = np.zeros(imgs[0].shape[:2], np.int32)
    for i in range(len(imgs)):
        for j in range(i + 1, len(imgs)):
            diff = np.maximum(diff, np.abs(imgs[i] - imgs[j])[..., :3].max(-1))
    m = Image.fromarray((diff > 28).astype(np.uint8) * 255, "L")
    m = m.filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.MinFilter(3))   # close pinholes (same-colour stripes)
    m = m.filter(ImageFilter.GaussianBlur(0.8))
    return first[0], first[1], first[2], first[3], np.array(m, np.float32) / 255.0, imgs[0]


def plain_preview(tmpl, rgb):
    b, d, w, h, mask, base = tmpl
    col = np.array([rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255], np.float32)
    # a soft top-light gradient keeps the cloth from looking cut out (no stock crest or stripes)
    shade = np.repeat((1.05 - 0.2 * np.arange(h, dtype=np.float32) / h)[:, None], w, 1)
    out = base.astype(np.float32).copy()
    k = mask[..., None]
    out[..., :3] = out[..., :3] * (1 - k) + (col * shade[..., None]).clip(0, 255) * k
    out[..., 3] = np.maximum(out[..., 3], mask * 255)
    return Image.fromarray(out.clip(0, 255).astype(np.uint8), "RGBA")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--cache", required=True, help="the game's USRDIR/cache.big (your install)")
    ap.add_argument("--ini", required=True, help="the team pack .ini (abbr + art of each team)")
    ap.add_argument("--logos", default=None, help="folder with <abbr>.png / .jpg (teams without one get a placeholder)")
    ap.add_argument("--out", required=True, help="the mod's USRDIR folder")
    ap.add_argument("--kinds", default="tdcsw", help="build only these kinds (letters of t d c s w); default all")
    ap.add_argument("--existing", action="store_true",
                    help="[NHL-LC] also take art ids of the game's own teams (0..421): new logos for an existing team")
    a = ap.parse_args()
    f, idx = eb_index(a.cache)
    tmpls = []
    kinds = [k for k in KINDS if k[1] in a.kinds]
    full = len(kinds) == len(KINDS)
    for folder, p, frac in kinds:
        off, sz = idx[f"fe/ion/artassets/{folder}/{p}{TEMPLATE_ART}.big"]
        f.seek(off)
        b = f.read(sz)
        e = texture_entry(b)
        d = refpack_decode(b[e[1]:e[1] + e[2]])
        h, w = struct.unpack("<II", d[12:20])
        tmpls.append((folder, p, frac, b, d, w, h))
    sheet, missing = [], []
    ptmpl = None
    for abbr, art, rgb, plain, cols in pack_teams(a.ini):
        src = a.logos and next((os.path.join(a.logos, abbr + x) for x in (".png", ".jpg", ".jpeg")
                                if os.path.exists(os.path.join(a.logos, abbr + x))), None)
        if not (422 <= art <= 511 or (a.existing and 0 <= art < 422)):
            sys.exit(f"{abbr}: art {art} is outside 422..511 (ids from 512 up overrun a game table)")
        if src:
            logo = load_logo(src)
        else:
            missing.append(abbr)
            logo = placeholder_logo(abbr, rgb)
        row = []
        for folder, p, frac, b, d, w, h in tmpls:
            img = compose(logo, p, frac, w, h, cols)
            dds = dds_bytes(d, img)
            out = with_texture(b, refpack_compress(dds))
            e = texture_entry(out)
            assert refpack_decode(out[e[1]:e[1] + e[2]]) == dds   # round trip
            od = os.path.join(a.out, "fe", "ion", "artassets", folder)
            os.makedirs(od, exist_ok=True)
            open(os.path.join(od, f"{p}{art}.big"), "wb").write(out)
            row.append(img)
        njp = 0
        if plain and full:   # jersey select: jersey_<0 NHL / 1 other>_<art>_<variant>.big, the plain colour
            if ptmpl is None:
                ptmpl = preview_template(f, idx)
            img = plain_preview(ptmpl, rgb)
            dds = dds_bytes(ptmpl[1], img)
            out = with_texture(ptmpl[0], refpack_compress(dds))
            od = os.path.join(a.out, "fe", "ion", "artassets", "jerseys")
            os.makedirs(od, exist_ok=True)
            for lg in (0, 1):
                for v in range(5):
                    open(os.path.join(od, f"jersey_{lg}_{art}_{v}.big"), "wb").write(out)
                    njp += 1
            row.append(img)
        sheet.append(row)
        print(f"{abbr:6} art {art}: {len(kinds)} files{'' if src else ' (placeholder)'}{f', {njp} jersey previews' if njp else ''}")
    if missing:
        print("placeholder logos (no image) for:", ", ".join(missing))
    if sheet and full:
        cw = max(sum(im.width // 2 for im in row) + 5 * len(row) for row in sheet)
        ch = max(im.height // 2 for row in sheet for im in row) + 5
        S = Image.new("RGBA", (cw, ch * len(sheet)), (90, 90, 90, 255))
        for r, row in enumerate(sheet):
            x = 0
            for im in row:
                S.alpha_composite(im.resize((im.width // 2, im.height // 2)), (x, r * ch))
                x += im.width // 2 + 5
        S.save(os.path.join(a.out, "logo_preview.png"))


if __name__ == "__main__":
    main()
