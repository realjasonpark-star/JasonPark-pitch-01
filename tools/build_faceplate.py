#!/usr/bin/env python3
"""JasonPark Pitch-01 — Feelghood Edition faceplate builder.

Builds the 2048 x 960 brushed antique-gold faceplate (design grid 1280 x 600 at
0.625) in the JasonPark EQ-01 / Peak-01 Gold family look:

  * brushed bronze-champagne gold plate, median RGB ~ (176, 151, 97)
  * side rails with rack slots, red pinstripes, black hex-socket screws
  * printed brand block (JasonPark Pitch-01 / REAL-TIME PITCH CORRECTOR / red
    FEELGHOOD EDITION), selector plates (INPUT TYPE / KEY / SCALE / A4)
  * recessed OLED bezel (the editor paints the live display over it)
  * five photo knobs (cut from the family Peak-01 plate) with printed dials:
        RETUNE SPEED (0-400 ms) · HUMANIZE (0-100 %) · FLEX / VIBRATO (-12..+12 dB)
        · FORMANT (-4..+4 st) · MIX (0-100 %)
  * BYPASS / LOW-LATENCY toggle seats

Writes: scratch/vst3-pitch-01/Resources/panel_bg.png
"""
import math
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 2048, 960
S = 1.6                       # source px per design px (design grid 1280 x 600)
OUT = os.environ.get('PITCH_BG', '/workspace/scratch/vst3-pitch-01/Resources/panel_bg.png')
PEAK_BG = '/workspace/scratch/vst3-peak-01/Resources/panel_bg.png'
rng = np.random.default_rng(20261223)

F_SERIF_BI = '/usr/share/fonts/truetype/freefont/FreeSerifBoldItalic.ttf'
F_SERIF_B = '/usr/share/fonts/truetype/freefont/FreeSerifBold.ttf'
F_SERIF = '/usr/share/fonts/truetype/freefont/FreeSerif.ttf'

# ---------------------------------------------------------------------------
# gold ramp (same ramp as the EQ-01 / Peak-01 gold faceplates)
# ---------------------------------------------------------------------------
LUT_X = np.array([0, 25, 50, 75, 104, 139, 156, 168, 184, 195, 210, 225, 240, 255], np.float32)
LUT_C = np.array([
    [10, 8, 6], [35, 27, 18], [62, 47, 27], [92, 72, 42], [123, 102, 64],
    [160, 138, 90], [177, 154, 104], [189, 167, 118], [204, 183, 135],
    [214, 194, 150], [226, 209, 168], [238, 224, 190], [247, 234, 202], [254, 246, 224],
], np.float32)


def build_gold_lut():
    xs = np.arange(256, dtype=np.float32)
    lut = np.stack([np.interp(xs, LUT_X, LUT_C[:, c]) for c in range(3)], axis=-1).astype(np.float32)
    l = 0.2126 * lut[:, 0] + 0.7152 * lut[:, 1] + 0.0722 * lut[:, 2]
    lut = np.clip(l[:, None] + (lut - l[:, None]) * 1.08, 0, 255)
    return lut.astype(np.float32)


GOLD = build_gold_lut()


def gold_from_lum(lum):
    li = np.clip(lum, 0, 255)
    lo = np.floor(li).astype(np.int32)
    hi = np.minimum(lo + 1, 255)
    f = (li - lo)[..., None]
    return GOLD[lo] * (1 - f) + GOLD[hi] * f


def blur(arr, sx, sy):
    im = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8))
    # separable gaussian via PIL on a single channel float is lossy; use numpy box-blur passes
    from numpy.lib.stride_tricks import sliding_window_view
    out = arr.astype(np.float32).copy()
    for sigma, axis in ((sx, 1), (sy, 0)):
        if sigma <= 0:
            continue
        rad = int(max(1, round(sigma * 1.5)))
        k = np.exp(-0.5 * (np.arange(-rad, rad + 1) / sigma) ** 2).astype(np.float32)
        k /= k.sum()
        pad = [(0, 0), (0, 0)]
        pad[axis] = (rad, rad)
        p = np.pad(out, pad, mode='edge')
        acc = np.zeros_like(out)
        for i, kv in enumerate(k):
            if axis == 1:
                acc += kv * p[:, i:i + out.shape[1]]
            else:
                acc += kv * p[i:i + out.shape[0], :]
        out = acc
    return out


# ---------------------------------------------------------------------------
# 1) brushed gold plate luminance
# ---------------------------------------------------------------------------
yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
ux = xx / W
uy = yy / H

# gentle studio lighting: brighter upper-centre, deeper bronze corners
light = 1.035 + 0.105 * np.exp(-((ux - 0.42) / 0.45) ** 2) - 0.085 * (uy - 0.35) ** 2
edge = np.minimum.reduce([xx, W - 1 - xx, yy, H - 1 - yy]) / 90.0
vig = 1.0 - 0.20 * np.clip(1.0 - edge, 0, 1) ** 1.7
sheen = 1.0 + 0.030 * np.cos((ux - 0.30) * math.pi * 2.6) + 0.018 * np.cos((uy - 0.55) * math.pi * 3.1)


def aniso(sx, sy):
    n = rng.standard_normal((H, W)).astype(np.float32)
    n = blur(n, sx, sy)
    n -= n.mean()
    n /= (n.std() + 1e-6)
    return n


grain = (aniso(60.0, 0.55) * 7.5 + aniso(14.0, 0.45) * 2.6 + aniso(3.0, 0.35) * 1.4
         + aniso(140.0, 0.9) * 5.0 + aniso(0.5, 0.5) * 1.3)
lum = 153.0 * light * vig * sheen + grain
# target: metal median RGB ~ (176, 151, 97) -> find the ramp luminance closest to it
_cands = np.arange(120.0, 190.0, 0.25, dtype=np.float32)
_cols = gold_from_lum(_cands)
_t = np.array([176, 151, 97], np.float32)
LUM_TARGET = float(_cands[int(np.argmin((( _cols - _t) ** 2).sum(axis=1)))])
LUM_SHIFT = LUM_TARGET - float(np.median(lum))
lum = lum + LUM_SHIFT
rgb = gold_from_lum(np.clip(lum, 0, 255))
print('median RGB after shift', np.median(rgb.reshape(-1, 3), axis=0), 'shift', round(LUM_SHIFT, 2))

# ---------------------------------------------------------------------------
# 2) structural shading (grooves, rails, recesses) on the luminance/RGB
# ---------------------------------------------------------------------------
def soft_box(x0, y0, x1, y1, feather):
    """1 inside the box, 0 outside, feathered edge (design px)."""
    X0, Y0, X1, Y1 = x0 * S, y0 * S, x1 * S, y1 * S
    fx = np.clip(np.minimum(xx - X0, X1 - xx) / (feather * S), 0, 1)
    fy = np.clip(np.minimum(yy - Y0, Y1 - yy) / (feather * S), 0, 1)
    return np.clip(fx, 0, 1) * np.clip(fy, 0, 1)


def groove_x(x_design, width=1.1, depth=0.42):
    """vertical engraved groove line at design x (dark line + highlight line)."""
    xc = x_design * S
    d = np.abs(xx - xc)
    w = width * S
    dark = np.exp(-(d / w) ** 2) * depth
    hi = np.exp(-((xx - xc - 1.6 * S) / (0.8 * S)) ** 2) * 0.16
    return dark, hi


def groove_y(y_design, width=1.1, depth=0.42):
    yc = y_design * S
    d = np.abs(yy - yc)
    w = width * S
    dark = np.exp(-(d / w) ** 2) * depth
    hi = np.exp(-((yy - yc - 1.6 * S) / (0.8 * S)) ** 2) * 0.16
    return dark, hi


# side rails (design 0..52 and 1228..1280) slightly darker, with inner groove
railL = 1.0 - 0.10 * soft_box(-10, -10, 52, 610, 1.5)
railR = 1.0 - 0.10 * soft_box(1228, -10, 1290, 610, 1.5)
rgb *= (railL * railR)[..., None]

for gx in (52.0, 1228.0):
    dk, hi = groove_x(gx, 1.3, 0.55)
    rgb *= (1.0 - dk)[..., None]
    rgb += (hi * 235.0)[..., None]
for gy in (7.5, 592.5):
    dk, hi = groove_y(gy, 1.1, 0.45)
    rgb *= (1.0 - dk)[..., None]
    rgb += (hi * 220.0)[..., None]

# frame edge: dark outer border
border = np.minimum.reduce([xx, W - 1 - xx, yy, H - 1 - yy])
rgb *= (0.55 + 0.45 * np.clip(border / (5.0 * S), 0, 1))[..., None]

# red pinstripe near the top edge (family signature)
stripe = np.exp(-((yy - 3.4 * S) / (0.55 * S)) ** 2)
rgb = rgb * (1 - 0.85 * stripe[..., None]) + np.array([170, 26, 22], np.float32) * (0.85 * stripe[..., None])

img = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), 'RGB')

# ---------------------------------------------------------------------------
# 3) rails: rack slots (3 per side)
# ---------------------------------------------------------------------------
def paste_layer(image, layer):
    image.paste(Image.alpha_composite(image.convert('RGBA'), layer).convert('RGB'))


def draw_slot(draw_layer, cx, cy, w, h):
    """dark oval rack slot with inner shadow + gold rim highlight."""
    x0, y0, x1, y1 = (cx - w / 2) * S, (cy - h / 2) * S, (cx + w / 2) * S, (cy + h / 2) * S
    d = ImageDraw.Draw(draw_layer)
    # gold rim (light top-left, dark bottom-right)
    d.rounded_rectangle([x0 - 2.5, y0 - 2.5, x1 + 2.5, y1 + 2.5], radius=(w / 2 + 2) * S,
                        fill=(228, 208, 168, 150))
    d.rounded_rectangle([x0 - 1.2, y0 + 1.2, x1 + 1.2, y1 + 3.5], radius=(w / 2 + 1.5) * S,
                        fill=(60, 44, 22, 160))
    d.rounded_rectangle([x0, y0, x1, y1], radius=(w / 2) * S, fill=(16, 13, 10, 255))
    d.rounded_rectangle([x0 + 3, y0 + 3, x1 - 3, y1 - 3], radius=(w / 2 - 2) * S, fill=(24, 20, 15, 255))


slot_layer = Image.new('RGBA', (W, H), (0, 0, 0, 0))
for sy in (116, 300, 484):
    draw_slot(slot_layer, 26, sy, 20, 62)
    draw_slot(slot_layer, 1254, sy, 20, 62)
paste_layer(img, slot_layer)

# ---------------------------------------------------------------------------
# 4) hex-socket screws (same drawing routine as the Peak-01 gold plate)
# ---------------------------------------------------------------------------
def draw_hex_screw(arr, cx_d, cy_d, R_d=8.2, ss=4):
    cx, cy, R = cx_d * S, cy_d * S, R_d * S
    pad = int(R * 1.9) + 4
    x0, y0 = int(round(cx)) - pad, int(round(cy)) - pad
    size = 2 * pad + 1
    ys, xs = np.mgrid[0:size * ss, 0:size * ss].astype(np.float32)
    xs = xs / ss + x0
    ys = ys / ss + y0
    dx, dy = xs - cx, ys - cy
    rr = np.hypot(dx, dy)
    theta = np.arctan2(dy, dx)
    lightv = np.cos(theta - math.radians(225.0)) * 0.5 + 0.5
    patch = np.zeros((size * ss, size * ss, 3), np.float32)
    alpha = np.zeros((size * ss, size * ss), np.float32)
    # contact shadow / gold recess
    a_sh = np.clip((R * 1.32 - rr) / (R * 0.30), 0, 1) * 0.58
    patch[:] = np.array([66, 49, 24], np.float32)
    alpha[:] = a_sh
    ring_m = np.clip(1.0 - np.abs(rr - (R + 1.6)) / 1.9, 0, 1)
    ring_col = np.where(lightv[..., None] > 0.5, np.array([235, 219, 184], np.float32), np.array([74, 54, 27], np.float32))
    a_ring = ring_m * (0.62 * np.abs(lightv * 2.0 - 1.0) + 0.16)
    patch = patch * (1 - a_ring[..., None]) + ring_col * a_ring[..., None]
    alpha = np.maximum(alpha, a_ring * 0.9)
    head_m = np.clip((R - rr) / 1.0 + 0.5, 0, 1)
    t = np.clip(0.5 + 0.5 * (dx + dy) / (R * 1.6), 0, 1)
    head_col = np.stack([54 * (1 - t) + 15 * t, 52 * (1 - t) + 14 * t, 46 * (1 - t) + 12 * t], axis=-1)
    patch = patch * (1 - head_m[..., None]) + head_col * head_m[..., None]
    alpha = np.maximum(alpha, head_m)
    rim = np.clip(1.0 - np.abs(rr - R) / 0.9, 0, 1)
    patch = patch * (1 - 0.8 * rim[..., None]) + np.array([8, 7, 6], np.float32) * (0.8 * rim[..., None])

    def hex_r(dx_, dy_):
        ax, ay = np.abs(dx_), np.abs(dy_)
        return np.maximum(ax, ax * 0.5 + ay * 0.8660254)

    hr = hex_r(dx, dy)
    hex_m = np.clip((R * 0.56 - hr) / 1.0 + 0.5, 0, 1)
    patch = patch * (1 - hex_m[..., None]) + np.array([11, 11, 11], np.float32) * hex_m[..., None]
    facet = np.clip((R * 0.46 - hr) / 1.0 + 0.5, 0, 1) * np.clip((dx + dy) / (R * 0.6), 0, 1)
    patch = patch * (1 - 0.5 * facet[..., None]) + np.array([34, 32, 29], np.float32) * (0.5 * facet[..., None])
    spec = np.clip(1.0 - np.hypot(dx + R * 0.50, dy + R * 0.56) / (R * 0.30), 0, 1) * 0.5
    patch = patch * (1 - spec[..., None]) + np.array([188, 174, 142], np.float32) * spec[..., None]

    p_small = np.asarray(Image.fromarray(np.clip(patch, 0, 255).astype(np.uint8)).resize((size, size), Image.LANCZOS)).astype(np.float32)
    a_small = np.asarray(Image.fromarray((np.clip(alpha, 0, 1) * 255).astype(np.uint8)).resize((size, size), Image.LANCZOS)).astype(np.float32) / 255.0
    xa, ya = max(0, x0), max(0, y0)
    xb, yb = min(W, x0 + size), min(H, y0 + size)
    if xb <= xa or yb <= ya:
        return
    sub_p = p_small[ya - y0:yb - y0, xa - x0:xb - x0]
    sub_a = a_small[ya - y0:yb - y0, xa - x0:xb - x0][..., None]
    arr[ya:yb, xa:xb] = arr[ya:yb, xa:xb] * (1 - sub_a) + sub_p * sub_a


plate = np.asarray(img).astype(np.float32).copy()
for sx, sy in ((66, 20), (1214, 20), (66, 580), (1214, 580), (66, 300), (1214, 300)):
    draw_hex_screw(plate, sx, sy)
img = Image.fromarray(np.clip(plate, 0, 255).astype(np.uint8), 'RGB')

# ---------------------------------------------------------------------------
# 5) printed text / labels (cream with dark drop shadow, red accents)
# ---------------------------------------------------------------------------
CREAM = (255, 247, 226)
RED = (176, 26, 22)
SHADOW = (28, 18, 8)


def text_with_shadow(draw, xy_d, text, font_path, size_d, fill=CREAM, anchor='lm', shadow=0.9, spacing=0):
    font = ImageFont.truetype(font_path, int(round(size_d * S)))
    x, y = xy_d[0] * S, xy_d[1] * S
    draw.text((x + shadow * S, y + shadow * S * 1.25), text, font=font, fill=SHADOW + (150,), anchor=anchor)
    draw.text((x, y), text, font=font, fill=fill, anchor=anchor)


def draw_text_layer():
    layer = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)

    # ---- brand block ----
    text_with_shadow(d, (86, 40), 'JasonPark Pitch-01', F_SERIF_BI, 26.5, anchor='lm')
    text_with_shadow(d, (87, 62), 'REAL-TIME PITCH CORRECTOR', F_SERIF_B, 8.6, anchor='lm')
    text_with_shadow(d, (87, 78), 'FEELGHOOD EDITION', F_SERIF_BI, 11.2, fill=RED, anchor='lm')

    # ---- selector labels ----
    sel = [('INPUT TYPE', 610, 742), ('KEY', 752, 826), ('SCALE', 836, 980), ('A4', 990, 1106)]
    for name, x0, x1 in sel:
        text_with_shadow(d, ((x0 + x1) / 2, 21), name, F_SERIF_BI, 8.0, anchor='mm')

    # ---- bottom tagline ----
    text_with_shadow(d, (640, 585), 'YIN / CMND PITCH DETECTION  ·  TD-PSOLA LOW-LATENCY ENGINE  ·  64-BIT DOUBLE',
                     F_SERIF_BI, 8.6, anchor='mm')
    return layer


img = Image.alpha_composite(img.convert('RGBA'), draw_text_layer()).convert('RGB')

# ---------------------------------------------------------------------------
# 6) recessed plates: OLED bezel + selector plates + toggle seats
# ---------------------------------------------------------------------------
def rel_gradient(w, h, stops, horizontal=False):
    t = np.linspace(0, 1, (w if horizontal else h), dtype=np.float32)
    ts = np.array([s[0] for s in stops], np.float32)
    cols = np.array([s[1] for s in stops], np.float32)
    g = np.stack([np.interp(t, ts, cols[:, c]) for c in range(3)], axis=-1)
    if horizontal:
        return np.tile(g[None, :, :], (h, 1, 1))
    return np.tile(g[:, None, :], (1, w, 1))


def paste_rgba(arr, x0, y0, patch_rgb, patch_alpha):
    """alpha-composite patch (float rgb, float alpha 0..1 HxW) onto arr at (x0,y0)."""
    h, w = patch_alpha.shape
    xa, ya = max(0, int(x0)), max(0, int(y0))
    xb, yb = min(arr.shape[1], int(x0) + w), min(arr.shape[0], int(y0) + h)
    if xb <= xa or yb <= ya:
        return
    a = patch_alpha[ya - y0:yb - y0, xa - x0:xb - x0][..., None]
    arr[ya:yb, xa:xb] = arr[ya:yb, xa:xb] * (1 - a) + patch_rgb[ya - y0:yb - y0, xa - x0:xb - x0] * a


def rrect_alpha(w, h, r, ss=4):
    im = Image.new('L', (w * ss, h * ss), 0)
    ImageDraw.Draw(im).rounded_rectangle([0, 0, w * ss - 1, h * ss - 1], radius=r * ss, fill=255)
    return np.asarray(im.resize((w, h), Image.LANCZOS)).astype(np.float32) / 255.0


def recessed_plate(arr, x, y, w, h, r, bezel=3.0, glass_stops=None, bezel_stops=None):
    """antique-gold bezel + dark recessed glass (design px)."""
    X, Y, Wp, Hp = int(round(x * S)), int(round(y * S)), int(round(w * S)), int(round(h * S))
    bez = int(round(bezel * S))
    # soft outer shadow
    sh = np.zeros((Hp + 24, Wp + 24), np.float32)
    sh[12:12 + Hp, 12:12 + Wp] = rrect_alpha(Wp, Hp, r * S)
    sh = blur(sh, 3.0, 3.0)
    paste_rgba(arr, X - 12, Y - 12, np.zeros((Hp + 24, Wp + 24, 3), np.float32), np.clip(sh * 0.5, 0, 1) * 0.6)
    # bezel
    bstops = bezel_stops or [(0.0, (238, 222, 186)), (0.35, (196, 172, 122)), (0.7, (120, 95, 55)), (1.0, (64, 46, 22))]
    bg = rel_gradient(Wp, Hp, bstops, horizontal=False)
    bg = bg * 0.72 + rel_gradient(Wp, Hp, bstops, horizontal=True) * 0.28
    paste_rgba(arr, X, Y, bg, rrect_alpha(Wp, Hp, r * S))
    # glass
    gstops = glass_stops or [(0.0, (40, 33, 25)), (0.45, (24, 20, 16)), (1.0, (11, 10, 8))]
    gw, gh = Wp - 2 * bez, Hp - 2 * bez
    gg = rel_gradient(gw, gh, gstops, horizontal=False)
    paste_rgba(arr, X + bez, Y + bez, gg, rrect_alpha(gw, gh, max(1.0, (r - bezel) * S)))
    # inner top shadow line
    line = np.zeros((gh, gw), np.float32)
    line[:int(2.2 * S), :] = 1.0
    line[:, :int(1.2 * S)] = np.maximum(line[:, :int(1.2 * S)], 0.6)
    paste_rgba(arr, X + bez, Y + bez, np.zeros((gh, gw, 3), np.float32), blur(line, 1.2, 1.2) * 0.55)


arr = np.asarray(img).astype(np.float32).copy()

# selector plates (INPUT TYPE / KEY / SCALE / A4)
for (x0, x1) in ((610, 742), (752, 826), (836, 980), (990, 1106)):
    recessed_plate(arr, x0, 34, x1 - x0, 48, 6.0, bezel=2.6,
                   glass_stops=[(0.0, (34, 31, 22)), (0.5, (22, 21, 15)), (1.0, (12, 11, 8))])

# OLED bezel (large recessed display) — glass is kept dark; the editor paints the live content
recessed_plate(arr, 86, 96, 1108, 254, 14.0, bezel=5.5,
               glass_stops=[(0.0, (30, 32, 24)), (0.35, (18, 21, 15)), (1.0, (7, 9, 6))])

# toggle seats: dark circular recess + hex nut
def toggle_seat(arr, cx_d, cy_d):
    cx, cy = cx_d * S, cy_d * S
    R = 28.0 * S
    x0, y0 = int(cx - R * 1.5), int(cy - R * 1.5)
    size = int(R * 3.0) + 1
    ys, xs = np.mgrid[0:size, 0:size].astype(np.float32)
    dx, dy = xs + x0 - cx, ys + y0 - cy
    rr = np.hypot(dx, dy)
    theta = np.arctan2(dy, dx)
    # hexagon (flat-top) radius
    ax, ay = np.abs(dx), np.abs(dy)
    hexr = np.maximum(ax, ax * 0.5 + ay * 0.8660254)
    Rhex = 24.0 * S
    hexm = np.clip((Rhex - hexr) / 1.6, 0, 1)
    lightv = np.cos(theta - math.radians(225.0)) * 0.5 + 0.5
    base = 150.0 + 85.0 * (lightv - 0.5)
    col = gold_from_lum(np.clip(base, 0, 255)).astype(np.float32)
    # shading rings
    ring = np.clip(1.0 - np.abs(hexr - Rhex) / (1.8 * S), 0, 1)
    col = col * (1 - 0.45 * ring[..., None]) + np.array([60, 44, 20], np.float32) * (0.45 * ring[..., None])
    # inner bevel
    bevel = np.clip((Rhex - hexr) / (3.0 * S), 0, 1)
    col = col * (0.80 + 0.20 * bevel[..., None])
    shadow = np.clip((Rhex * 1.22 - rr) / (3.0 * S), 0, 1) * 0.55
    paste_rgba(arr, x0, y0, np.zeros((size, size, 3), np.float32), shadow)
    paste_rgba(arr, x0, y0, col, hexm)
    # dark pivot socket
    sock = np.clip((7.5 * S - rr) / 1.5, 0, 1)
    paste_rgba(arr, x0, y0, np.full((size, size, 3), 14.0, np.float32), sock)
    sockring = np.clip(1.0 - np.abs(rr - 7.5 * S) / 1.6, 0, 1) * 0.6
    paste_rgba(arr, x0, y0, np.array([210, 190, 150], np.float32) * np.ones((size, size, 3), np.float32), sockring)


toggle_seat(arr, 96, 512)
toggle_seat(arr, 1184, 512)

# ---------------------------------------------------------------------------
# 7) knobs: printed dials + photo knob discs
# ---------------------------------------------------------------------------
KNOBS = [
    # name, cx, cy, vmin, vmax, printed ticks [(value, label, red?)], unit
    ('RETUNE SPEED', 236, 480, 0.0, 400.0,
     [(0, '0', True), (50, '50', False), (100, '100', False), (200, '200', False), (300, '300', False), (400, '400', False)], 'ms'),
    ('HUMANIZE', 436, 480, 0.0, 100.0,
     [(0, '0', False), (25, '25', False), (50, '50', False), (75, '75', False), (100, '100', True)], '%'),
    ('FLEX / VIBRATO', 636, 480, -12.0, 12.0,
     [(-12, '-12', False), (-6, '-6', False), (0, '0', True), (6, '+6', False), (12, '+12', False)], 'dB'),
    ('FORMANT', 836, 480, -4.0, 4.0,
     [(-4, '-4', False), (-2, '-2', False), (0, '0', True), (2, '+2', False), (4, '+4', False)], 'st'),
    ('MIX', 1036, 480, 0.0, 100.0,
     [(0, '0', False), (25, '25', False), (50, '50', False), (75, '75', False), (100, '100', True)], '%'),
]
DIAL_MIN, DIAL_MAX = 135.0, 405.0


def dial_angle_deg(t):
    ang = DIAL_MIN + (DIAL_MAX - DIAL_MIN) * t
    return math.radians(ang)


def draw_dials(arr):
    layer = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for name, cx, cy, vmin, vmax, ticks, unit in KNOBS:
        # knob shadow + recessed ring under the photo knob
        R = 52.0 * S
        sh = Image.new('L', (W, H), 0)
        ImageDraw.Draw(sh).ellipse([cx * S - R - 6, cy * S - R - 4, cx * S + R + 6, cy * S + R + 10], fill=140)
        sh = sh.filter(ImageFilter.GaussianBlur(7))
        layer.paste(Image.new('RGBA', (W, H), (0, 0, 0, 0)), (0, 0), sh)
        # ticks
        major_vals = [t[0] for t in ticks]
        # minor ticks: 10 steps per major interval
        nminor = 4
        for i in range(len(major_vals) - 1):
            v0, v1 = major_vals[i], major_vals[i + 1]
            for k in range(1, nminor):
                v = v0 + (v1 - v0) * k / nminor
                t = (v - vmin) / (vmax - vmin)
                a = dial_angle_deg(t)
                r0, r1 = 60.0, 65.5
                d.line([((cx + r0 * math.cos(a)) * S, (cy + r0 * math.sin(a)) * S),
                        ((cx + r1 * math.cos(a)) * S, (cy + r1 * math.sin(a)) * S)],
                       fill=(38, 26, 12, 210), width=int(1.6 * S))
        for v, lab, is_red in ticks:
            t = (v - vmin) / (vmax - vmin)
            a = dial_angle_deg(t)
            r0, r1 = 58.0, 68.0
            d.line([((cx + r0 * math.cos(a) - 0.8) * S, (cy + r0 * math.sin(a) - 0.8) * S),
                    ((cx + r1 * math.cos(a) - 0.8) * S, (cy + r1 * math.sin(a) - 0.8) * S)],
                   fill=(255, 246, 225, 120), width=int(1.5 * S))
            d.line([((cx + r0 * math.cos(a)) * S, (cy + r0 * math.sin(a)) * S),
                    ((cx + r1 * math.cos(a)) * S, (cy + r1 * math.sin(a)) * S)],
                   fill=(30, 20, 10, 240), width=int(2.2 * S))
            # label
            rl = 79.0
            lx, ly = cx + rl * math.cos(a), cy + rl * math.sin(a)
            text_with_shadow(d, (lx, ly), lab, F_SERIF_BI, 10.6, fill=(RED if is_red else CREAM), anchor='mm', shadow=0.75)
        # knob label & unit
        text_with_shadow(d, (cx, 366), name, F_SERIF_BI, 11.0, anchor='mm')
        text_with_shadow(d, (cx, 566), unit, F_SERIF_BI, 9.6, anchor='mm')
    # toggle labels
    text_with_shadow(d, (96, 424), 'BYPASS', F_SERIF_BI, 9.2, anchor='mm')
    text_with_shadow(d, (1184, 424), 'LOW-LATENCY', F_SERIF_BI, 9.2, anchor='mm')
    return layer


img = Image.alpha_composite(Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGB').convert('RGBA'), draw_dials(arr)).convert('RGB')
arr = np.asarray(img).astype(np.float32).copy()

# ---- photo knobs from the family Peak-01 plate (notch inpainted, circular alpha) ----
def knob_sprite():
    src = np.asarray(Image.open(PEAK_BG).convert('RGB')).astype(np.float32)
    cx, cy, r = 560, 218, 84
    crop = src[cy - r:cy + r, cx - r:cx + r].copy()
    # inpaint the baked white pointer notch (x = r-1 +-3, y from r-84 to r-30)
    for y in range(r - 86, r - 28):
        left = crop[y, r - 7]
        right = crop[y, r + 7]
        for dx in range(-4, 5):
            t = (dx + 4) / 8.0
            # also blend with vertical neighbours to keep the brushed ramp soft
            crop[y, r + dx] = left * (1 - t) + right * t
    ys, xs = np.mgrid[0:2 * r, 0:2 * r].astype(np.float32)
    rr = np.hypot(xs - (r - 0.5), ys - (r - 0.5))
    alpha = np.clip((r - 0.8 - rr) / 1.4 + 0.5, 0, 1)
    rgba = np.dstack([np.clip(crop, 0, 255), alpha * 255.0]).astype(np.uint8)
    return Image.fromarray(rgba, 'RGBA')


sprite = knob_sprite()
sprite.save('/workspace/tmp/pitch_knob_sprite.png')
KNOB_R_DESIGN = 52.5      # design px radius of the knob disc (sprite radius 84 src -> 52.5 design)
target_px = int(round(2 * KNOB_R_DESIGN * S))
spr = sprite.resize((target_px, target_px), Image.LANCZOS)
base = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGB').convert('RGBA')
for name, cx, cy, *_ in KNOBS:
    # dark recessed dial ring behind the knob
    ring = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    rr = 55.0 * S
    ImageDraw.Draw(ring).ellipse([cx * S - rr, cy * S - rr, cx * S + rr, cy * S + rr], fill=(18, 14, 10, 235))
    ImageDraw.Draw(ring).ellipse([cx * S - rr + 3, cy * S - rr + 3, cx * S + rr - 3, cy * S + rr - 3], fill=(26, 21, 15, 235))
    base = Image.alpha_composite(base, ring)
    # soft shadow under the knob
    shadow = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(shadow).ellipse([cx * S - rr + 2, cy * S - rr + 6, cx * S + rr + 2, cy * S + rr + 10], fill=(0, 0, 0, 120))
    shadow = shadow.filter(ImageFilter.GaussianBlur(4))
    base = Image.alpha_composite(base, shadow)
    base.alpha_composite(spr, (int(round(cx * S - target_px / 2)), int(round(cy * S - target_px / 2))))

final = base.convert('RGB')
final.save(OUT, optimize=True)
print('wrote', OUT, final.size)
a = np.asarray(final).astype(np.float32)
# median RGB of the metal area (exclude dark glass / knobs)
mask = a.mean(axis=2) > 110
print('median RGB (metal) :', np.median(a[mask], axis=0))
print('median RGB (whole) :', np.median(a.reshape(-1, 3), axis=0))
