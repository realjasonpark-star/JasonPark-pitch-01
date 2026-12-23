#!/usr/bin/env python3
"""JasonPark Pitch-01 v1.1 — Feelghood Edition faceplate builder.

Builds the 2048 x 960 brushed antique-gold faceplate (design grid 1280 x 600 at
0.625) in the JasonPark EQ-01 / Peak-01 Gold family look:

  * brushed bronze-champagne gold plate, median RGB ~ (176, 151, 97)
  * side rails with rack slots, red pinstripes, black hex-socket screws
  * printed brand block + selector labels + knob/switch labels in a crisp BOLD
    SANS, 25-40 % larger than v1.0, DARK ENGRAVED (#16120c with a pale lower
    highlight rgba(255,245,215,0.35)) for maximum readability on gold
  * WA-2A style printed dials around the FOUR knob seats (evenly spaced,
    symmetric about the panel centre; there is no MIX knob — the engine is
    always 100 % wet): fine BLACK tick ring (48 minor ticks) + major ticks +
    large engraved numerals; the DEFAULT value of each knob (RETUNE SPEED 50 ·
    HUMANIZE 0 · FLEX/VIBRATO 0 · FORMANT 0) is printed in RED (number + tick)
  * rotary-switch seats for BYPASS / LOW-LATENCY with engraved OFF / ON labels
    on the exact 225 deg (OFF) / 315 deg (ON) pointer rays (the black rotary
    switches themselves are drawn live by PluginEditor.cpp)
  * knob / switch captions sit RIGHT above the top tick numerals / OFF-ON labels
    (6..10 px gap) instead of floating high above the controls
  * recessed OLED bezel and the four selector plates (values drawn live)

The knob / switch graphics are NOT baked in any more: PluginEditor.cpp draws
them procedurally at the exact same design coordinates used here.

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

F_SANS_B = '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf'

# ---------------------------------------------------------------------------
# engraved text style (dark main + pale lower highlight)
# ---------------------------------------------------------------------------
ENGRAVE_DARK = (22, 18, 12)
ENGRAVE_LIGHT = (255, 245, 215, 90)        # rgba(255,245,215,0.35)
RED_ENGRAVE = (168, 22, 16)
RED_LIGHT = (255, 226, 200, 80)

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
_cands = np.arange(120.0, 190.0, 0.25, dtype=np.float32)
_cols = gold_from_lum(_cands)
_t = np.array([176, 151, 97], np.float32)
LUM_TARGET = float(_cands[int(np.argmin(((_cols - _t) ** 2).sum(axis=1)))])
LUM_SHIFT = LUM_TARGET - float(np.median(lum))
lum = lum + LUM_SHIFT
rgb = gold_from_lum(np.clip(lum, 0, 255))
print('median RGB after shift', np.median(rgb.reshape(-1, 3), axis=0), 'shift', round(LUM_SHIFT, 2))

# ---------------------------------------------------------------------------
# 2) structural shading (grooves, rails, recesses)
# ---------------------------------------------------------------------------
def soft_box(x0, y0, x1, y1, feather):
    X0, Y0, X1, Y1 = x0 * S, y0 * S, x1 * S, y1 * S
    fx = np.clip(np.minimum(xx - X0, X1 - xx) / (feather * S), 0, 1)
    fy = np.clip(np.minimum(yy - Y0, Y1 - yy) / (feather * S), 0, 1)
    return np.clip(fx, 0, 1) * np.clip(fy, 0, 1)


def groove_x(x_design, width=1.1, depth=0.42):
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

border = np.minimum.reduce([xx, W - 1 - xx, yy, H - 1 - yy])
rgb *= (0.55 + 0.45 * np.clip(border / (5.0 * S), 0, 1))[..., None]

stripe = np.exp(-((yy - 3.4 * S) / (0.55 * S)) ** 2)
rgb = rgb * (1 - 0.85 * stripe[..., None]) + np.array([170, 26, 22], np.float32) * (0.85 * stripe[..., None])

img = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8), 'RGB')

# ---------------------------------------------------------------------------
# 3) rails: rack slots (3 per side)
# ---------------------------------------------------------------------------
def paste_layer(image, layer):
    image.paste(Image.alpha_composite(image.convert('RGBA'), layer).convert('RGB'))


def draw_slot(draw_layer, cx, cy, w, h):
    x0, y0, x1, y1 = (cx - w / 2) * S, (cy - h / 2) * S, (cx + w / 2) * S, (cy + h / 2) * S
    d = ImageDraw.Draw(draw_layer)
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
# 5) DARK ENGRAVED bold sans text (main #16120c + lower highlight rgba(255,245,215,.35))
# ---------------------------------------------------------------------------
def engrave_text(draw, xy_d, text, size_d, fill=ENGRAVE_DARK, highlight=ENGRAVE_LIGHT,
                 anchor='lm', hl_dx=0.45, hl_dy=0.95, font_path=F_SANS_B):
    """Debossed text: pale highlight shifted down-right (lower edge), dark ink on top."""
    font = ImageFont.truetype(font_path, int(round(size_d * S)))
    x, y = xy_d[0] * S, xy_d[1] * S
    draw.text((x + hl_dx * S, y + hl_dy * S), text, font=font, fill=highlight, anchor=anchor)
    draw.text((x, y), text, font=font, fill=fill + (255,), anchor=anchor)


def draw_text_layer():
    layer = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)

    # ---- brand block ----
    engrave_text(d, (86, 42), 'JasonPark Pitch-01', 30.0, anchor='lm')
    engrave_text(d, (87, 68), 'REAL-TIME PITCH CORRECTOR', 11.5, anchor='lm')
    engrave_text(d, (87, 85), 'FEELGHOOD EDITION', 13.0, anchor='lm')

    # ---- selector labels (above the four recessed plates) ----
    sel = [('INPUT TYPE', 610, 742), ('KEY', 752, 826), ('SCALE', 836, 980), ('A4', 990, 1106)]
    for name, x0, x1 in sel:
        engrave_text(d, ((x0 + x1) / 2, 21), name, 10.5, anchor='mm')

    # ---- bottom tagline ----
    engrave_text(d, (640, 586), 'YIN / CMND PITCH DETECTION  ·  TD-PSOLA LOW-LATENCY ENGINE  ·  64-BIT DOUBLE',
                 10.5, anchor='mm')
    return layer


img = Image.alpha_composite(img.convert('RGBA'), draw_text_layer()).convert('RGB')

# ---------------------------------------------------------------------------
# 6) recessed plates: OLED bezel + selector plates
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
    X, Y, Wp, Hp = int(round(x * S)), int(round(y * S)), int(round(w * S)), int(round(h * S))
    bez = int(round(bezel * S))
    sh = np.zeros((Hp + 24, Wp + 24), np.float32)
    sh[12:12 + Hp, 12:12 + Wp] = rrect_alpha(Wp, Hp, r * S)
    sh = blur(sh, 3.0, 3.0)
    paste_rgba(arr, X - 12, Y - 12, np.zeros((Hp + 24, Wp + 24, 3), np.float32), np.clip(sh * 0.5, 0, 1) * 0.6)
    bstops = bezel_stops or [(0.0, (238, 222, 186)), (0.35, (196, 172, 122)), (0.7, (120, 95, 55)), (1.0, (64, 46, 22))]
    bg = rel_gradient(Wp, Hp, bstops, horizontal=False)
    bg = bg * 0.72 + rel_gradient(Wp, Hp, bstops, horizontal=True) * 0.28
    paste_rgba(arr, X, Y, bg, rrect_alpha(Wp, Hp, r * S))
    gstops = glass_stops or [(0.0, (40, 33, 25)), (0.45, (24, 20, 16)), (1.0, (11, 10, 8))]
    gw, gh = Wp - 2 * bez, Hp - 2 * bez
    gg = rel_gradient(gw, gh, gstops, horizontal=False)
    paste_rgba(arr, X + bez, Y + bez, gg, rrect_alpha(gw, gh, max(1.0, (r - bezel) * S)))
    line = np.zeros((gh, gw), np.float32)
    line[:int(2.2 * S), :] = 1.0
    line[:, :int(1.2 * S)] = np.maximum(line[:, :int(1.2 * S)], 0.6)
    paste_rgba(arr, X + bez, Y + bez, np.zeros((gh, gw, 3), np.float32), blur(line, 1.2, 1.2) * 0.55)


arr = np.asarray(img).astype(np.float32).copy()

for (x0, x1) in ((610, 742), (752, 826), (836, 980), (990, 1106)):
    recessed_plate(arr, x0, 34, x1 - x0, 48, 6.0, bezel=2.6,
                   glass_stops=[(0.0, (34, 31, 22)), (0.5, (22, 21, 15)), (1.0, (12, 11, 8))])

recessed_plate(arr, 86, 96, 1108, 254, 14.0, bezel=5.5,
               glass_stops=[(0.0, (30, 32, 24)), (0.35, (18, 21, 15)), (1.0, (7, 9, 6))])

# ---------------------------------------------------------------------------
# 7) WA-2A printed dials: fine black tick ring + major ticks + big engraved numerals
#    (default value = RED), labels in big bold engraved sans
# ---------------------------------------------------------------------------
# FOUR knobs: evenly spaced (220 design px) and symmetric about the panel centre x = 640.
# (No MIX knob: the engine is always 100 % wet.)
KNOBS = [
    # name, cx, cy, vmin, vmax, [(value, label, is_default)], unit
    ('RETUNE SPEED', 310, 480, 0.0, 400.0,
     [(0, '0', False), (50, '50', True), (100, '100', False), (200, '200', False), (300, '300', False), (400, '400', False)], 'ms'),
    ('HUMANIZE', 530, 480, 0.0, 100.0,
     [(0, '0', True), (25, '25', False), (50, '50', False), (75, '75', False), (100, '100', False)], '%'),
    ('FLEX / VIBRATO', 750, 480, -12.0, 12.0,
     [(-12, '-12', False), (-6, '-6', False), (0, '0', True), (6, '+6', False), (12, '+12', False)], 'dB'),
    ('FORMANT', 970, 480, -4.0, 4.0,
     [(-4, '-4', False), (-2, '-2', False), (0, '0', True), (2, '+2', False), (4, '+4', False)], 'st'),
]
KNOB_LABEL_Y = 401.0      # caption centre — 9 px above the top tick numerals (top y = 415)
SWITCH_LABEL_Y = 457.0    # caption centre — 9 px above the OFF / ON labels (top y = 471)
SWITCH_LABEL_R = 52.0     # OFF / ON label centre radius on the 225 / 315 deg pointer rays
DIAL_MIN, DIAL_MAX = 135.0, 405.0
TICK_R0, TICK_R1 = 36.5, 42.0        # minor ticks (design px from knob centre)
MAJOR_R0, MAJOR_R1 = 35.5, 45.0
NUM_R = 60.0


def dial_angle_deg(t):
    return DIAL_MIN + (DIAL_MAX - DIAL_MIN) * t


def draw_dials():
    layer = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)

    # labels (engraved, big) — right above the top tick numerals
    for name, cx, cy, vmin, vmax, ticks, unit in KNOBS:
        engrave_text(d, (cx, KNOB_LABEL_Y), name, 14.5, anchor='mm')
        engrave_text(d, (cx, 568), unit, 12.0, anchor='mm')

    # switch labels (engraved) + OFF / ON — right above the OFF / ON labels
    # (design y is down: 225 deg = up-left = OFF, 315 deg = up-right = ON; the white
    #  pointer bar of the live rotary switch sits on these exact rays)
    SWITCHES = [(104, 512, 'BYPASS'), (1172, 512, 'LOW-LATENCY')]
    for cx, cy, name in SWITCHES:
        engrave_text(d, (cx, SWITCH_LABEL_Y), name, 13.5, anchor='mm')
        ox = cx + SWITCH_LABEL_R * math.cos(math.radians(225.0))
        oy = cy + SWITCH_LABEL_R * math.sin(math.radians(225.0))
        nx = cx + SWITCH_LABEL_R * math.cos(math.radians(315.0))
        ny = cy + SWITCH_LABEL_R * math.sin(math.radians(315.0))
        engrave_text(d, (ox, oy), 'OFF', 13.0, anchor='mm')
        engrave_text(d, (nx, ny), 'ON', 13.0, anchor='mm')

    for name, cx, cy, vmin, vmax, ticks, unit in KNOBS:
        # fine black tick ring: 48 minor ticks over the 270 deg sweep
        for i in range(1, 48):
            t = i / 48.0
            a = math.radians(dial_angle_deg(t))
            c, sn = math.cos(a), math.sin(a)
            d.line([((cx + TICK_R0 * c) * S, (cy + TICK_R0 * sn) * S),
                    ((cx + TICK_R1 * c) * S, (cy + TICK_R1 * sn) * S)],
                   fill=(20, 15, 9, 225), width=max(1, int(round(1.15 * S))))
        # major ticks + big engraved numerals (default = RED)
        for v, lab, is_default in ticks:
            t = (v - vmin) / (vmax - vmin)
            a = math.radians(dial_angle_deg(t))
            c, sn = math.cos(a), math.sin(a)
            col = RED_ENGRAVE if is_default else ENGRAVE_DARK
            hl = RED_LIGHT if is_default else ENGRAVE_LIGHT
            d.line([((cx + MAJOR_R0 * c + 0.45) * S, (cy + MAJOR_R0 * sn + 0.95) * S),
                    ((cx + MAJOR_R1 * c + 0.45) * S, (cy + MAJOR_R1 * sn + 0.95) * S)],
                   fill=hl, width=int(round(2.2 * S)))
            d.line([((cx + MAJOR_R0 * c) * S, (cy + MAJOR_R0 * sn) * S),
                    ((cx + MAJOR_R1 * c) * S, (cy + MAJOR_R1 * sn) * S)],
                   fill=col + (255,), width=int(round(2.4 * S)))
            lx, ly = cx + NUM_R * c, cy + NUM_R * sn
            engrave_text(d, (lx, ly), lab, 14.0, fill=col, highlight=hl, anchor='mm')
    return layer


img = Image.alpha_composite(Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), 'RGB').convert('RGBA'),
                            draw_dials()).convert('RGB')
final = img
final.save(OUT, optimize=True)
print('wrote', OUT, final.size)
a = np.asarray(final).astype(np.float32)
mask = a.mean(axis=2) > 110
print('median RGB (metal) :', np.median(a[mask], axis=0))
print('median RGB (whole) :', np.median(a.reshape(-1, 3), axis=0))
