"""Makes logo.bcma.lz: the picture the 3DS shows while ctr64, or a game's own HOME Menu title, starts:
the orange, turning, instead of the "homebrew" text (makerom's -logo option).

usage: python ctr64/cia/logo.py <HOME Menu .code> <CXI with a working logo>        (needs Pillow and numpy)

The archive is followed by its HMAC-SHA256, and the HOME Menu crashes when that is wrong. The key is in
the HOME Menu's own program: dump that from your own console (remote command TITLECODE 0004003000008F02).
The key is found by trying it on the working logo; it is neither printed nor saved.

The file is an LZ11-packed "darc" archive with the layouts (.bclyt), animations (.bclan) and pictures
(.bclim) of the top (U) and bottom (D) screen; the HOME Menu looks for these names. SceneOutA plays
once, B repeats until the program is ready, C ends it. The section has room for 0x2000 bytes.
Everything is rendered here from the HOME Menu banner's own 3D model (tools/icon/out/banner.glb). The
front of the orange is a grid of small panes with the light in their corner colours; the model's peel
texture, with the light and dark of its facets, moves along under them (texture animation), so it runs
around the body, and a band with the carved letters does the same on top. Only the outline and the shine
stand still. The leaf is a
flat picture that turns in 3D.
"""
import hmac
import io
import json
import math
import os
import struct
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "logo.bcma.lz")
# The orange faces the front while the picture fades in, turns once and rests at the front again when the
# HOME Menu may end the logo at the earliest (its frame 120). Scene A is the start of that turn, B its end,
# the rest and the start of the next one. B goes on while C fades the picture out: C must not turn anything.
START, TURN, REST = 22, 94, 26
A_LEN, B_LEN, C_LEN = 80, TURN + REST, 15
MODEL = os.path.join(HERE, "..", "..", "tools", "icon", "out", "banner.glb")
UNIT = 58.0  # pixels on the 400x240 screen per unit of the model (its body is 1 in radius)
MIDDLE = -14  # the height of the model's origin on the screen, y up
VIEW = (-1.1, 1.1, -1.05, 1.15)  # the part of the model in the body's picture: left, right, bottom, top
BAND = (-0.14, 0.38)  # the letters' height on the model
SLICES, REACH = 18, 84.0  # of the front, and how far around they go (degrees)
ROWS, COLUMNS = 6, 10  # of the peel
BLOTCHES, FACETS = 1.5, 1.4  # how much of them is seen
PEEL = (1.0, .93, .8)  # makes the peel as orange as on the HOME Menu
KEY = np.array([-0.45, 0.62, 0.64]) / np.linalg.norm([-0.45, 0.62, 0.64])


# ---- pictures -------------------------------------------------------------------------------------

def morton(w, h):
    y, x = np.mgrid[0:h, 0:w]
    m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3
    return ((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m


def bclim(raw, w, h, fmt):
    return raw + b"CLIM" + struct.pack("<HHIII", 0xFEFF, 0x14, 0x02020000, len(raw) + 0x28, 1) + b"imag" + struct.pack(
        "<IHHII", 0x10, w, h, fmt, len(raw))


def la4(light, alpha):
    h, w = light.shape
    out = np.zeros(w * h, "u1")
    out[morton(w, h)] = (light.astype(int) + 8) // 17 << 4 | (alpha.astype(int) + 8) // 17
    return bclim(out.tobytes(), w, h, 2)


ETC = np.array([(2, 8), (5, 17), (9, 29), (13, 42), (18, 60), (24, 80), (33, 106), (47, 183)])


def etc_part(px, base):
    """best table and pixel choices for the pixels (n, 3) around a colour: (error, table, choices)"""
    best = None
    for t, (a, b) in enumerate(ETC):
        c = np.clip(np.array(base)[None] + np.array([a, b, -a, -b])[:, None], 0, 255)
        e = ((px[:, None].astype(int) - c[None]) ** 2).sum(2)
        k = e.argmin(1)
        s = e[np.arange(len(k)), k].sum()
        if best is None or s < best[0]:
            best = (s, t, k)
    return best


def etc_block(px):
    """px (4, 4, 3) -> 8 bytes"""
    best = None
    for flip in (0, 1):
        parts = (px[:2].reshape(-1, 3), px[2:].reshape(-1, 3)) if flip else (px[:, :2].reshape(-1, 3), px[:, 2:].reshape(-1, 3))
        mean = [p.mean(0) for p in parts]
        q = [np.clip(np.round(m * 31 / 255), 0, 31).astype(int) for m in mean]
        d = np.clip(q[1] - q[0], -4, 3)
        c5 = lambda v: v << 3 | v >> 2
        r = [etc_part(parts[0], c5(q[0])), etc_part(parts[1], c5(q[0] + d))]
        v = 1 << 33 | flip << 32
        for i, s in enumerate((59, 51, 43)):
            v |= int(q[0][i]) << s | (int(d[i]) & 7) << (s - 3)
        v |= r[0][1] << 37 | r[1][1] << 34
        e = r[0][0] + r[1][0]
        if best is None or e < best[0]:
            best = (e, v, flip, r)
    _, v, flip, r = best
    n = [0, 0]
    for y in range(4):
        for x in range(4):
            s = (y >= 2) if flip else (x >= 2)
            k = int(r[s][2][n[s]])
            n[s] += 1
            v |= (k & 1) << (x * 4 + y) | (k >> 1) << (16 + x * 4 + y)
    return v.to_bytes(8, "little")


def etc1(im):
    p, out = np.asarray(im.convert("RGB")), b""
    for ty in range(0, im.height, 8):
        for tx in range(0, im.width, 8):
            for k in range(4):
                x, y = tx + (k & 1) * 4, ty + (k >> 1) * 4
                out += etc_block(p[y:y + 4, x:x + 4])
    return bclim(out, im.width, im.height, 0xA)


# ---- the model --------------------------------------------------------------------------------------

def quat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def model():
    """{part: (places, normals, texture places, triangles, texture or colour)}, upright, letters in front"""
    b = open(MODEL, "rb").read()
    n = struct.unpack_from("<I", b, 12)[0]
    g, data = json.loads(b[20:20 + n]), b[28 + n:]

    def view(i):
        v = g["bufferViews"][i]
        return data[v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]]

    def read(i):
        a = g["accessors"][i]
        t = {5123: "<u2", 5125: "<u4", 5126: "<f4"}[a["componentType"]]
        k = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[a["type"]]
        return np.frombuffer(view(a["bufferView"]), t, a["count"] * k, a.get("byteOffset", 0)).reshape(-1, k)
    out = {}
    for nd in g["nodes"]:
        if "mesh" not in nd:
            continue
        r, t = quat(nd.get("rotation", (0, 0, 0, 1))), np.array(nd.get("translation", (0, 0, 0)))
        for p in g["meshes"][nd["mesh"]]["primitives"]:
            m, a = g["materials"][p["material"]], p["attributes"]
            look = m["pbrMetallicRoughness"]
            if "baseColorTexture" in look:
                im = g["images"][g["textures"][look["baseColorTexture"]["index"]]["source"]]
                look = np.asarray(Image.open(io.BytesIO(view(im["bufferView"]))).convert("RGB")) / 255.0
            else:
                c = np.array(look["baseColorFactor"][:3])
                look = np.where(c <= .0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - .055)
            uv = read(a["TEXCOORD_0"]) if "TEXCOORD_0" in a else np.zeros((g["accessors"][a["POSITION"]]["count"], 2))
            out[m["name"].split(".")[0]] = (read(a["POSITION"]) @ r.T + t, read(a["NORMAL"]) @ r.T, uv, read(p["indices"]).reshape(-1, 3), look)
    # the letters are carved a little to the right: turn them to the front
    lon = np.arctan2(out["pith"][0][:, 0], out["pith"][0][:, 2])
    a = -(lon.min() + lon.max()) / 2
    turn = np.array([[math.cos(a), 0, math.sin(a)], [0, 1, 0], [-math.sin(a), 0, math.cos(a)]])
    return {k: (v @ turn.T, n @ turn.T, t, i, l) for k, (v, n, t, i, l) in out.items()}


def draw(xy, depth, attributes, triangles, w, h):
    """rasters triangles given in pixels: (which triangle is seen, or -1; the attributes there)"""
    who, zb = np.full((h, w), -1), np.full((h, w), -1e9)
    out = np.zeros((h, w, attributes.shape[1]))
    for k, t in enumerate(triangles):
        X, Y = xy[t, 0], xy[t, 1]
        d = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0])
        x0, x1, y0, y1 = max(int(X.min()), 0), min(int(X.max()) + 2, w), max(int(Y.min()), 0), min(int(Y.max()) + 2, h)
        if abs(d) < 1e-9 or x0 >= x1 or y0 >= y1:
            continue
        gy, gx = np.mgrid[y0:y1, x0:x1] + .5
        b1 = ((gx - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (gy - Y[0])) / d
        b2 = ((X[1] - X[0]) * (gy - Y[0]) - (gx - X[0]) * (Y[1] - Y[0])) / d
        b0 = 1 - b1 - b2
        z = b0 * depth[t[0]] + b1 * depth[t[1]] + b2 * depth[t[2]]
        ok = (b0 >= -1e-6) & (b1 >= -1e-6) & (b2 >= -1e-6) & (z > zb[y0:y1, x0:x1])
        if ok.any():
            zb[y0:y1, x0:x1][ok] = z[ok]
            who[y0:y1, x0:x1][ok] = k
            a = b0[..., None] * attributes[t[0]] + b1[..., None] * attributes[t[1]] + b2[..., None] * attributes[t[2]]
            out[y0:y1, x0:x1][ok] = a[ok]
    return who, out


def lit(n, colour, gloss):
    """the light of the banner: a sun from the upper left, sky, a soft shine; n: (..., 3)"""
    n = n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
    half = KEY + np.array([0, 0, 1])
    half = half / np.linalg.norm(half)
    v = 0.40 + 0.16 * n[..., 1] + 0.62 * np.clip(n @ KEY, 0, 1)
    return np.clip(colour * v[..., None] + gloss * (np.clip(n @ half, 0, 1) ** 30)[..., None], 0, 1)


def turned(v, a):
    c, s = math.cos(a), math.sin(a)
    return v @ np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])


def smooth(lon, y):
    """the way a round orange faces at a place; the light in the panes' corners is that of this one"""
    n = np.stack(np.broadcast_arrays(np.sin(lon) * .85, y * 1.1, np.cos(lon) * .85), -1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def outline_picture(m, w, h):
    """black around the right half of the body: the mean outline while it turns"""
    S = 4
    _, r, b, t = VIEW
    v, _, _, i, _ = m["peel"]
    inside = np.zeros((h * S, w * S))
    for k in range(18):
        q = turned(v, k * math.radians(20))
        xy = np.stack([q[:, 0] / r * w, (t - q[:, 1]) / (t - b) * h], 1) * S
        inside += (draw(xy, q[:, 2], q[:, :1], i, w * S, h * S)[0] >= 0) / 18
    inside = np.clip((inside - .5) * 4 + .5, 0, 1).reshape(h, S, w, S).mean((1, 3))
    return la4(inside * 0, (1 - inside) * 255)


def shine_picture(n):
    """the lower right quarter of a soft spot"""
    y, x = (np.mgrid[0:n, 0:n] + .5) / n
    return la4(np.full((n, n), 255), np.clip(1 - x * x - y * y, 0, 1) ** 2 * 255)


def skin_picture(m, w, h):
    """the peel of the back half (the texture is there twice around), with the light and dark of its facets"""
    S = 4
    v, n, uv, i, look = m["peel"]
    lon = np.arctan2(v[:, 0], v[:, 2]) % (2 * math.pi)
    i = i[(np.ptp(lon[i], axis=1) < 1) & (lon[i].max(1) > 1.5) & (lon[i].min(1) < 4.8)]
    c, s = np.cos(-lon), np.sin(-lon)
    front = np.stack([c * n[:, 0] + s * n[:, 2], n[:, 1], -s * n[:, 0] + c * n[:, 2]], 1)
    xy = np.stack([(lon / math.pi - .5) * w, uv[:, 1] * h], 1) * S
    who, a = draw(xy, np.ones(len(v)), np.concatenate([front, uv, v[:, 1:2]], 1), i, w * S, h * S)
    k = look.shape[0]
    t = look[(a[..., 4] * k).astype(int) % k, (a[..., 3] * k).astype(int) % k]
    mean = look.mean((0, 1))
    t = np.clip(mean + (t - mean) * BLOTCHES, 0, 1) * PEEL
    # seen a little from the light's side, so that every edge between facets shows
    one = np.ones(3)
    side = np.array([-.5, 0, .87])
    turn = lambda q: np.stack([q[..., 0] * side[2] + q[..., 2] * side[0], q[..., 1], q[..., 2] * side[2] - q[..., 0] * side[0]], -1)
    facet = lit(turn(a[..., :3]), one, 0)[..., 0] / lit(turn(smooth(np.zeros_like(a[..., 5]), a[..., 5])), one, 0)[..., 0]
    facet = np.where(who < 0, 1, facet)
    facet /= facet.mean(1, keepdims=True)  # from top to bottom the panes' light is enough
    ends = facet[:, -2 * S:].mean(1, keepdims=True) - facet[:, :2 * S].mean(1, keepdims=True)
    facet -= ends * (np.arange(w * S) / (w * S) - .5)  # no seam where the texture repeats
    t = t * np.clip(1 + (facet - 1) * FACETS, .6, 1.3)[..., None]
    t[who < 0] = mean * PEEL
    return etc1(Image.fromarray((np.clip(t.reshape(h, S, w, S, 3).mean((1, 3)), 0, 1) * 255).astype("uint8")))


def profile(m):
    """of the back, where nothing is carved: heights (rising), radius and texture place there"""
    v, _, uv, _, _ = m["peel"]
    back = np.abs(np.arctan2(v[:, 0], v[:, 2])) > 1.7
    y = np.linspace(v[:, 1].min(), v[:, 1].max(), 40)
    rad = np.hypot(v[:, 0], v[:, 2])
    radius = np.array([rad[np.abs(v[:, 1] - k) < .05].max() for k in y])
    o = np.argsort(v[back, 1])
    return y, radius, np.interp(y, v[back, 1][o], uv[back, 1][o])


def word_picture(m, w, h):
    """the carved letters all around the body, seen from straight ahead of each place: w pixels are 360
    degrees, the front in the middle"""
    S = 4
    pieces = []
    for part in ("peel", "pith"):
        v, n, _, i, _ = m[part]
        pieces.append((v, n, i))
    k = len(pieces[0][0])
    v, n = np.concatenate([p[0] for p in pieces]), np.concatenate([p[1] for p in pieces])
    i = np.concatenate([pieces[0][2], pieces[1][2] + k])
    lon = np.arctan2(v[:, 0], v[:, 2])
    i = i[np.ptp(lon[i], axis=1) < 1]  # not across the seam behind
    first = len(pieces[0][2]) - int((np.ptp(lon[pieces[0][2]], axis=1) >= 1).sum())
    c, s = np.cos(-lon), np.sin(-lon)
    front = np.stack([c * n[:, 0] + s * n[:, 2], n[:, 1], -s * n[:, 0] + c * n[:, 2]], 1)
    xy = np.stack([(lon / (2 * math.pi) + .5) * w * S, (BAND[1] - v[:, 1]) / (BAND[1] - BAND[0]) * h * S], 1)
    who, a = draw(xy, np.hypot(v[:, 0], v[:, 2]), front, i, w * S, h * S)
    letter = who >= first
    f = a / np.maximum(np.linalg.norm(a, axis=-1, keepdims=True), 1e-9)
    v = np.clip(0.62 + 0.42 * (f @ KEY), .35, 1)  # floor and walls of the carving
    alpha = letter.reshape(h, S, w, S).mean((1, 3))
    light = (v * letter).reshape(h, S, w, S).mean((1, 3)) / np.maximum(alpha, 1e-6)
    light = np.where(alpha > 0, light, 0)
    light = np.clip(light / np.percentile(light[alpha > .9], 60), 0, 1)  # the floor of the letters is full cream
    # the peel slopes down into the letters: its darker sides as a black veil (the smooth peel is in the body)
    y = (BAND[1] - (np.arange(h * S) + .5) / (h * S) * (BAND[1] - BAND[0]))[:, None]
    smooth = np.stack([0 * y, y, np.sqrt(1 - y * y)], -1) @ KEY
    veil = np.clip((smooth - f @ KEY) * .8 - .12, 0, .6) * ((who >= 0) & ~letter)
    veil = veil.reshape(h, S, w, S).mean((1, 3))
    both = alpha + veil
    return la4(light * alpha / np.maximum(both, 1e-6) * 255, np.clip(both, 0, 1) * 255)


def leaf_plane(m):
    """the leaf as a flat picture: its middle, half sizes, and the turns around z and x (after one around y)
    that put a picture there"""
    v = m["leaf"][0]
    c = (v.max(0) + v.min(0)) / 2
    for _ in range(3):
        u, _, e = np.linalg.svd(v - v.mean(0), full_matrices=False)
        a, b = e[0], e[1]
        a = a if a[1] > 0 else -a  # to the tip, upwards
        q = np.cross(a, b)
        b = b if q[2] > 0 else -b
        q = np.cross(a, b)
        p = np.stack([v @ a, v @ b, v @ q], 1)
        mid = (p.max(0) + p.min(0)) / 2
        c = a * mid[0] + b * mid[1] + q * p[:, 2].mean()
    r = np.stack([a, b, q], 1)  # = Ry(y) Rz(z) Rx(x)
    z = math.asin(r[1, 0])
    y = math.atan2(-r[2, 0], r[0, 0])
    x = math.atan2(-r[1, 2], r[1, 1])
    return c, (np.ptp(p[:, 0]) / 2, np.ptp(p[:, 1]) / 2), (a, b, q), tuple(math.degrees(k) for k in (y, z, x))


def leaf_picture(m, w, h):
    S = 4
    c, (ha, hb), (a, b, q), _ = leaf_plane(m)
    v, n, uv, i, look = m["leaf"]
    xy = np.stack([((v - c) @ a / ha + 1) / 2 * (w - 2) + 1, (1 - (v - c) @ b / hb) / 2 * (h - 2) + 1], 1) * S
    who, at_ = draw(xy, (v - c) @ q, np.concatenate([n, uv], 1), i, w * S, h * S)
    t = look[(at_[..., 4] % 1 * look.shape[0]).astype(int) % look.shape[0], (at_[..., 3] % 1 * look.shape[1]).astype(int) % look.shape[1]]
    g = t @ (.3, .6, .1)
    alpha = (who >= 0).reshape(h, S, w, S).mean((1, 3))
    light = np.where(who >= 0, g, 0).reshape(h, S, w, S).mean((1, 3)) / np.maximum(alpha, 1e-6)
    seen = who >= 0
    tint = t[seen].mean(0) / g[seen].mean() * light.max()  # the picture is grey: the colour that goes over it
    return la4(np.clip(light / light.max(), 0, 1) * 255, alpha * 255), np.clip(tint * .82, 0, 1)


# ---- layout ---------------------------------------------------------------------------------------

def sect(tag, data):
    data += b"\0" * (-len(data) % 4)
    return tag + struct.pack("<I", len(data) + 8) + data


def binary(tag, parts):
    body = b"".join(parts)
    return tag + struct.pack("<HHIIHH", 0xFEFF, 0x14, 0x02020000, len(body) + 0x14, len(parts), 0) + body


def name(s, n):
    return s.encode().ljust(n, b"\0")


def offsets(items, base):
    """a u32 table of where the items are (from the start of their section) and the items"""
    out, at = b"", base + 4 * len(items)
    for i in items:
        out += struct.pack("<I", at)
        at += len(i)
    return out + b"".join(items)


def pane(n, x, y, w, h, alpha=255, sx=1.0, visible=1, z=0, turn=(0, 0, 0)):
    return bytes((visible, 4, alpha, 0)) + name(n, 24) + struct.pack("<10f", x, y, z, *turn, sx, 1, w, h)


def picture(n, x, y, w, h, mat, uv=(0, 0, 1, 1), colours=("ffffffff",) * 4, **k):
    a, b, c, d = uv
    return sect(b"pic1", pane(n, x, y, w, h, **k) + b"".join(bytes.fromhex(i) for i in colours) +
                struct.pack("<HH8f", mat, 1, a, b, c, b, a, d, c, d))


def layout(w, files, panes, groups):
    names = b""
    table = []
    for f in files:
        table.append(4 * len(files) + len(names))
        names += f.encode() + b"\0"
    mats = [name(f.split(".")[0] + "_00", 20) + b"\0" * 4 + b"\xff" * 24 +
            struct.pack("<IHBB5fI", 0x15, i, 4 if f in ("outline.bclim", "shine.bclim", "leaf.bclim") else 5, 4, 0, 0, 0, 1, 1, 0) for i, f in enumerate(files)]
    parts = [sect(b"lyt1", struct.pack("<Iff", 1, w, 240)),
             sect(b"txl1", struct.pack("<I", len(files)) + struct.pack("<%dI" % len(files), *table) + names),
             sect(b"mat1", struct.pack("<I", len(mats)) + offsets(mats, 12)),
             sect(b"pan1", pane("RootPane", 0, 0, w, 240)), sect(b"pas1", b"")] + panes + [
             sect(b"pae1", b""), sect(b"grp1", name("RootGroup", 16) + struct.pack("<I", 0)), sect(b"grs1", b"")]
    parts += [sect(b"grp1", name(g, 16) + struct.pack("<I", len(m)) + b"".join(name(x, 16) for x in m)) for g, m in groups]
    return binary(b"CLYT", parts + [sect(b"gre1", b"")])


# ---- animation ------------------------------------------------------------------------------------

def track(index, target, keys, step=False):
    if step:
        k = b"".join(struct.pack("<fHH", f, v, 0) for f, v in keys)
    else:
        k = b"".join(struct.pack("<3f", *v) for v in keys)
    return struct.pack("<BBBBHHI", index, target, 1 if step else 2, 0, len(keys), 0, 12) + k


def tag(kind, tracks):
    return kind + struct.pack("<BBH", len(tracks), 0, 0) + offsets(tracks, 8)


def animated(n, tags, material=0):
    return name(n, 20) + struct.pack("<BBH", len(tags), material, 0) + offsets(tags, 24)


def animation(order, letter, first, last, length, loop, items, slots=0):
    """The HOME Menu makes room for as many links as there are items, and stops linking when it is used up;
    what is left out then never moves (the black mask stayed). A pane takes a link for its own item and one
    more for its material's, so empty items are added until there are two for every pane."""
    pat = sect(b"pat1", struct.pack("<HHIIhhI", order, 1, 0x1C, 0x28, first, last, 1) + name("SceneOut" + letter, 12) +
               name("G_%s_00" % letter, 20))
    count = max(len(items), slots)
    at, table, body = 0x14 + 4 * count, [], b""
    for i in items + [animated("-", [])] * (count > len(items)):
        table.append(at + len(body))
        body += i
    table += table[-1:] * (count - len(table))  # all of them the same empty item
    pai = sect(b"pai1", struct.pack("<HBBHHI", length, loop, 0, 0, count, 0x14) + struct.pack("<%dI" % count, *table) + body)
    return binary(b"CLAN", [pat, pai])


def turned_by(frame):
    """(turns, turns per frame) this many frames into a turn: slow at both ends"""
    x = frame / TURN
    return x * x * (3 - 2 * x), 6 * x * (1 - x) / TURN


def scene(letter, fade):
    """the letters' band moves along under the slices, the leaf's axis turns"""
    items = [animated("mask_00", [tag(b"CLVC", [track(0, 16, fade)])])]
    into = A_LEN - START  # frames of the turn that are in A
    if letter == "A":
        turns = [(0, 0, 0), (START, 0, 0), (A_LEN, *turned_by(into))]
    elif letter == "B":
        t, v = turned_by(into)
        turns = [(0, t, v), (TURN - into, 1, 0), (B_LEN - into, 1, 0), (B_LEN, 1 + t, v)]
    else:
        return items
    return items + [
        animated("axis_00", [tag(b"CLPA", [track(0, 4, [(f, LEAF_START + 360 * t, 360 * v) for f, t, v in turns])])]),
        animated("word_00", [tag(b"CLTS", [track(0, 0, [(f, -t, -v) for f, t, v in turns])])], 1),
        animated("skin_00", [tag(b"CLTS", [track(0, 0, [(f, -2 * t, -2 * v) for f, t, v in turns])])], 1)]


# ---- archive --------------------------------------------------------------------------------------

def darc(tree):
    """tree: [(folder, [(file, data, alignment)])]"""
    entries, names, blobs = [], b"", []

    def add(n):
        nonlocal names
        at = len(names)
        names += n.encode("utf-16le") + b"\0\0"
        return at
    total = 2 + sum(1 + len(f) for _, f in tree)
    entries.append((1 << 24 | add(""), 0, total))
    entries.append((1 << 24 | add("."), 0, total))
    for folder, files in tree:
        entries.append((1 << 24 | add(folder), 1, len(entries) + 1 + len(files)))
        for f, data, align in files:
            entries.append((add(f), len(blobs), len(data)))
            blobs.append((data, align))
    table = 12 * total + len(names)
    at = first = (28 + table + 0x7F) & ~0x7F
    where, body = [], b""
    for data, align in blobs:
        while (first + len(body)) % align:
            body += b"\0"
        where.append(first + len(body))
        body += data
    t = b"".join(struct.pack("<III", a, where[b] if not a >> 24 else b, c) for a, b, c in entries) + names
    head = b"darc" + struct.pack("<HHIIIII", 0xFEFF, 28, 0x01000000, first + len(body), 28, len(t), first)
    return (head + t).ljust(at, b"\0") + body


def lz11(d):
    """the smallest LZ11 coding (every match length tried)"""
    n = len(d)
    longest = [(0, 0)] * n
    for i in range(n - 2):
        m, at = 0, 0
        while m < 0xFFF and i + m < n:  # is there a longer one? at least 2 back: no working logo has 1
            want = max(m + 1, 3)
            j = d.rfind(d[i:i + want], max(0, i - 4096), i - 2 + want) if i + want <= n else -1
            if j < 0:
                break
            m, at = want, j
            while i + m < n and m < 0xFFF and d[j + m] == d[i + m]:
                m += 1
        longest[i] = (m, i - at) if m else (0, 0)
    cost, take = [0] * (n + 1), [1] * n
    for i in range(n - 1, -1, -1):
        c, t = cost[i + 1] + 9, 1
        m = longest[i][0]
        for l in ([*range(3, min(m, 300) + 1)] + ([m] if m > 300 else [])):
            v = cost[i + l] + (17 if l <= 16 else 25 if l <= 0x110 else 33)
            if v < c:
                c, t = v, l
        cost[i], take[i] = c, t
    out, i = bytearray(b"\x11" + n.to_bytes(3, "little")), 0
    while i < n:
        flags, chunk = 0, b""
        for k in range(8):
            if i >= n:
                break
            l = take[i]
            if l == 1:
                chunk += d[i:i + 1]
            else:
                flags |= 0x80 >> k
                o = longest[i][1] - 1
                if l <= 16:
                    chunk += bytes(((l - 1) << 4 | o >> 8, o & 255))
                elif l <= 0x110:
                    v = l - 0x11
                    chunk += bytes((v >> 4, (v & 15) << 4 | o >> 8, o & 255))
                else:
                    v = l - 0x111
                    chunk += bytes((0x10 | v >> 12, v >> 4 & 255, (v & 15) << 4 | o >> 8, o & 255))
            i += l
        out.append(flags)
        out += chunk
    return bytes(out)


def unlz11(d):
    n, i, out = int.from_bytes(d[1:4], "little"), 4, bytearray()
    while len(out) < n:
        flags, i = d[i], i + 1
        for k in range(8):
            if len(out) >= n:
                break
            if not flags >> (7 - k) & 1:
                out.append(d[i])
                i += 1
                continue
            t = d[i] >> 4
            if t == 0:
                l, i = ((d[i] & 15) << 4 | d[i + 1] >> 4) + 0x11, i + 1
            elif t == 1:
                l, i = ((d[i] & 15) << 12 | d[i + 1] << 4 | d[i + 2] >> 4) + 0x111, i + 2
            else:
                l = t + 1
            o, i = ((d[i] & 15) << 8 | d[i + 1]) + 1, i + 2
            for _ in range(l):
                out.append(out[-o])
    return bytes(out)


def unblz(d):
    """a .code section, packed from its end to its start (left as it is when it is not packed)"""
    size, more = struct.unpack("<II", d[-8:])
    top, low = size >> 24, size & 0xFFFFFF
    if not 8 <= top <= 11 or not top < low <= len(d) or more > 0x4000000:
        return d
    out = bytearray(d + bytes(more))
    i, o, stop = len(d) - top, len(out), len(d) - low
    while i > stop:
        i -= 1
        flags = out[i]
        for k in range(8):
            if i <= stop:
                break
            if flags << k & 0x80:
                i -= 2
                v = out[i] | out[i + 1] << 8
                for _ in range((v >> 12) + 3):
                    o -= 1
                    out[o] = out[o + (v & 0xFFF) + 3]
            else:
                i -= 1
                o -= 1
                out[o] = out[i]
    return bytes(out)


def logo_of(cxi):
    n = open(cxi, "rb").read()
    at = struct.unpack_from("<I", n, 0x1A0)[0] * 512
    for i in range(8):
        e = n[at + i * 16:at + i * 16 + 16]
        if e[:8].rstrip(b"\0") == b"logo":
            o, z = struct.unpack("<II", e[8:])
            return unlz11(n[at + 0x200 + o:at + 0x200 + o + z])
    sys.exit("no logo in " + cxi)


def find_key(code, good):
    size = struct.unpack_from("<I", good, 12)[0]
    data, want = good[:size], good[size:size + 32]
    for at in range(len(code) - 32, -1, -1):  # 32 bytes at any address, among the data at the end
        if hmac.digest(code[at:at + 32], data, "sha256") == want:
            return code[at:at + 32]
    sys.exit("the key is not in this program")


def make(size):
    global LEAF_START
    m = model()
    files = ["skin.bclim", "leaf.bclim", "word.bclim", "outline.bclim", "shine.bclim"]
    black, mid = ("000000ff",) * 4, (.5, .5, .5, .5)
    l, r, b, t = VIEW
    body = ((l + r) / 2 * UNIT, MIDDLE + (b + t) / 2 * UNIT, (r - l) * UNIT, (t - b) * UNIT)
    panes = [picture("back_00", 0, 0, 400, 240, 0, mid, black)]
    names = []
    # the peel: every row as wide as the body there; the cover hides what is outside the outline
    ys, radii, places = profile(m)
    rows = np.linspace(ys[-1], ys[0], ROWS + 1)

    def light(a, h):
        v = int(np.clip(lit(smooth(a, h), np.ones(3), 0)[0], 0, 1) * 255)
        return bytes((v, v, v, 255)).hex()
    ends = [math.asin(math.sin(k * math.pi / COLUMNS)) for k in range(-COLUMNS // 2, COLUMNS // 2 + 1)]
    for y1, y0 in zip(rows, rows[1:]):
        R = radii[(ys >= y0 - .02) & (ys <= y1 + .02)].max() * UNIT
        v1, v0 = (round(float(np.interp(k, ys, places)) * 32) / 32 for k in (y1, y0))
        for a, c in zip(ends, ends[1:]):
            x0, x1 = (round(R * math.sin(e) * 2) / 2 for e in (a, c))
            names.append("p_%02d" % len(names))
            panes.append(picture(names[-1], (x0 + x1) / 2, MIDDLE + round((y0 + y1) * UNIT) / 2, x1 - x0, round((y1 - y0) * UNIT + .5), 0,
                                 (a / math.pi + 1, v1, c / math.pi + 1, v0), (light(a, y1), light(c, y1), light(a, y0), light(c, y0))))
    # the slices of the letters' band, darker towards the sides like the body under them
    v = m["peel"][0]
    ring = v[(v[:, 1] > BAND[0]) & (v[:, 1] < BAND[1])]
    radius = float(np.median(np.hypot(ring[:, 0], ring[:, 2])))
    edges = [math.radians(-REACH + 2 * REACH * k / SLICES) for k in range(SLICES + 1)]
    cream = np.array([255, 244, 214]) / 255

    def colour(a):
        v = lit(np.array([math.sin(a), .1, math.cos(a)]), cream, 0) / .93
        return bytes(int(round(min(c, 1) * 255)) for c in v).hex() + "ff"
    y, h = MIDDLE + (BAND[0] + BAND[1]) / 2 * UNIT, (BAND[1] - BAND[0]) * UNIT
    for k, (a, c) in enumerate(zip(edges, edges[1:])):
        x0, x1 = (round(radius * UNIT * math.sin(e), 1) for e in (a, c))
        names.append("w_%02d" % k)
        panes.append(picture(names[-1], (x0 + x1) / 2, y, x1 - x0, h, 2, (a / (2 * math.pi) + .5, 0, c / (2 * math.pi) + .5, 1),
                             (colour(a), colour(c)) * 2))
    # over it the outline and the shine; the stem and the green around it are plain colours
    cx, cy, w_, h_ = body
    panes += [picture("out_0%d" % k, cx + d * w_ / 4, cy, w_ / 2, h_, 3, (0, 0, 1, 1) if d > 0 else (1, 0, 0, 1)) for k, d in enumerate((1, -1))]
    sx, sy, sw, sh = -.30 * UNIT, MIDDLE + .32 * UNIT, 14, 26
    panes += [picture("sh_0%d" % k, sx + a * sw / 2, sy - b * sh / 2, sw, sh, 4, (a < 0, b < 0, a > 0, b > 0), alpha=110)
              for k, (a, b) in enumerate(((1, 1), (-1, 1), (1, -1), (-1, -1)))]
    plain = np.clip(m["peel"][4] * PEEL, 0, 1).mean((0, 1))
    for part in ("crown", "stem"):
        q, col = m[part][0], m[part][4]
        lo, hi = q.min(0), q.max(0)
        tone = [bytes(int(np.clip(g * f / p, 0, 1) * 255) for g, p in zip(col, plain)).hex() + "ff" for f in (1.0, .55)]
        panes.append(picture(part + "_00", 0, MIDDLE + (lo[1] + hi[1]) / 2 * UNIT, (hi[0] - lo[0]) * UNIT * (.6 if part == "crown" else 1), (hi[1] - lo[1]) * UNIT, 0,
                             mid, (tone[0], tone[1]) * 2))
    # the leaf: axis_00 turns around y, the next pane leans it, the picture is tipped around its length
    c, (ha, hb), _, (ry, rz, rx) = leaf_plane(m)
    LEAF_START = round(ry, 2)
    a = math.radians(-ry)
    at_ = np.array([math.cos(a) * c[0] + math.sin(a) * c[2], c[1], -math.sin(a) * c[0] + math.cos(a) * c[2]]) * UNIT
    down, up = sect(b"pas1", b""), sect(b"pae1", b"")
    leaf, tint = leaf_picture(m, 64, 32)
    green = (bytes(int(round(k * 255)) for k in tint).hex() + "ff",) * 4
    panes += [sect(b"pan1", pane("axis_00", 0, MIDDLE, 1, 1, turn=(0, LEAF_START, 0))), down,
              sect(b"pan1", pane("lean_00", at_[0], at_[1], 1, 1, z=at_[2], turn=(0, 0, rz))), down,
              picture("leaf_00", 0, 0, ha * 2 * UNIT * 64 / 62, hb * 2 * UNIT * 32 / 30, 1, colours=green, turn=(rx, 0, 0)), up, up,
              picture("mask_00", 0, 0, 400, 240, 0, mid, black)]
    who = ["mask_00", "axis_00"] + names  # the mask first: without its link everything stays black
    top = layout(400, files, panes, [("G_%s_00" % s, who) for s in "ABC"])
    low = layout(320, files[:1], [picture("back_00", 0, 0, 320, 240, 0, mid, black), picture("mask_00", 0, 0, 320, 240, 0, mid, black)],
                 [("G_%s_00" % s, ["mask_00"]) for s in "ABC"])
    fades = {"A": [(0, 255, 0), (6, 255, 0), (24, 0, 0)], "B": [(0, 0, 0)], "C": [(0, 0, 0), (13, 255, 0)]}
    # the same places in the file as the original: A 161-240, B 0-160, C 241-255
    span = {"A": (0, 161, 240, A_LEN, 0), "B": (1, 0, 160, B_LEN, 1), "C": (2, 241, 255, C_LEN, 0)}
    anim = []
    for screen in "DU":
        for s in "ABC":
            o, first, last, n, loop = span[s]
            what = scene(s, fades[s]) if screen == "U" else scene(s, fades[s])[:1]
            anim.append(("NintendoLogo_%s_00_SceneOut%s.bclan" % (screen, s), animation(o, s, first, last, n, loop, what, 2 * len(who) if screen == "U" else 2), 0x20))
    pics = {"skin.bclim": skin_picture(m, size, 32), "outline.bclim": outline_picture(m, 64, 128), "shine.bclim": shine_picture(16), "leaf.bclim": leaf, "word.bclim": word_picture(m, 512, 32)}
    return darc([("anim", anim), ("timg", [(f, pics[f], 0x80) for f in files]),
                 ("blyt", [("NintendoLogo_D_00.bclyt", low, 0x20), ("NintendoLogo_U_00.bclyt", top, 0x20)])])


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    key = find_key(unblz(open(sys.argv[1], "rb").read()), logo_of(sys.argv[2]))
    for size in (64, 32):
        raw = make(size)
        raw += hmac.digest(key, raw, "sha256")
        z = lz11(raw)
        print("orange %d x %d: %d bytes, packed %d of %d" % (size, size, len(raw), len(z), 0x2000))
        if len(z) <= 0x2000:
            break
    else:
        sys.exit("too large")
    open(OUT, "wb").write(z.ljust(0x2000, b"\0"))


if __name__ == "__main__":
    main()
