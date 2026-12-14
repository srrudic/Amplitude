#!/usr/bin/env python3
"""Cuts a TrueType font down to what the player needs, as src/outline_data.c.

    tools/genoutline.py DejaVuSansMono-Bold.ttf > src/outline_data.c

Keeps the characters in CHARS that the font has, without the hinting
instructions, kerning and names, which stb_truetype does not use. The result
is still a TrueType file.
"""
import struct
import sys

CHARS = [
    (0x0020, 0x017F), (0x018F, 0x0192), (0x01A0, 0x01B6), (0x01CD, 0x021B),     # Latin
    (0x0259, 0x0259), (0x02BC, 0x02DD),
    (0x0300, 0x036F),   # accents on their own
    (0x0370, 0x04FF),   # Greek, Cyrillic
    (0x1E00, 0x1FFF),   # more accented Latin and Greek
    (0x2000, 0x2195),   # punctuation, currencies, letterlike signs, numbers, arrows
    (0x2200, 0x2265),   # maths
    (0x2500, 0x25FF),   # lines, blocks, shapes
    (0x263A, 0x2642), (0x2660, 0x266F),     # faces, card suits, notes
    (0xFB01, 0xFB02),   # fi, fl
    (0xFFFD, 0xFFFD),   # the placeholder
]


def tables(d):
    """The tables of a TrueType file, by name."""
    n = struct.unpack_from(">H", d, 4)[0]
    out = {}
    for i in range(n):
        tag, _, off, size = struct.unpack_from(">4sLLL", d, 12 + 16 * i)
        out[tag.decode()] = d[off:off + size]
    return out


def read_cmap(t):
    """Character -> glyph number, from the Windows Unicode table."""
    best = {}
    for i in range(struct.unpack_from(">H", t, 2)[0]):
        pid, eid, off = struct.unpack_from(">HHL", t, 4 + 8 * i)
        if (pid, eid) != (3, 1) or struct.unpack_from(">H", t, off)[0] != 4:
            continue
        n = struct.unpack_from(">H", t, off + 6)[0] // 2
        ends = struct.unpack_from(f">{n}H", t, off + 14)
        starts = struct.unpack_from(f">{n}H", t, off + 16 + 2 * n)
        deltas = struct.unpack_from(f">{n}H", t, off + 16 + 4 * n)
        ro = off + 16 + 6 * n
        offs = struct.unpack_from(f">{n}H", t, ro)
        for s, e, dl, o, k in zip(starts, ends, deltas, offs, range(n)):
            for c in range(s, e + 1):
                g = c if not o else struct.unpack_from(">H", t, ro + 2 * k + o + 2 * (c - s))[0]
                g = (g + dl) & 0xFFFF if g or not o else 0
                if g and c != 0xFFFF:
                    best[c] = g
    return best


def components(g):
    """Where the numbers of the glyphs a composite glyph is made of are, and
    where its outline ends (its hinting instructions may follow)."""
    if len(g) < 10 or struct.unpack_from(">h", g)[0] >= 0:
        return [], len(g)
    at, out = 10, []
    while True:
        flags = struct.unpack_from(">H", g, at)[0]
        out.append(at + 2)
        at += 4 + (4 if flags & 1 else 2) + (2 if flags & 8 else 4 if flags & 0x40 else 8 if flags & 0x80 else 0)
        if not flags & 0x20:
            return out, at


def strip_hints(g):
    if len(g) < 10:
        return g
    n = struct.unpack_from(">h", g)[0]
    if n >= 0:
        at = 10 + 2 * n
        size = struct.unpack_from(">H", g, at)[0]
        return g[:at] + b"\0\0" + g[at + 2 + size:]
    parts, end = components(g)
    g = bytearray(g[:end])
    for p in parts:
        struct.pack_into(">H", g, p - 2, struct.unpack_from(">H", g, p - 2)[0] & ~0x100)
    return bytes(g)


def main(ttf):
    t = tables(open(ttf, "rb").read())
    cmap = read_cmap(t["cmap"])
    chars = [c for first, last in CHARS for c in range(first, last + 1) if c in cmap]
    nglyphs = struct.unpack_from(">H", t["maxp"], 4)[0]
    long_loca = struct.unpack_from(">h", t["head"], 50)[0]
    loca = struct.unpack_from(f">{nglyphs + 1}{'L' if long_loca else 'H'}", t["loca"])
    if not long_loca:
        loca = [2 * v for v in loca]
    glyph = lambda g: t["glyf"][loca[g]:loca[g + 1]]
    keep, i = [0] + sorted({cmap[c] for c in chars} - {0}), 0
    while i < len(keep):
        g = glyph(keep[i])
        for p in components(g)[0]:
            n = struct.unpack_from(">H", g, p)[0]
            if n not in keep:
                keep.append(n)
        i += 1
    new = {g: i for i, g in enumerate(keep)}
    nlong = struct.unpack_from(">H", t["hhea"], 34)[0]
    glyf, offsets, hmtx = b"", [0], b""
    for old in keep:
        g = bytearray(strip_hints(glyph(old)))
        for p in components(g)[0]:
            struct.pack_into(">H", g, p, new[struct.unpack_from(">H", g, p)[0]])
        glyf += bytes(g) + b"\0" * (-len(g) % 4)
        offsets.append(len(glyf))
        adv = struct.unpack_from(">H", t["hmtx"], 4 * min(old, nlong - 1))[0]
        lsb = t["hmtx"][4 * old + 2:4 * old + 4] if old < nlong else t["hmtx"][4 * nlong + 2 * (old - nlong):][:2]
        hmtx += struct.pack(">H", adv) + lsb
    # one segment per run of characters with consecutive glyphs
    segs = []
    for c in chars:
        g = new[cmap[c]]
        if segs and c == segs[-1][1] + 1 and g - c == segs[-1][2]:
            segs[-1][1] = c
        else:
            segs.append([c, c, g - c])
    segs.append([0xFFFF, 0xFFFF, 1])
    n, p = len(segs), 1
    while p * 2 <= len(segs):
        p *= 2
    body = struct.pack(">HHHH", 2 * n, 2 * p, p.bit_length() - 1, 2 * (n - p))
    body += b"".join(struct.pack(">H", s[1]) for s in segs) + b"\0\0" + b"".join(struct.pack(">H", s[0]) for s in segs)
    body += b"".join(struct.pack(">H", s[2] & 0xFFFF) for s in segs) + b"\0\0" * n
    cm = struct.pack(">HHHHL", 0, 1, 3, 1, 12) + struct.pack(">HHH", 4, len(body) + 6, 0) + body
    head = bytearray(t["head"]); struct.pack_into(">h", head, 50, 1)
    hhea = bytearray(t["hhea"]); struct.pack_into(">H", hhea, 34, len(keep))
    maxp = bytearray(t["maxp"]); struct.pack_into(">H", maxp, 4, len(keep))
    new_t = {"cmap": cm, "glyf": glyf, "head": bytes(head), "hhea": bytes(hhea), "hmtx": hmtx,
             "loca": struct.pack(f">{len(offsets)}L", *offsets), "maxp": bytes(maxp)}
    at = 12 + 16 * len(new_t)
    directory, data = struct.pack(">LHHHH", 0x10000, len(new_t), 64, 2, 48), b""
    for tag, d in sorted(new_t.items()):
        directory += struct.pack(">4sLLL", tag.encode(), 0, at + len(data), len(d))
        data += d + b"\0" * (-len(d) % 4)
    font = directory + data

    # What gfx.c lays text out with, in the font's units
    ascent, descent = struct.unpack_from(">hh", t["hhea"], 4)
    cap = struct.unpack_from(">h", glyph(cmap[ord("H")]), 8)[0]
    advance = struct.unpack_from(">H", hmtx, 4)[0]
    print(f"/* Generated by tools/genoutline.py from {ttf.split('/')[-1]}: {len(chars)} characters.")
    print(" * For its licence see third_party/fonts/LICENSE.DejaVu. Do not edit. */")
    print('#include "gfx.h"\n')
    print("static const unsigned char data[] = {")
    for i in range(0, len(font), 32):
        print("    " + ",".join(str(b) for b in font[i:i + 32]) + ",")
    print("};")
    print(f"const OutlineFont font_outline = {{ data, {ascent}, {-descent}, {cap}, {advance} }};")


main(*sys.argv[1:])
