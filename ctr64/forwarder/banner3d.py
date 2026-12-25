"""The banner of a game's HOME Menu title: a console with the game's cartridge, a TV that shows its box
art, and a plate with its name. Used by build.py; run alone it draws a preview:

usage: python ctr64/forwarder/banner3d.py <out.png> [box art] [name] [yaw in degrees]

The model file (CGFX) is ctr64's own banner (../cia/banner.bnr, the orange) with other shapes and
textures in it: two of its meshes are used, the others are empty.
  peel mesh, "sway" bone:  console and TV, texture 256x256 RGB565 (SCREEN and LABEL: box art)
  leaf mesh, root bone:    the plate, texture 256x64 RGB565 (NAME: the text)
Units: 1 = about 9.85 pixels on the top screen, x right, y up, z to the viewer.
"""
import math
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import n64

HERE = os.path.dirname(os.path.abspath(__file__))
CTR = os.path.dirname(HERE)
SCREEN = (0, 0, 160, 120)  # x, y, w, h in the 256x256 texture (home_icon.c has these too)
TOP = (0, 128) + n64.TOP_SIZE  # the console's own pictures
FACE = (128, 128) + n64.FACE_SIZE
CART = (128, 182) + n64.CART_SIZE
LABEL = (CART[0] + n64.LABEL_IN_CART[0], CART[1] + n64.LABEL_IN_CART[1]) + n64.LABEL_IN_CART[2:]
PLATE = (0, 0, 220, 52)  # in the 256x64 texture
NAME = (64, 4, 150, 44)
SPOT_RIM, SPOT_FACE = (238, 12), (238, 36)  # middles of plain spots beside the plate
ORANGE = (252, 146, 52)
SHADES = 32
SHELL, DARK, SPARE, CARTS, SPARE2, PORT, BEZEL, LAMP = range(8)
COLOURS = [n64.SHELL, (58, 60, 67), (24, 25, 28), (168, 170, 176), (126, 128, 136), (34, 35, 40), (74, 77, 84), (240, 60, 40)]
RAMP = (164, 56, 92)  # the shade ramps: x, y, width; 8 rows of 8 pixels


def norm(v):
    v = np.asarray(v, float)
    return v / (np.linalg.norm(v) or 1)


KEY = norm((-0.45, 0.8, 0.65))
BACK = np.array((-1, 1, -1))  # the same light once more from behind: the banner can be spun around
LIFT = 2.1  # everything is this much higher than drawn: the HOME Menu cuts off what is below row 217


def shade(n):
    """light on a surface: 0..1"""
    n = norm(n)
    return min(1.0, 0.30 + 0.62 * max(0.0, float(n @ KEY), float(n @ (KEY * BACK))) + 0.16 * abs(n[2]) + 0.05 * n[1])


class Mesh:
    def __init__(self):
        self.v, self.n, self.t, self.i = [], [], [], []

    def add(self, p, n, uv):
        self.v.append(tuple(map(float, p)))
        self.n.append(tuple(norm(n)))
        self.t.append(uv)
        return len(self.v) - 1

    def ramp(self, colour, s):
        s = min(max(s, 0), 1)
        return ((RAMP[0] + 1 + s * (RAMP[2] - 2)) / 256, 1 - (RAMP[1] + colour * 8 + 4) / 256)

    def tri(self, a, b, c):
        self.i += [a, b, c]

    def poly(self, pts, n, colour, dim=1.0):
        """a flat convex face, counterclockwise seen from outside"""
        k = [self.add(p, n, self.ramp(colour, shade(n) * dim)) for p in pts]
        for j in range(1, len(k) - 1):
            self.tri(k[0], k[j], k[j + 1])

    def picture(self, p, n, box, size):
        """p: top left, bottom left, bottom right, top right"""
        x, y, w, h = box
        u = [(x + .5, y + .5), (x + .5, y + h - .5), (x + w - .5, y + h - .5), (x + w - .5, y + .5)]
        k = [self.add(q, n, (a / size[0], 1 - b / size[1])) for q, (a, b) in zip(p, u)]
        self.tri(k[0], k[1], k[2])
        self.tri(k[0], k[2], k[3])

    def tube(self, rings, colour, dim=1.0):
        """rings of the same number of (point, normal), counterclockwise seen from the end they grow to"""
        ids = [[self.add(p, n, self.ramp(colour, shade(n) * dim)) for p, n in r] for r in rings]
        m = len(ids[0])
        for a, b in zip(ids, ids[1:]):
            for j in range(m):
                q = (j + 1) % m
                self.tri(a[j], a[q], b[q])
                self.tri(a[j], b[q], b[j])


def outline(w, h, r, seg=5):
    """a rounded rectangle around 0,0: (x, y, normal x, normal y), counterclockwise"""
    out = []
    for cx, cy, a0 in ((w / 2 - r, h / 2 - r, 0), (-w / 2 + r, h / 2 - r, 90), (-w / 2 + r, -h / 2 + r, 180), (w / 2 - r, -h / 2 + r, 270)):
        for k in range(seg + 1):
            a = math.radians(a0 + 90 * k / seg)
            out.append((cx + r * math.cos(a), cy + r * math.sin(a), math.cos(a), math.sin(a)))
    return out


def solid(m, place, w, h, r, depth, bevel, colour, shrink=0.0, seg=5, cap=True, dim=1.0):
    """a rounded box that grows from 0 to depth along its third axis, with a round edge at the end;
    place: (x, y, z) -> point, and with w=0 -> direction. shrink: narrower at the end by this much"""
    rings = []
    steps = [(0, 0, 0.0), (depth - bevel, 0, 0.0)] + [
        (depth - bevel + bevel * math.sin(a), bevel * (1 - math.cos(a)), math.sin(a)) for a in (math.pi / 6, math.pi / 3, math.pi / 2)]
    for z, inset, nz in steps:
        inset += shrink * z / depth
        o = outline(w - 2 * inset, h - 2 * inset, max(r - inset, 0.02), seg)
        rings.append([(place(x, y, z, 1), place(nx * (1 - nz), ny * (1 - nz), nz + 1e-3, 0)) for x, y, nx, ny in o])
    m.tube(rings, colour, dim)
    if cap:
        m.poly([p for p, _ in rings[-1]], place(0, 0, 1, 0), colour, dim)


def at(pos, axis="z", yaw=0.0, pitch=0.0):
    """a placement: third axis z (to the viewer) or y (up), turned by yaw around y, then tipped forward"""
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))

    def f(x, y, z, w):
        if axis == "y":
            x, y, z = x, z, -y
        x, z = c * x + s * z, -s * x + c * z
        y, z = cp * y - sp * z, sp * y + cp * z
        return (x + pos[0] * w, y + pos[1] * w, z + pos[2] * w)
    return f


def scene():
    m = Mesh()
    # ---- the TV: a deep box, a bezel, the picture
    yaw, c, TIP = -18, (5.5, 2.0, -1.4), 9
    solid(m, at(c, yaw=yaw + 180, pitch=TIP), 9.6, 8.8, 1.1, 5.0, 1.6, DARK, shrink=0.9)  # the back
    solid(m, at(c, yaw=yaw, pitch=TIP), 10.4, 9.4, 1.2, 2.0, 0.45, DARK, cap=False)
    f = at(c, yaw=yaw, pitch=TIP)
    m.poly([f(x, y, 0, 1) for x, y, _, _ in outline(10.4, 9.4, 1.2)][::-1], f(0, 0, -1, 0), DARK, 0.8)  # behind the frame
    o, b = outline(9.5, 8.5, 0.75), outline(8.5, 6.7, 0.35)
    up = 0.35  # the picture sits a little high: room for the lamp below
    ring = [[(f(x, y, 2.0, 1), f(0, 0, 1, 0)) for x, y, _, _ in o], [(f(x, y + up, 2.0, 1), f(0, 0, 1, 0)) for x, y, _, _ in b]]
    m.tube(ring, BEZEL)
    m.tube([[(f(x, y + up, 2.0, 1), f(-nx, -ny, 0.3, 0)) for x, y, nx, ny in b],
            [(f(x * .97, y * .97 + up, 1.7, 1), f(-nx, -ny, 0.3, 0)) for x, y, nx, ny in b]], DARK, 0.7)
    x, y = 8.5 / 2 * .97, 6.7 / 2 * .97
    m.picture([f(-x, y + up, 1.7, 1), f(-x, -y + up, 1.7, 1), f(x, -y + up, 1.7, 1), f(x, y + up, 1.7, 1)], f(0, 0, 1, 0), SCREEN, (256, 256))
    solid(m, lambda x, y, z, w: f(x + 3.6 * w, y - 3.65 * w, z + 2.0 * w, w), 0.5, 0.3, 0.1, 0.12, 0.05, LAMP, seg=2)
    solid(m, lambda x, y, z, w: f(x, z - 5.5 * w, -y - 1.0 * w, w), 6.0, 3.6, 0.5, 1.0, 0.1, DARK, dim=0.8)  # its foot
    back = at(c, yaw=yaw + 180, pitch=TIP)
    for k in range(6):  # air slits and the plate with the connectors
        solid(m, lambda x, y, z, w, k=k: back(x, y + (2.6 - k * .55) * w, z + 4.97 * w, w), 4.6, 0.26, 0.1, 0.06, 0.02, SPARE, seg=1)
    solid(m, lambda x, y, z, w: back(x, y - 1.9 * w, z + 4.95 * w, w), 4.2, 1.7, 0.2, 0.12, 0.05, BEZEL, seg=2)
    for x0, col in ((-1.2, LAMP), (0, CARTS), (1.2, PORT)):
        solid(m, lambda x, y, z, w, x0=x0: back(x + x0 * w, y - 1.9 * w, z + 5.05 * w, w), 0.6, 0.6, 0.3, 0.14, 0.05, col, seg=3)

    # ---- the console, in front on the left
    g, k = at((-5.0, -2.6, 1.4), yaw=-22, pitch=25), 0.0425
    tone = lambda colour, light: lambda n, dim: m.ramp(colour, light(n) * dim)
    body = lambda n: 0.30 + 0.72 * max(0.0, float(norm(n) @ n64.LIGHT), float(norm(n) @ (n64.LIGHT * BACK)))
    n64.add(m, lambda x, y, f, w: g(x * k, y * k, f * k, w), {"top": TOP, "face": FACE, "cart": CART}, (256, 256),
            tone(SHELL, body), tone(PORT, body), tone(CARTS, lambda n: body(n) * .95))

    # ---- the plate, which does not sway
    p = Mesh()
    k, zf = 1 / 9.85, 6.0
    w, h = PLATE[2] * k * .90, PLATE[3] * k * .90  # nearer to the viewer, so a little smaller
    o = outline(w, h, 0.65, 6)
    uv = lambda x, y: ((PLATE[0] + (x / w + .5) * PLATE[2]) / 256, 1 - (PLATE[1] + (.5 - y / h) * PLATE[3]) / 64)
    edge = (8 / 256, 1 - 60 / 64)
    spot = lambda s: (s[0] / 256, 1 - s[1] / 64)
    thick = .6
    a = [p.add((x, y - 6.9, zf), (0, 0, 1), uv(x, y)) for x, y, _, _ in o]
    for j in range(1, len(a) - 1):
        p.tri(a[0], a[j], a[j + 1])
    r0 = [p.add((x, y - 6.9, zf - thick), (nx, ny, 0), edge) for x, y, nx, ny in o]
    r1 = [p.add((x, y - 6.9, zf), (nx, ny, 0), edge) for x, y, nx, ny in o]
    for j in range(len(o)):
        q = (j + 1) % len(o)
        p.tri(r0[j], r0[q], r1[q])
        p.tri(r0[j], r1[q], r1[j])
    for size, r, z, s in ((0, .65, thick, SPOT_RIM), (.5, .45, thick + .03, SPOT_FACE)):  # its back is plain
        a = [p.add((-x, y - 6.9, zf - z), (0, 0, -1), spot(s)) for x, y, _, _ in outline(w - size, h - size, r, 6)]
        for j in range(1, len(a) - 1):
            p.tri(a[0], a[j], a[j + 1])
    for q in (m, p):
        q.v = [(x, y + LIFT, z) for x, y, z in q.v]
    return m, p


def font(size, bold=True):
    for n in (("arialbd.ttf", "DejaVuSans-Bold.ttf") if bold else ("arial.ttf", "DejaVuSans.ttf")):
        try:
            return ImageFont.truetype(n, size)
        except OSError:
            pass
    return ImageFont.load_default()


def textures(orange):
    """the pictures without a game: (256x256, 256x64)"""
    a = Image.new("RGB", (256, 256), (20, 20, 24))
    px = a.load()
    for k, c in enumerate(COLOURS):
        for x in range(RAMP[2]):
            s = 0.16 + 1.05 * max(0, min(1, (x - 1) / (RAMP[2] - 2)))
            for y in range(8):
                px[RAMP[0] + x, RAMP[1] + k * 8 + y] = tuple(min(255, int(v * s)) for v in c)
    a.paste(n64.top_texture(), TOP[:2])
    a.paste(n64.face_texture(), FACE[:2])
    a.paste(n64.cart_texture(), CART[:2])
    for x, y, w, h in (SCREEN, LABEL):
        im = Image.new("RGB", (w, h), (236, 236, 240))
        s = int(h * .92)
        o = orange.resize((s, s), Image.LANCZOS)
        im.paste(o, ((w - s) // 2, (h - s) // 2), o)
        a.paste(im, (x, y))
    S = 4
    b = Image.new("RGB", (256 * S, 64 * S), (150, 152, 158))
    d = ImageDraw.Draw(b)
    W, H = PLATE[2:]
    d.rounded_rectangle((0, 0, W * S - 1, H * S - 1), 6 * S, fill=(176, 178, 184))
    d.rounded_rectangle((2 * S, 2 * S, (W - 2) * S - 1, (H - 2) * S - 1), 5 * S, fill=(250, 250, 250))
    d.rounded_rectangle((2 * S, 2 * S, 60 * S, (H - 2) * S - 1), 5 * S, fill=ORANGE)
    d.rectangle((50 * S, 2 * S, 60 * S, (H - 2) * S - 1), fill=ORANGE)
    d.text((31 * S, 20 * S), "ctr64", font=font(20 * S), fill="white", anchor="mm")
    d.text((31 * S, 37 * S), "Nintendo 64", font=font(int(8.6 * S)), fill="white", anchor="mm")
    for (x, y), v in ((SPOT_RIM, 176), (SPOT_FACE, 226)):  # the plain back
        d.rectangle(((x - 6) * S, (y - 6) * S, (x + 6) * S, (y + 6) * S), fill=(v, v, v))
    return a, b.resize((256, 64), Image.LANCZOS)


def tiled565(im):
    w, h = im.size
    p = np.asarray(im.convert("RGB")).astype(np.uint16)
    v = (p[..., 0] >> 3) << 11 | (p[..., 1] >> 2) << 5 | p[..., 2] >> 3
    y, x = np.mgrid[0:h, 0:w]
    m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
    out = np.zeros(w * h, "<u2")
    out[((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m] = v
    return out.tobytes()


def build(cgfx, orange):
    """cgfx: the orange banner's model. Returns (model, offset of the 256x256 texture, of the 256x64 one)"""
    c = bytearray(cgfx)
    u = lambda o: struct.unpack_from("<I", c, o)[0]
    put = lambda o, v: struct.pack_into("<I", c, o, v)
    imag = bytes(c).index(b"IMAG")
    # where everything is in this one file: per mesh its index buffer and vertex buffers (position, normal, texture)
    IDX = (0x3038, 0x3198, 0x3330, 0x34C8, 0x3660)
    VTX = ((0x3070, 0x30A4), (0x31D4, 0x3208, 0x323C), (0x336C, 0x33A0, 0x33D4), (0x3504, 0x3538, 0x356C), (0x369C, 0x36D0, 0x3704))
    TEX = (0x3EA8, 0x3E4C)  # peel_t, leaf_t
    assert len(c) == 422232 and all(u(i) == 0x1403 for i in IDX) and all(u(v) == 0x40000001 for t in VTX for v in t)
    assert all(bytes(c[t + 4:t + 8]) == b"TXOB" for t in TEX)
    body, plate = scene()
    empty = Mesh()
    empty.tri(*[empty.add((0, 0, -3), (0, 0, 1), (0, 0)) for _ in range(3)])
    meshes = (empty, empty, plate, body, empty)
    del c[imag + 8:]

    def block(data, align=16):
        while len(c) % align:
            c.append(0)
        at_ = len(c)
        c.extend(data)
        return at_

    for i, vs, m in zip(IDX, VTX, meshes):
        put(i + 8, len(m.i) * 2)
        at_ = block(struct.pack("<%dH" % len(m.i), *m.i))
        put(i + 12, at_ - (i + 12))
        for v, data in zip(vs, (m.v, m.n, m.t)):
            raw = b"".join(struct.pack("<%df" % len(e), *e) for e in data)
            put(v + 0x14, len(raw))
            at_ = block(raw)
            put(v + 0x18, at_ - (v + 0x18))
    big, small = textures(orange)
    where = []
    for t, im in zip(TEX, (big, small)):
        w, h = im.size
        raw = tiled565(im)
        at_ = block(raw, 128)
        where.append(at_)
        assert u(t + 0x18) == u(t + 0x1C) == u(t + 0x3C) == u(t + 0x40) == 0x20 and u(t + 0x34) == 4 and u(t + 0x44) == 0x800
        for o, x in ((0x18, h), (0x1C, w), (0x34, 3), (0x3C, h), (0x40, w), (0x44, len(raw))):
            put(t + o, x)
        put(t + 0x48, at_ - (t + 0x48))
    while len(c) % 128:
        c.append(0)
    put(imag + 4, len(c) - imag)
    put(0x0C, len(c))
    # bones: "Empty" (it sizes and tilts the orange) does nothing, "sway" turns around 0
    for bone, first in ((0x39B0, 0x20), (0x38D0, 0x38)):
        for k in range(first, 0x44, 4):
            struct.pack_into("<f", c, bone + k, 1.0 if k < 0x2C else 0.0)
    for prim, bone in ((0x32F8, 0), (0x3490, 2)):
        o = prim + 4 + u(prim + 4)
        assert u(prim) == 1 and u(o) in (5, 6)
        put(o, bone)
    # half the orange's swing
    o, n = 0x4A98, 0
    while n < 241:
        struct.pack_into("<f", c, o + 4, struct.unpack_from("<f", c, o + 4)[0] * 0.55)
        o, n = o + 8, n + 1
    # both materials: the texture as it is, without the light (combiner stages 0-2: source, header, operand, mode)
    for shader in (0x2554, 0x29FC):
        for k, old, new in ((0, 0x00300030, 0x00030003), (1, 0x0FFF00F1, 0x0FFF0FFF), (2, 0x0FFF0FE2, 0x0FFF0FFF)):
            o = shader + 0x50 + k * 0x1C
            assert u(o) == old and u(o + 4) == 0x804F00C0 + k * 8, hex(u(o))
            put(o, new)
            put(o + 12, 0)
    return bytes(c), where[0], where[1]


# ---- preview --------------------------------------------------------------------------------------

def put_art(im, box, art):
    """the whole picture over a dark, stretched copy of itself"""
    x, y, w, h = box
    s = max(w / art.width, h / art.height)
    back = art.resize((max(1, int(art.width * s)), max(1, int(art.height * s))), Image.BILINEAR)
    l, t = (back.width - w) // 2, (back.height - h) // 2
    back = back.crop((l, t, l + w, t + h)).point(lambda v: v * 3 // 8)
    s = min(w / art.width, h / art.height)
    front = art.resize((max(1, round(art.width * s)), max(1, round(art.height * s))), Image.LANCZOS)
    back.paste(front, ((w - front.width) // 2, (h - front.height) // 2))
    im.paste(back, (x, y))


def render(meshes, yaw, size=(400, 240), ss=3):
    W, H = size[0] * ss, size[1] * ss
    img = np.zeros((H, W, 3), float)
    img[:] = (232, 232, 238)
    zb = np.full((H, W), -1e9)
    cam, scale = 46.0, 9.85 * ss
    for m, tex, sway in meshes:
        a = math.radians(yaw if sway or abs(yaw) > 40 else 0)  # it sways alone, but is spun as a whole
        v = np.array(m.v)
        x, z = v[:, 0] * math.cos(a) + v[:, 2] * math.sin(a), -v[:, 0] * math.sin(a) + v[:, 2] * math.cos(a)
        k = cam / (cam - z)
        sx, sy = W / 2 + x * k * scale, H / 2 - (v[:, 1] + 1.0) * k * scale + 8 * ss
        sy = sy * 1.053 + 7 * ss  # as measured on the console
        T = np.asarray(tex.convert("RGB")).astype(float)
        th, tw = T.shape[:2]
        t = np.array(m.t)
        for i in range(0, len(m.i), 3):
            p = m.i[i:i + 3]
            X, Y = sx[p], sy[p]
            d = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0])
            if d >= -1e-9:  # y goes down here: counterclockwise is negative
                continue
            x0, x1, y0, y1 = max(int(X.min()), 0), min(int(X.max()) + 2, W), max(int(Y.min()), 0), min(int(Y.max()) + 2, H)
            if x0 >= x1 or y0 >= y1:
                continue
            gy, gx = np.mgrid[y0:y1, x0:x1] + .5
            b1 = ((gx - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (gy - Y[0])) / d
            b2 = ((X[1] - X[0]) * (gy - Y[0]) - (gx - X[0]) * (Y[1] - Y[0])) / d
            b0 = 1 - b1 - b2
            zz = b0 * z[p[0]] + b1 * z[p[1]] + b2 * z[p[2]]
            ok = (b0 >= 0) & (b1 >= 0) & (b2 >= 0) & (zz > zb[y0:y1, x0:x1])
            if not ok.any():
                continue
            uu = np.clip((b0 * t[p[0], 0] + b1 * t[p[1], 0] + b2 * t[p[2], 0]) * tw - .5, 0, tw - 1.001)
            vv = np.clip((1 - (b0 * t[p[0], 1] + b1 * t[p[1], 1] + b2 * t[p[2], 1])) * th - .5, 0, th - 1.001)
            iu, iv = uu.astype(int), vv.astype(int)
            fu, fv = (uu - iu)[..., None], (vv - iv)[..., None]
            col = (T[iv, iu] * (1 - fu) + T[iv, iu + 1] * fu) * (1 - fv) + (T[iv + 1, iu] * (1 - fu) + T[iv + 1, iu + 1] * fu) * fv
            img[y0:y1, x0:x1][ok] = col[ok]
            zb[y0:y1, x0:x1][ok] = zz[ok]
    return Image.fromarray(img.astype(np.uint8)).resize(size, Image.LANCZOS)


def main():
    out, art, name, yaw = (sys.argv[1:] + [None] * 4)[:4]
    body, plate = scene()
    big, small = textures(Image.open(CTR + "/cia/icon.png").convert("RGBA"))
    if art:
        im = Image.open(art).convert("RGB")
        put_art(big, SCREEN, im)
        put_art(big, LABEL, im)
    ImageDraw.Draw(small).text((NAME[0] + NAME[2] // 2, NAME[1] + NAME[3] // 2), name or "Super Mario 64", font=font(19), fill=(40, 40, 44), anchor="mm")
    views = [float(yaw)] if yaw else [-12, 0, 12]
    s = Image.new("RGB", (400 * len(views), 240))
    for k, y in enumerate(views):
        s.paste(render(((body, big, True), (plate, small, False)), y), (400 * k, 0))
    s.save(out)
    print("vertices %d + %d, triangles %d + %d" % (len(body.v), len(plate.v), len(body.i) // 3, len(plate.i) // 3))


if __name__ == "__main__":
    main()
