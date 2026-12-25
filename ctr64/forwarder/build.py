"""Builds ctr64/data/forwarder.bin: the template of a game's HOME Menu title (../src/home_icon.c).

usage: python ctr64/forwarder/build.py        (needs devkitPro and Pillow; only after a change here:
                                               the result is in the repository)
The CIA is a normal one from makerom, not encrypted. Its banner (banner3d.py) is LZ11 "compressed" with
literals only, so that the console can write a game's picture straight into it. forwarder.bin: 9 u32
(magic "C64G", CIA size, offsets in the CIA of the ROM path, the two copies of the icon (SMDH) and the
banner's LZ11 data; the offsets of the two textures in the unpacked banner model; the packed size),
then the CIA, zlib.
"""
import os
import re
import struct
import subprocess
import tempfile
import zlib

from PIL import Image, ImageDraw

import banner3d
import n64

HERE = os.path.dirname(os.path.abspath(__file__))
CTR = os.path.dirname(HERE)
DKP = os.environ.get("DEVKITPRO_WIN", "C:/devkitPro")
TOOLS, GCC = DKP + "/tools/bin/", DKP + "/devkitARM/bin/arm-none-eabi-gcc"
# the icons' window and the N64 tab in its corner: x, y, w, h, corner radius (the tab's: top left only);
# how much of the window's height is the picture, over an orange strip (home_icon.c has these too)
ICON = {48: ((4, 4, 40, 40, 0), (30, 32, 14, 12, 4), 31), 24: ((2, 2, 20, 20, 0), (14, 15, 8, 7, 2), 15)}
STRIP = ((255, 158, 66), (236, 112, 24))  # the strip's colour, top and bottom
MARK = b"CTR64-ROM-PATH:"
ARCH = "-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft".split()


def run(*a):
    subprocess.run([str(x) for x in a], check=True, stdout=subprocess.DEVNULL)


def unlz11(b):
    n, i, o = int.from_bytes(b[1:4], "little"), 4, bytearray()
    assert b[0] == 0x11
    while len(o) < n:
        f = b[i]
        i += 1
        for k in range(8):
            if len(o) >= n:
                break
            if not f & (0x80 >> k):
                o.append(b[i])
                i += 1
                continue
            t = b[i] >> 4
            if t == 0:
                size, d, i = ((b[i] & 15) << 4 | b[i + 1] >> 4) + 0x11, (b[i + 1] & 15) << 8 | b[i + 2], i + 3
            elif t == 1:
                size = ((b[i] & 15) << 12 | b[i + 1] << 4 | b[i + 2] >> 4) + 0x111
                d, i = (b[i + 2] & 15) << 8 | b[i + 3], i + 4
            else:
                size, d, i = t + 1, (b[i] & 15) << 8 | b[i + 1], i + 2
            for _ in range(size):
                o.append(o[-d - 1])
    return bytes(o)


def lettering():
    """"ctr64" with its dark rim, cut out of the logo: all that the orange around it does not reach"""
    im = Image.open(os.path.join(CTR, "..", "tools", "icon", "out", "logo_512.png")).convert("RGB").crop((82, 264, 432, 376))
    a = im.convert("L").point(lambda v: 255 if v > 70 else 0)  # the rim is what is dark
    for at in ((0, 0), (im.width - 1, 0), (0, im.height - 1), (im.width - 1, im.height - 1), (im.width // 2, 0)):
        if a.getpixel(at) == 255:
            ImageDraw.floodfill(a, at, 128)
    im.putalpha(a.point(lambda v: 0 if v == 128 else 255))
    return im.crop(im.getchannel("A").getbbox())


def frame(n):
    """the picture frame around the window, like that of the Virtual Console's icons: two bands, the outer
    one white above and dark below, the inner one the other way round"""
    k = 48 // n
    im = Image.new("RGB", (48, 48), (246, 246, 246))
    px = im.load()
    for y in range(48):
        for x in range(48):
            d = min(x, y, 47 - x, 47 - y)
            if d >= 4:
                continue
            t = min(max((y - 6) / 36, 0), 1)
            outer, inner = 246 - 140 * t, 100 + 95 * t
            if d < 2:
                corner = min(x, 47 - x) + 47 - y  # the lower corners are round
                v = 255 if y < 2 else 100 if y == 47 else outer
                v = {0: 246, 1: 223, 2: 148}.get(corner, v)
            else:
                v = 100 if y < 4 else 196 if y > 43 else inner
            px[x, y] = (int(v),) * 3
    return im if k == 1 else im.resize((n, n), Image.BOX)


def icon_picture(orange, n, art=None):
    """the n x n icon: a frame, the picture (art or ctr64's orange) over an orange strip with ctr64's name,
    the N64 tab"""
    S = 8
    (x, y, w, h, _), (bx, by, bw, bh, br), ph = ICON[n]
    im = frame(n)
    p = Image.new("RGB", (w, ph), (236, 236, 240))
    if art:  # as home_icon.c does it: all of its part of the window, its middle
        k = max(w / art.width, ph / art.height)
        o = art.resize((max(w, round(art.width * k)), max(ph, round(art.height * k))), Image.BOX)
        p.paste(o, (-((o.width - w) // 2), -((o.height - ph) // 2)))
    else:
        o = orange.resize((ph - 2, ph - 2), Image.LANCZOS)
        p.paste(o, ((w - ph) // 2 + 1, 1), o)
    q = Image.new("RGB", (n * S, n * S))
    q.paste(p.resize((w * S, ph * S), 0), (x * S, y * S))
    qd = ImageDraw.Draw(q)
    top, end = (y + ph) * S, (y + h) * S
    for v in range(top, end):  # the strip, shaded like the orange
        t = (v - top) / (end - top)
        qd.line((0, v, n * S, v), fill=tuple(int(a + (b - a) * t) for a, b in zip(*STRIP)))
    if n == 48:
        t = lettering()
        k = min(23 * S / t.width, (h - ph - 1) * S / t.height)
        t = t.resize((round(t.width * k), round(t.height * k)), Image.LANCZOS)
        q.paste(t, (int((x + bx) / 2 * S - t.width / 2), (top + end - t.height) // 2), t)
    # the tab: part of the window, so only the corner towards the picture is round
    qd.rounded_rectangle((bx * S, by * S, (bx + bw + br) * S, (by + bh + br) * S), br * S, fill=(252, 252, 253))
    k = int((bh - (2 if n == 48 else 0)) * S)
    logo = n64.logo64(k)
    q.paste(logo, (int((bx + bw / 2) * S - k / 2), int((by + bh / 2) * S - k / 2)), logo)
    q = q.crop((x * S, y * S, (x + w) * S, (y + h) * S))
    im.paste(q.resize((w, h), Image.LANCZOS if n == 48 else Image.BOX), (x, y))
    return im


def main():
    tmp = tempfile.mkdtemp()
    p = lambda n: os.path.join(tmp, n)
    lib = DKP + "/libctru"
    run(GCC, *ARCH, "-D__3DS__", "-Os", "-Wall", "-ffunction-sections", "-fdata-sections", "-I" + lib + "/include",
        HERE + "/main.c", "-specs=3dsx.specs", "-Wl,--gc-sections", "-L" + lib + "/lib", "-lctru", "-o", p("f.elf"))
    # the pictures are ctr64's orange for a game without box art
    icon = Image.open(CTR + "/cia/orange.png").convert("RGBA")
    b = open(CTR + "/cia/banner.bnr", "rb").read()
    old, snd = struct.unpack("<I", b[8:12])[0], struct.unpack("<I", b[0x84:0x88])[0]
    head, sound = bytearray(b[:old]), b[snd:]
    model, tex, tex2 = banner3d.build(unlz11(b[old:snd]), icon)
    lz = bytearray(b"\x11" + len(model).to_bytes(3, "little"))
    for i in range(0, len(model), 8):
        lz += b"\0" + model[i:i + 8]
    assert unlz11(bytes(lz)) == model
    lz += b"\0" * (-(len(head) + len(lz)) % 16)
    head[0x84:0x88] = struct.pack("<I", len(head) + len(lz))
    open(p("t.bnr"), "wb").write(head + lz + sound)
    icon_picture(icon, 48).save(p("i.png"))
    run(TOOLS + "bannertool", "makesmdh", "-s", "ctr64", "-l", "ctr64", "-p", "ctr64", "-i", p("i.png"), "-o", p("t.smdh"))
    smdh = bytearray(open(p("t.smdh"), "rb").read())
    smdh[0x2040:0x24C0] = banner3d.tiled565(icon_picture(icon, 24))
    open(p("t.smdh"), "wb").write(smdh)
    rsf = open(CTR + "/cia/ctr64.rsf").read()
    rsf = re.sub(r"(UniqueId\s*:).*", r"\1 0xA0000", rsf, count=1)
    rsf = re.sub(r"(Title\s*:).*", r"\1 ctr64game", rsf, count=1)
    rsf = re.sub(r"(ProductCode\s*:).*", r"\1 CTR-P-C64G", rsf, count=1)
    rsf = re.sub(r"(EnableCompress\s*:).*", r"\1 false", rsf, count=1)
    open(p("t.rsf"), "w").write(rsf)
    run(TOOLS + "makerom", "-f", "cia", "-o", p("t.cia"), "-elf", p("f.elf"), "-rsf", p("t.rsf"), "-icon", p("t.smdh"),
        "-banner", p("t.bnr"), "-target", "t", "-exefslogo", "-logo", CTR + "/cia/logo.bcma.lz", "-ver", "0")
    cia = open(p("t.cia"), "rb").read()

    def one(what):
        assert cia.count(what) == 1, (what[:16], cia.count(what))
        return cia.index(what)

    path, smdh = one(MARK), cia.index(b"SMDH")
    smdh2 = cia.index(b"SMDH", smdh + 4)  # the CIA's own copy, for installers
    assert cia.count(b"SMDH") == 2
    lz_at = one(bytes(lz[:4096]))
    up = lambda n: (n + 63) & ~63
    hsz, _, _, cert, tik, tmd = struct.unpack("<IHHIII", cia[:20])
    ncch = up(up(up(up(hsz) + cert) + tik) + tmd)
    assert cia[ncch + 0x100:ncch + 0x104] == b"NCCH" and cia[ncch + 0x18F] & 4, "encrypted"
    tid = 0x0004000000000000 | 0xA0000 << 8
    assert struct.unpack("<Q", cia[ncch + 0x118:ncch + 0x120])[0] == tid
    z = zlib.compress(cia, 9)
    out = struct.pack("<9I", 0x47343643, len(cia), path, smdh, smdh2, lz_at, tex, tex2, len(z)) + z
    open(CTR + "/data/forwarder.bin", "wb").write(out)
    print("forwarder.bin %d bytes; CIA %d: path %x icon %x banner %x textures %x %x (%s)" %
          (len(out), len(cia), path, smdh, lz_at, tex, tex2, tmp))


if __name__ == "__main__":
    main()
