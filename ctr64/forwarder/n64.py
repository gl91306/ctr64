"""The console of the HOME Menu banner (banner3d.py): shape and textures, after photos of a real one.

Sizes in millimetres: x right, y up, f towards the front; the console is 260 wide, 190 deep, 73 high.
The form is a height map of the console from above (height()). The mesh follows it coarsely; the
details (vents, lid, switches, edges) are in textures drawn from the same map with their light.
"""
import math

import numpy as np
from PIL import Image, ImageDraw, ImageFont

LIGHT = np.array([-0.42, 0.80, 0.52])  # x, y, f
LIGHT = LIGHT / np.linalg.norm(LIGHT)
SHELL = (84, 86, 92)
FRONT_F, FOOT = 76, (104, 62, 27)  # the front face; a foot's middle (x, f) and radius
FACE_W = 80
TOP_SIZE, FACE_SIZE, CART_SIZE = (128, 94), (128, 50), (96, 40)
LABEL_IN_CART = (20, 6, 56, 34)  # the game's picture on the cartridge


def smooth(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def box(x, f, cx, cf, w, d, r):
    """signed distance to a rounded rectangle, negative inside"""
    qx, qf = np.abs(x - cx) - w / 2 + r, np.abs(f - cf) - d / 2 + r
    return np.hypot(np.maximum(qx, 0), np.maximum(qf, 0)) + np.minimum(np.maximum(qx, qf), 0) - r


def shell_outline(x, f):
    """signed distance: the upper shell. Its sides open a little to the front, the front edge is wavy"""
    half = 101 + (f + 95) * 0.045
    front = 70 + 3.0 * np.cos(np.clip(x / 58, -1, 1) * math.pi)
    r = 24
    qx, qf = np.abs(x) - half + r, np.maximum(f - front, -95 - f) + r
    return np.hypot(np.maximum(qx, 0), np.maximum(qf, 0)) + np.minimum(np.maximum(qx, qf), 0) - r


def body_outline(x, f):
    rect = box(x, f, 0, -14, 212, 162, 20)
    feet = np.hypot(np.abs(x) - FOOT[0], f - FOOT[1]) - FOOT[2]
    k = 6  # the feet flow into the sides
    h = np.clip(0.5 + 0.5 * (feet - rect) / k, 0, 1)
    return feet * (1 - h) + rect * h - k * h * (1 - h)


def edge_height(x):
    """the front edge of the shell arches over the logo"""
    return 47 + 14 * np.exp(-(x / 40.0) ** 2 * 1.2)


def base_height(x, f):
    """the shell without small details"""
    rear = 66.0
    t = smooth(-60, 72, f)
    h = rear * (1 - t) + (edge_height(x) + 1) * t
    h = h - 4.0 * smooth(60, 112, np.abs(x)) * (1 - t)
    w = 60 + np.clip(-34 - f, 0, None) * 0.30  # the hump around the cartridge slot, wider to the rear
    side = w - np.abs(x)
    fwd = np.where(f > -34, 1 - np.hypot(x / 60, (f + 34) / 31), 1.0) * 26
    d = np.where(f > -34, fwd, side)
    return h + 6.5 * smooth(0, 7, d)


def shell_height(x, f):
    d = -shell_outline(x, f)
    h = base_height(x, f)
    b = 9.0
    return h - np.where(d < b, b - np.sqrt(np.clip(b * b - (b - np.clip(d, 0, b)) ** 2, 0, None)), 0)


def foot_height(x, f):
    d = -body_outline(x, f)
    b = 7.0
    return 41 - 3 * smooth(100, 131, np.abs(x)) - np.where(d < b, b - np.sqrt(np.clip(b * b - (b - np.clip(d, 0, b)) ** 2, 0, None)), 0)


def height(x, f):
    """everything seen from above, and how dark each place is painted (0..1)"""
    h = np.where(shell_outline(x, f) < 0, shell_height(x, f), foot_height(x, f))
    ink = np.ones_like(h)
    # cartridge slot
    s = box(x, f, 0, -47, 122, 22, 5)
    h = h - 14 * smooth(1.5, -1.5, s)
    ink = ink * np.where(s < 0, .35, 1)
    # vents in front of it: slanted slits under an arc
    arc = np.hypot(x / 52, (f + 33) / 25)
    zone = (arc < 1) & (f > -31) & (np.abs(x) < 50)
    slit = np.abs(((x + (f + 20) * 0.45) / 6.4) % 1 - .5) < .27
    ink = ink * np.where(zone & slit, .16, 1)
    # the memory expansion lid
    w = 31 + (f - 26) * 0.10
    lid = np.maximum(box(x, f, 0, 26, 200, 40, 8), np.abs(x) - w)
    lid = np.where((np.abs(x) > w - 8) & (np.abs(f - 26) > 12), np.hypot(np.abs(x) - w + 8, np.abs(f - 26) - 12) - 8, lid)
    h = h - 1.6 * np.exp(-(lid / .9) ** 2)
    ink = ink * (1 - .55 * np.exp(-(lid / .9) ** 2))
    tab = box(x, f, 0, 9.5, 15, 5, 1.5)
    ink = ink * np.where(tab < 0, .45, 1)
    for k in range(4):
        ink = ink * np.where(np.hypot(x - (k - 1.5) * 6, f - 15.5) < .9, 1.5, 1)
    # power and reset: a well with a slider / a button in it
    for sx in (-1, 1):
        well = box(x, f, sx * 71, 26, 17, 36, 8.5)
        h = h - 3.2 * smooth(2, -2.5, well)
        knob = box(x, f, sx * 71, 31 if sx < 0 else 29, 13, 21 if sx < 0 else 26, 6.5)
        h = h + 5.0 * smooth(.6, -2.2, knob)
        ink = ink * (1 - .45 * np.exp(-(knob / 1.0) ** 2))
        if sx < 0:
            ink = ink * np.where((knob < -1) & (np.abs(f - 25.5) < 1.6), .55, 1)
    # the maker's badge behind the slot
    e = box(x, f, 0, -74, 34, 9, 4.5)
    h = h - .8 * np.exp(-(e / .7) ** 2)
    return h, ink


def light(h, ink, step, colour, blur=6.0):
    """draws a height map: sun, sky, dark in hollows, a little shine"""
    gy, gx = np.gradient(h, step)
    n = np.stack([-gx, np.ones_like(h), -gy], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    sun = np.clip(n @ LIGHT, 0, 1)
    half = LIGHT + np.array([0, .75, .66])
    half /= np.linalg.norm(half)
    shine = np.clip(n @ half, 0, 1) ** 26
    soft = h
    for axis in ((0, 1) if blur else ()):  # the mean height around each place
        k = int(blur / step)
        c = np.cumsum(np.pad(soft, [(k + 1, k) if i == axis else (0, 0) for i in (0, 1)], "edge"), axis)
        w = 2 * k + 1
        soft = (np.take(c, range(w, c.shape[axis]), axis) - np.take(c, range(0, c.shape[axis] - w), axis)) / w
    hollow = np.clip(1 - np.clip(soft - h, 0, 12) / 16, .4, 1)
    v = (0.42 + 0.80 * sun) * hollow * ink
    c = np.array(colour)[None, None] * v[..., None] + 58 * (shine * ink * hollow)[..., None]
    return np.clip(c, 0, 255)


def top_texture():
    S = 0.5
    f, x = np.mgrid[-95:95:S, -132:132:S] + S / 2
    h, ink = height(x, f)
    return Image.fromarray(light(h, ink, S, SHELL).astype("uint8")).resize(TOP_SIZE, Image.LANCZOS)


def top_uv(x, f):
    return (x + 132) / 264, (f + 95) / 190


def logo64(size):
    """the four-sided N, drawn from its geometry"""
    S = 8
    im = Image.new("RGBA", (size * S, size * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    G, B, R, Y = (0, 150, 60), (20, 70, 190), (226, 32, 40), (255, 196, 20)
    W, H, K, P = 1.0, 1.18, 0.26, 0.31  # half width, height, slope of the faces, pillar

    def pt(x, y, z):
        """corner coordinates -1..1 on the ground, z up"""
        px, py = (x - y) / 2 * W, (x + y) / 2 * K * 1.0
        return (size * S * (.5 + px * .47), size * S * (.5 + (py * 1.0 - (z - .5) * H) * .47 * .86))

    def quad(c, *p):
        d.polygon([pt(*q) for q in p], fill=c)
    p = 2 * P
    # faces: x = 1 (front right, seen blue) and y = 1 (front left, green); behind them the far two
    for far in (True, False):
        a = -1 if far else 1
        if far:
            quad(G, (-1, -1, 0), (-1, -1 + p, 0), (-1, -1 + p, 1), (-1, -1, 1))
            quad(B, (-1, -1, 0), (-1 + p, -1, 0), (-1 + p, -1, 1), (-1, -1, 1))
            quad(Y, (-1, -1, 1), (-1 + p, -1, 1), (-1 + p, -1 + p, 1), (-1, -1 + p, 1))
            quad(G, (-1 + p, -1, .55), (-1 + p, -1 + p, .55), (-1 + p, -1 + p, 1), (-1 + p, -1, 1))
            quad(B, (-1, -1 + p, .55), (-1 + p, -1 + p, .55), (-1 + p, -1 + p, 1), (-1, -1 + p, 1))
            continue
        # what shows through the two N
        quad(R, (-1 + p, a, 1), (.05, a, 1), (1 - p, a, .30))
        quad(B, (-1 + p, a, 0), (-1 + p, a, .70), (-.05, a, .10))
        quad(G, (a, -1 + p, 1), (a, .05, 1), (a, -1 + p, .30))
        quad(R, (a, 1 - p, .70), (a, 1 - p, .35), (a, -.1, 0), (a, -1 + p, 0))
        # left N: pillar, diagonal, pillar
        quad(G, (-1, a, 0), (-1 + p, a, 0), (-1 + p, a, 1), (-1, a, 1))
        quad(G, (-1, a, 1), (-1 + p, a, 1), (1, a, 0), (1 - p, a, 0))
        quad(G, (1 - p, a, 0), (1, a, 0), (1, a, 1), (1 - p, a, 1))
        # right N
        quad(B, (a, 1, 0), (a, 1 - p, 0), (a, 1 - p, 1), (a, 1, 1))
        quad(B, (a, 1, 1), (a, 1 - p, 1), (a, -1, 0), (a, -1 + p, 0))
        quad(B, (a, -1, 0), (a, -1 + p, 0), (a, -1 + p, 1), (a, -1, 1))
        for cx, cy in ((-1, 1 - p), (1 - p, 1 - p), (1 - p, -1)):
            quad(Y, (cx, cy, 1), (cx + p, cy, 1), (cx + p, cy + p, 1), (cx, cy + p, 1))
    return im.resize((size, size), Image.LANCZOS)


def font(size):
    for n in ("arialbd.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(n, size)
        except OSError:
            pass
    return ImageFont.load_default()


def face_texture():
    """the front: ports, logo panel, seam. x -80..80, y 0..62"""
    S = 8
    im = Image.new("RGB", (160 * S, 62 * S))
    d = ImageDraw.Draw(im)
    X, Yy = lambda v: (v + 80) * S, lambda v: (62 - v) * S
    for y in range(62):
        k = 0.80 + 0.22 * y / 62
        d.rectangle((0, Yy(y + 1), 160 * S, Yy(y)), fill=tuple(int(c * k) for c in SHELL))
    d.rectangle((0, Yy(5), 160 * S, Yy(0)), fill=(26, 27, 30))
    d.rectangle((0, Yy(23.2), 160 * S, Yy(22)), fill=(22, 23, 26))
    # under the shell's edge it is dark
    for i in range(160 * S):
        e = float(edge_height(i / S - 80)) - 6
        for n in range(4):
            d.line((i, Yy(e), i, Yy(e - 1.6 * (4 - n))), fill=tuple(int(c * (.80 - .14 * n)) for c in SHELL))
    pts = []
    for k in range(41):  # the panel: a curved top, sides that come closer below
        t = k / 40 * 2 - 1
        pts.append((X(29 * t), Yy(52.5 - 4.5 * t * t)))
    pts += [(X(27), Yy(31)), (X(21), Yy(24)), (X(-21), Yy(24)), (X(-27), Yy(31))]
    d.polygon(pts, fill=(8, 8, 10), outline=(40, 41, 46), width=S // 2)
    d.text((X(-3), Yy(46)), "NINTENDO", font=font(int(7.4 * S)), fill=(214, 214, 218), anchor="mm")
    d.text((X(21), Yy(47.4)), "64", font=font(int(5 * S)), fill=(214, 214, 218), anchor="mm")
    n = logo64(19 * S // 4).resize((19 * S, 19 * S), Image.BICUBIC)
    im.paste(n, (int(X(-9.5)), int(Yy(43.2))), n)
    for x in (-62.5, -37, 37, 62.5):
        cy = 25
        circ = lambda r, c, dy=0.0: d.ellipse((X(x - r), Yy(cy + dy + r), X(x + r), Yy(cy + dy - r)), fill=c)
        circ(12.6, (30, 31, 34))
        circ(11.9, (150, 151, 156))
        circ(11.2, (204, 197, 202), .4)
        circ(8.7, (128, 121, 126), .9)
        d.chord((X(x - 8.2), Yy(cy + 1 + 8.2), X(x + 8.2), Yy(cy + 1 - 8.2)), 160, 380, fill=(22, 22, 26))
        d.chord((X(x - 6.8), Yy(cy + 7.2), X(x + 6.8), Yy(cy - 6.4)), 168, 372, fill=(172, 173, 178))
        for k in (-1, 0, 1):
            d.ellipse((X(x + k * 4 - 1.6), Yy(cy + 3.6), X(x + k * 4 + 1.6), Yy(cy + .4)), fill=(20, 20, 24))
    return im.resize(FACE_SIZE, Image.LANCZOS)


def cart_outline(u):
    """height of the cartridge above its foot at u = -1..1"""
    return 52 - 9 * np.abs(u) ** 2.2


def cart_texture():
    """x -58..58, y 0..52"""
    S = 8
    w, h = 116 * S, 52 * S
    y, x = np.mgrid[0:h, 0:w]
    u, v = x / w * 2 - 1, 52 - y / S
    hgt = np.full((h, w), 0.0)
    wing = np.abs(u) > .60
    hgt = np.where(wing, -2.2, 0.0)  # the grips at the sides lie a little deeper
    d = cart_outline(u) - v
    hgt = hgt - 4 * smooth(5, 0, d) - 3 * smooth(.93, 1, np.abs(u))
    lab = (np.abs(u) < .50) & (v < 45.5 - 5 * np.abs(u) ** 2)
    hgt = np.where(lab, hgt - .8, hgt)
    ink = np.where(np.abs(np.abs(u) - .60) < .008, .45, 1.0)
    c = light(hgt, ink, 1 / S, (166, 168, 175), 0)
    im = Image.fromarray(c.astype("uint8")).resize(CART_SIZE, Image.LANCZOS)
    return im


def march(outline, n):
    """n points of an outline (found along rays from the middle), counterclockwise seen from above
    (x to the right, front down): (x, f)"""
    # rays: even steps, closer together where the feet and corners are
    a = np.linspace(0, 2 * math.pi, 2880, endpoint=False)
    lo, hi = np.zeros_like(a), np.full_like(a, 200.0)
    for _ in range(26):
        m = (lo + hi) / 2
        inside = outline(np.cos(a) * m, np.sin(a) * m) < 0
        lo, hi = np.where(inside, m, lo), np.where(inside, hi, m)
    p = np.stack([np.cos(a) * lo, np.sin(a) * lo], 1)
    t = np.roll(p, -1, 0) - p
    ang = np.arctan2(t[:, 1], t[:, 0])
    bend = np.abs((np.roll(ang, -1) - ang + math.pi) % (2 * math.pi) - math.pi)
    bend = np.convolve(np.r_[bend[-12:], bend, bend[:12]], np.ones(25) / 25, "same")[12:-12]
    w = np.hypot(t[:, 0], t[:, 1]) * .010 + bend
    c = np.cumsum(w)
    return p[np.searchsorted(c, (np.arange(n) + .5) / n * c[-1])]


def add(m, place, rects, size, flat, dark, slot):
    """adds the console to a mesh. place(x, y, f, w): to the scene (w = 0: a direction); rects: where the
    top, face and cart textures are in the picture of this size; flat(normal, dim): the texture place of a
    plain surface with its light; dark, slot: the same for other colours"""
    def uv(rect, u, v):
        x, y, w, h = rect
        return ((x + .5 + u * (w - 1)) / size[0], 1 - (y + .5 + v * (h - 1)) / size[1])

    def strip(rings):
        """joins rings of (point, normal); each has the function that gives the texture place, and the band
        up to a ring of another kind is painted like its lower ring"""
        put = lambda ring, look: [m.add(place(*p, 1), place(*n, 0), look(p, n)) for p, n in ring]
        ids = put(*rings[0])
        for (_, look), (ring, other) in zip(rings, rings[1:]):
            up = put(ring, look)
            k = len(ids)
            for j in range(k):
                q = (j + 1) % k
                m.tri(ids[j], up[q], ids[q])
                m.tri(ids[j], up[j], up[q])
            ids = up if other == look else put(ring, other)
        return ids

    looks = {}

    def plain(tone, dim):
        return looks.setdefault((id(tone), dim), lambda p, n: tone(n, dim))

    def on_top(p, n):
        return uv(rects["top"], *top_uv(p[0], p[2]))

    def normals(p):
        t = np.roll(p, -1, 0) - np.roll(p, 1, 0)
        n = np.stack([t[:, 1], -t[:, 0]], 1)
        return n / np.linalg.norm(n, axis=1, keepdims=True)

    # the lower part with the feet
    p = march(body_outline, 60)
    n = normals(p)
    rings = []
    for y, inset, tone, dim in ((0, 2.5, dark, 1), (6, 2.5, flat, .74), (6.1, 0, flat, .74), (22, 0, dark, .8), (23.4, 0, flat, .85), (33, 0, flat, 1)):
        rings.append(([((q[0] - e[0] * inset, y, q[1] - e[1] * inset), (e[0], .15, e[1])) for q, e in zip(p, n)], plain(tone, dim)))
    for inset in (1.2, 5, 14, 34):
        rings.append(([((a, float(foot_height(a, b)), b), (0, 1, 0)) for a, b in p - n * inset], on_top))
    strip(rings)
    # seen from below and behind: the underside, the power supply and the video socket
    under = [m.add(place(a, 0, b, 1), place(0, -1, 0, 0), dark((0, -1, 0), 1.6)) for a, b in p - n * 2.5]
    c = m.add(place(0, 0, 0, 1), place(0, -1, 0, 0), dark((0, -1, 0), 1.6))
    for j in range(len(under)):
        m.tri(c, under[j], under[(j + 1) % len(under)])
    for x0, x1, y0, y1, tone, dim in ((-84, -14, 8, 36, dark, .9), (-80, -18, 11, 33, flat, .8), (16, 52, 14, 30, dark, .7)):
        f = -96.6 if tone is dark else -97.6
        k = [m.add(place(x, y, f, 1), place(0, 0, -1, 0), tone((0, 0, -1), dim)) for x, y in ((x1, y0), (x0, y0), (x0, y1), (x1, y1))]
        m.tri(k[0], k[1], k[2])
        m.tri(k[0], k[2], k[3])

    # the shell
    p = march(shell_outline, 56)
    n = normals(p)
    front = [float(smooth(20, 60, b)) * float(smooth(96, 84, abs(a))) for a, b in p]
    top = [float(shell_height(a - e[0] * .8, b - e[1] * .8)) for (a, b), e in zip(p, n)]
    side = plain(flat, .95)
    rings = [([((q[0], min(36, t) * (1 - k) + (t - 4) * k, q[1]), (e[0], .25, e[1])) for q, e, k, t in zip(p, n, front, top)], side),
             ([((q[0], t, q[1]), (e[0], .25, e[1])) for q, e, t in zip(p, n, top)], side)]
    for inset in (.8, 3, 8):
        rings.append(([((a, float(shell_height(a, b)), b), (0, 1, 0)) for a, b in p - n * inset], on_top))
    inner = p - n * 8
    for s in (.86, .72, .58, .44, .30, .15):
        rings.append(([((a * s, float(base_height(a * s, b * s)), b * s), (0, 1, 0)) for a, b in inner], on_top))
    last = strip(rings)
    c = m.add(place(0, float(base_height(0, 0)), 0, 1), place(0, 1, 0, 0), uv(rects["top"], *top_uv(0, 0)))
    for j in range(len(last)):
        m.tri(last[j], c, last[(j + 1) % len(last)])

    # the front face, up to the shell's edge
    xs = np.linspace(-FACE_W, FACE_W, 17)
    lo = [m.add(place(x, 5, FRONT_F, 1), place(0, 0, 1, 0), uv(rects["face"], (x + 80) / 160, 1 - 5 / 62)) for x in xs]
    hi = []
    for x in xs:
        y = float(edge_height(x)) - 4.5
        hi.append(m.add(place(x, y, FRONT_F - 7 * (y - 5) / 50, 1), place(0, 0, 1, 0), uv(rects["face"], (x + 80) / 160, 1 - y / 62)))
    for j in range(16):
        m.tri(lo[j], lo[j + 1], hi[j + 1])
        m.tri(lo[j], hi[j + 1], hi[j])

    # the cartridge: 116 wide, 18.5 deep, 52 of it above the slot
    us = np.linspace(-1, 1, 15)
    f0, y0 = -47, 60
    ys = [float(cart_outline(u)) for u in us]
    fa = [m.add(place(u * 58, y0, f0 + 9.2, 1), place(0, 0, 1, 0), uv(rects["cart"], (u + 1) / 2, 1)) for u in us]
    fb = [m.add(place(u * 58, y0 + y, f0 + 9.2 - (3 if abs(u) > .95 else 0), 1), place(0, 0, 1, 0), uv(rects["cart"], (u + 1) / 2, 1 - y / 52)) for u, y in zip(us, ys)]
    for j in range(14):
        m.tri(fa[j], fa[j + 1], fb[j + 1])
        m.tri(fa[j], fb[j + 1], fb[j])
    tf, tb = [], []
    for u, y in zip(us, ys):
        e = np.array([u * .35, 1.0, 0])
        t = slot(e, 1.0)
        tf.append(m.add(place(u * 58, y0 + y, f0 + 9.2 - (3 if abs(u) > .95 else 0), 1), place(*e, 0), t))
        tb.append(m.add(place(u * 58, y0 + y, f0 - 9.2, 1), place(*e, 0), t))
    for j in range(14):
        m.tri(tf[j], tf[j + 1], tb[j + 1])
        m.tri(tf[j], tb[j + 1], tb[j])
    ba, bb = [[m.add(place(u * 58, y0 + y, f0 - 9.2, 1), place(0, 0, -1, 0), slot((0, 0, -1), .9)) for u, y in zip(us, h)] for h in ([0] * 15, ys)]
    for j in range(14):
        m.tri(ba[j + 1], ba[j], bb[j])
        m.tri(ba[j + 1], bb[j], bb[j + 1])
    for s, j in ((-1, 0), (1, 14)):
        e = (s, 0, 0)
        t = slot(e, 1.0)
        k = [m.add(place(s * 58, y, f, 1), place(*e, 0), t) for y, f in ((y0, f0 + 9.2), (y0 + ys[j], f0 + 6.2), (y0 + ys[j], f0 - 9.2), (y0, f0 - 9.2))]
        k = k if s < 0 else k[::-1]
        m.tri(k[0], k[1], k[2])
        m.tri(k[0], k[2], k[3])
