#!/usr/bin/env python3
"""JasonPark Pitch-01 v1.2 — UI preview renderer (mirrors PluginEditor.cpp).

Renders the live editor layer over Resources/panel_bg.png at 2x the 1280 x 600
design grid (2560 x 1200):
  * selector plate values (INPUT TYPE / KEY / SCALE / A4) — bold sans amber LCD
  * the OLED pitch display: detected note + cents needle, scrolling pitch trace
    (amber = detected, green = corrected), target note, shift / latency read-out,
    confidence bar, VOICED lamp
  * the 1-octave PIANO keyboard: 7 white keys (C D E F G A B) + 5 black keys
    (C# D# F# G# A#) overlapping on top; C Major lit (ivory/gold + amber)
  * the FOUR WA-2A style knobs (black bakelite pointer skirt + white line +
    brushed silver centre cap), evenly spaced and symmetric about the panel
    centre (310 / 530 / 750 / 970 design px; no MIX knob — always 100 % wet),
    at the DEFAULT values (50 / 0 / 0 / 0) so the pointers sit exactly on the
    red engraved default numerals
  * the two black bakelite rotary OFF/ON switches (BYPASS = OFF -> pointer on
    the OFF label + red jewel lit, LOW-LATENCY = ON -> pointer on the ON label
    + green LED lit)
  * the red jewel pilot lamp, green LOW-LATENCY LED and Jasonpark autograph

Writes: downloads/jasonpark_pitch01_ui_preview_v3.png (2560 x 1200)
QA crops: tmp/pitch01v3_preview/*
"""
import math
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = '/workspace/scratch/vst3-pitch-01'
BG = os.environ.get('PITCH_BG', ROOT + '/Resources/panel_bg.png')
SIG = ROOT + '/Resources/signature_dark.png'
OUT = os.environ.get('PITCH_OUT', '/workspace/downloads/jasonpark_pitch01_ui_preview_v3.png')
QA = os.environ.get('PITCH_PV_QA', '/workspace/tmp/pitch01v3_preview')

DW, DH = 1280, 600
OUT_SCALE = 2.0
SS = 2
F = OUT_SCALE                  # canvas px per design px (2.0)
CW, CH = int(DW * F), int(DH * F)
CWS, CHS = CW * SS, CH * SS
FS = F * SS

FONT_MONO_BOLD = '/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf'
FONT_SANS = '/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf'
FONT_SANS_BOLD = '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf'

# ---- palette (OLED amber-green phosphor) ----
OLED_AMBER = (255, 190, 92)
OLED_GREEN = (150, 240, 120)
OLED_DIM = (162, 132, 80)
OLED_DARK = (22, 26, 18)

# ---- geometry (design px, shared with PluginEditor.h) ----
SEL_PLATES = [('inputType', 610, 742), ('key', 752, 826), ('scale', 836, 980), ('refPitch', 990, 1106)]
SEL_Y0, SEL_Y1 = 34.0, 82.0

KNOBS = [
    ('retune', 310.0, 480.0, 0.0, 400.0),
    ('humanize', 530.0, 480.0, 0.0, 100.0),
    ('vibrato', 750.0, 480.0, -12.0, 12.0),
    ('formant', 970.0, 480.0, -4.0, 4.0),
]
DIAL_MIN, DIAL_MAX = 135.0, 405.0

# WA-2A knob geometry (design px)
KNOB_BOX = 104.0
KNOB_BODY_R = 34.0
KNOB_NOSE_TIP_R = 43.5
KNOB_NOSE_BASE_R = 22.0
KNOB_CAP_R = 12.0
KNOB_LINE_R0, KNOB_LINE_R1 = 13.5, 41.0
KNOB_LINE_HALF_W = 1.25

# rotary switch geometry (design px)
TOGGLE_BOX = 96.0
SWITCH_BODY_R = 28.0
SWITCH_BAR_HALF_LEN = 23.0
SWITCH_BAR_HALF_TH = 6.0
SWITCH_LINE_HALF_W = 1.15
SWITCH_OFF_DEG, SWITCH_ON_DEG = 225.0, 315.0
BYPASS_TOGGLE = (104.0, 512.0)
LOWLAT_TOGGLE = (1172.0, 512.0)
BYPASS_LAMP = (148.0, 534.0)
LOWLAT_LED = (1124.0, 534.0)

SIG_X, SIG_Y, SIG_W = 428.0, 10.0, 118.0
SIG_H = 118.0 * 301.0 / 512.0

# OLED glass interior
GX0, GY0, GX1, GY1 = 91.5, 101.5, 1188.5, 344.5

# piano keyboard geometry (design px)
KEY_X0, KEY_X1, KEY_Y0, KEY_Y1 = 104.0, 1176.0, 283.0, 339.0
WHITE_GAP = 2.5
NUM_WHITE, NUM_BLACK = 7, 5
WHITE_W = (KEY_X1 - KEY_X0 - WHITE_GAP * (NUM_WHITE - 1)) / NUM_WHITE
BLACK_W = 0.58 * WHITE_W
BLACK_H = 0.62 * (KEY_Y1 - KEY_Y0)
WHITE_PC = [0, 2, 4, 5, 7, 9, 11]
BLACK_PC = [1, 3, 6, 8, 10]
BLACK_AFTER_WHITE = [0, 1, 3, 4, 5]
BLACK_OFFSET = [-0.10, 0.10, -0.10, 0.0, 0.10]
NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B']


def comp_over(dst_rgba, src_rgba_patch, x0, y0):
    h, w = src_rgba_patch.shape[:2]
    H, W = dst_rgba.shape[:2]
    xa, ya = max(0, int(x0)), max(0, int(y0))
    xb, yb = min(W, int(x0) + w), min(H, int(y0) + h)
    if xb <= xa or yb <= ya:
        return
    patch = src_rgba_patch[ya - int(y0):yb - int(y0), xa - int(x0):xb - int(x0)].astype(np.float32)
    base = dst_rgba[ya:yb, xa:xb].astype(np.float32)
    sa = patch[..., 3:4] / 255.0
    da = base[..., 3:4] / 255.0
    oa = sa + da * (1.0 - sa)
    safe = np.where(oa > 1e-6, oa, 1.0)
    rgb = (patch[..., :3] * sa + base[..., :3] * da * (1.0 - sa)) / safe
    dst_rgba[ya:yb, xa:xb, :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    dst_rgba[ya:yb, xa:xb, 3] = np.clip(oa[..., 0] * 255.0, 0, 255).astype(np.uint8)


def rrect_mask(w, h, r):
    img = Image.new('L', (max(1, w * 2), max(1, h * 2)), 0)
    ImageDraw.Draw(img).rounded_rectangle([0, 0, w * 2 - 1, h * 2 - 1], radius=max(0.0, r * 2), fill=255)
    img = img.resize((max(1, w), max(1, h)), Image.LANCZOS)
    return np.asarray(img).astype(np.float32) / 255.0


def fill_rrect(canvas, x, y, w, h, radius, stops, horizontal=False):
    X0, Y0 = int(round(x * F)), int(round(y * F))
    Wp, Hp = int(round(w * F)), int(round(h * F))
    if Wp <= 0 or Hp <= 0:
        return
    t = np.linspace(0, 1, (Wp if horizontal else Hp), dtype=np.float32)
    ts = np.array([s[0] for s in stops], np.float32)
    cols = np.array([s[1] for s in stops], np.float32)
    g = np.stack([np.interp(t, ts, cols[:, c]) for c in range(3)], axis=-1)
    rgb = np.tile(g[None, :, :], (Hp, 1, 1)) if horizontal else np.tile(g[:, None, :], (1, Wp, 1))
    a = rrect_mask(Wp, Hp, radius * F)
    patch = np.dstack([rgb, a * 255.0]).astype(np.float32)
    comp_over(canvas, patch, X0, Y0)


def fill_rrect_alpha(canvas, x, y, w, h, radius, rgb, alpha):
    X0, Y0 = int(round(x * F)), int(round(y * F))
    Wp, Hp = int(round(w * F)), int(round(h * F))
    if Wp <= 0 or Hp <= 0:
        return
    a = rrect_mask(Wp, Hp, radius * F) * alpha
    patch = np.zeros((Hp, Wp, 4), np.float32)
    patch[..., 0], patch[..., 1], patch[..., 2] = rgb
    patch[..., 3] = a * 255.0
    comp_over(canvas, patch, X0, Y0)


def outline_rrect(canvas, x, y, w, h, radius, rgb, alpha, line):
    X0, Y0 = int(round(x * F)), int(round(y * F))
    Wp, Hp = int(round(w * F)), int(round(h * F))
    layer = Image.new('RGBA', (Wp, Hp), (0, 0, 0, 0))
    ImageDraw.Draw(layer).rounded_rectangle([0, 0, Wp - 1, Hp - 1], radius=radius * F,
                                            outline=rgb + (int(alpha * 255),), width=max(1, int(round(line * F))))
    comp_over(canvas, np.asarray(layer).astype(np.float32), X0, Y0)


def text_layer(canvas, items, glow=None):
    """items: list of dict(x, y, text, font, size, fill, anchor). Drawn supersampled with optional phosphor glow."""
    layer = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for it in items:
        font = ImageFont.truetype(it['font'], int(round(it['size'] * FS)))
        d.text((it['x'] * FS, it['y'] * FS), it['text'], font=font, fill=it['fill'] + (it.get('alpha', 255),),
               anchor=it.get('anchor', 'lm'))
    if glow is not None:
        g = layer.filter(ImageFilter.GaussianBlur(glow[1] * FS))
        g = g.resize((CW, CH), Image.LANCZOS)
        garr = np.asarray(g).astype(np.float32)
        garr[..., :3] = np.array(glow[0], np.float32)
        garr[..., 3] = garr[..., 3] * glow[2]
        comp_over(canvas, garr, 0, 0)
    layer = layer.resize((CW, CH), Image.LANCZOS)
    comp_over(canvas, np.asarray(layer).astype(np.float32), 0, 0)


def draw_led(canvas, centre, rgb, r, lit=True):
    cx, cy = centre[0] * F, centre[1] * F
    R = r * F
    if lit:
        gr = R * 3.4
        x0, y0 = int(cx - gr) - 2, int(cy - gr) - 2
        size = int(2 * gr) + 5
        yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
        dd = np.hypot(xx + x0 - cx, yy + y0 - cy) / gr
        a = np.interp(dd, [0.0, 0.32, 0.64, 1.0], [0.58, 0.27, 0.08, 0.0])
        a[dd > 1.0] = 0.0
        p = np.zeros((size, size, 4), np.float32)
        p[..., 0], p[..., 1], p[..., 2] = rgb
        p[..., 3] = a * 255.0
        comp_over(canvas, p, x0, y0)
    rb = R + 1.5 * F
    x0, y0 = int(cx - rb) - 2, int(cy - rb) - 2
    size = int(2 * rb) + 5
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    dx, dy = xx + x0 - cx, yy + y0 - cy
    dist = np.hypot(dx, dy)
    a = np.clip((rb - dist) / 1.2 + 0.5, 0, 1)
    t = np.clip(((dx / rb) * 0.6 + (dy / rb) * 0.7) * 0.5 + 0.5, 0, 1)
    cols = np.array([[240, 234, 223], [164, 155, 139], [74, 67, 58]], np.float32)
    rgbv = np.stack([np.interp(t, [0, 0.45, 1], cols[:, c]) for c in range(3)], axis=-1)
    p = np.zeros((size, size, 4), np.float32)
    p[..., :3] = rgbv
    p[..., 3] = a * 255.0
    comp_over(canvas, p, x0, y0)
    x0, y0 = int(cx - R) - 2, int(cy - R) - 2
    size = int(2 * R) + 5
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    dx, dy = xx + x0 - cx, yy + y0 - cy
    dist = np.hypot(dx, dy)
    a = np.clip((R - dist) / 1.2 + 0.5, 0, 1)
    grgb = np.array(rgb, np.float32)
    if lit:
        stops = np.array([0.0, 0.35, 1.0], np.float32)
        cols = np.array([(255, 255, 230), np.clip(grgb * 1.3 + 30, 0, 255), grgb * 0.28], np.float32)
    else:
        cols = np.array([np.clip(grgb * 0.15, 0, 255), [12, 10, 8]], np.float32)
        stops = np.array([0.0, 1.0], np.float32)
    jc = (-R * 0.35, -R * 0.40)
    rmax = math.hypot(R * 0.65 + R * 0.35, R * 0.70 + R * 0.40)
    tt = np.clip(np.hypot(dx - jc[0], dy - jc[1]) / rmax, 0, 1)
    rgbv = np.stack([np.interp(tt, stops, cols[:, c]) for c in range(3)], axis=-1)
    p = np.zeros((size, size, 4), np.float32)
    p[..., :3] = rgbv
    p[..., 3] = a * 255.0
    comp_over(canvas, p, x0, y0)


def draw_jewel(canvas, centre, rj, lit=True):
    cx, cy = centre[0] * F, centre[1] * F
    rj = rj * F
    R = rj * 1.42
    if lit:
        gr = R * 2.6
        x0, y0 = int(cx - gr) - 2, int(cy - gr) - 2
        size = int(2 * gr) + 5
        yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
        dd = np.hypot(xx + x0 - cx, yy + y0 - cy) / gr
        a = np.interp(dd, [0.0, 0.30, 0.62, 1.0], [0x9a, 0x66, 0x26, 0.0]) / 255.0
        a[dd > 1.0] = 0.0
        p = np.zeros((size, size, 4), np.float32)
        p[..., 0], p[..., 1], p[..., 2] = 255, 96, 56
        p[..., 3] = a * 255.0
        comp_over(canvas, p, x0, y0)
    x0, y0 = int(cx - R - 1) - 2, int(cy - R - 1) - 2
    size = int(2 * (R + 1)) + 5
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    dx, dy = xx + x0 - cx, yy + y0 - cy
    dist = np.hypot(dx, dy)
    a = np.clip((R - dist) / 1.2 + 0.5, 0, 1)
    t = np.clip(((dx / R) * 0.55 + (dy / R) * 0.65) * 0.5 + 0.5, 0, 1)
    cols = np.array([[244, 239, 228], [166, 157, 141], [79, 72, 63]], np.float32)
    rgbv = np.stack([np.interp(t, [0, 0.45, 1], cols[:, c]) for c in range(3)], axis=-1)
    p = np.zeros((size, size, 4), np.float32)
    p[..., :3] = rgbv
    p[..., 3] = a * 255.0
    comp_over(canvas, p, x0, y0)
    x0, y0 = int(cx - rj) - 2, int(cy - rj) - 2
    size = int(2 * rj) + 5
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    dx, dy = xx + x0 - cx, yy + y0 - cy
    dist = np.hypot(dx, dy)
    jc = (-rj * 0.32, -rj * 0.36)
    rmax = math.hypot((0.62 + 0.32) * rj, (0.70 + 0.36) * rj)
    tt = np.clip(np.hypot(dx - jc[0], dy - jc[1]) / rmax, 0, 1)
    if lit:
        stops = [0.0, 0.16, 0.42, 0.78, 1.0]
        cols = np.array([[255, 228, 208], [255, 126, 88], [227, 39, 29], [140, 15, 12], [90, 7, 6]], np.float32)
    else:
        stops = [0.0, 0.30, 0.68, 1.0]
        cols = np.array([[124, 66, 61], [74, 28, 26], [40, 12, 12], [16, 4, 4]], np.float32)
    rgbv = np.stack([np.interp(tt, stops, cols[:, c]) for c in range(3)], axis=-1)
    a = np.clip((rj - dist) / 1.2 + 0.5, 0, 1)
    p = np.zeros((size, size, 4), np.float32)
    p[..., :3] = rgbv
    p[..., 3] = a * 255.0
    comp_over(canvas, p, x0, y0)
    hx, hy = cx - rj * 0.30, cy - rj * 0.36
    rx, ry = rj * 0.75 / 2, rj * 0.45 / 2
    x0, y0 = int(hx - rx) - 2, int(hy - ry) - 2
    sx, sy = int(2 * rx) + 5, int(2 * ry) + 5
    yy, xx = np.mgrid[0:sy, 0:sx].astype(np.float32)
    e = ((xx + x0 - hx) / rx) ** 2 + ((yy + y0 - hy) / ry) ** 2
    a = np.clip((1.0 - e) * 2.4, 0, 1) * (0.72 if lit else 0.28)
    p = np.zeros((sy, sx, 4), np.float32)
    p[..., :3] = 255
    p[..., 3] = a * 255.0
    comp_over(canvas, p, x0, y0)


# ---------------------------------------------------------------------------
# shape helpers for the procedural WA-2A knob and rotary switch patches
# ---------------------------------------------------------------------------
def _interp_stops(t, stops, cols):
    stops = np.asarray(stops, np.float32)
    cols = np.asarray(cols, np.float32)
    out = np.empty(t.shape + (3,), np.float32)
    for c in range(3):
        out[..., c] = np.interp(t, stops, cols[:, c])
    return out


def _radial_gradient(X, Y, cx, cy, radius, stops, cols):
    t = np.clip(np.hypot(X - cx, Y - cy) / radius, 0.0, 1.0)
    return _interp_stops(t, stops, cols)


def _blend_rgb(dst, a, rgb):
    """dst: HxWx3 float; composite rgb (tuple or HxWx3) with alpha a (HxW)."""
    a3 = a[..., None]
    return dst * (1.0 - a3) + np.asarray(rgb, np.float32) * a3


def render_knob_patch(angle_deg):
    """WA-2A style knob (design px local coordinates centred at 0,0), returns RGBA float patch at FS px/design."""
    R = KNOB_BOX * 0.5
    n = int(round(KNOB_BOX * FS))
    xs = (np.arange(n) + 0.5) / FS - R
    ys = (np.arange(n) + 0.5) / FS - R
    X, Y = np.meshgrid(xs, ys)
    rr = np.hypot(X, Y)
    theta = np.arctan2(Y, X)
    rgb = np.zeros((n, n, 3), np.float32)
    alpha = np.zeros((n, n), np.float32)

    # 1) soft drop shadow
    scx, scy = 1.6, 2.4
    sr = KNOB_BODY_R + 4.0
    dd = np.hypot(X - scx, Y - scy) / sr
    sh = np.interp(dd, [0.0, 0.72, 1.0], [0.42, 0.22, 0.0])
    sh[dd > 1.0] = 0.0
    rgb = _blend_rgb(rgb, sh, (0, 0, 0))
    alpha = np.maximum(alpha, sh)

    # 2) dark recessed seat ring
    seat = np.clip((KNOB_BODY_R + 2.4 - rr) / 0.6 + 0.5, 0, 1) * 0.88
    rgb = _blend_rgb(rgb, seat, (15, 13, 11))
    alpha = np.maximum(alpha, seat)

    # 3) black bakelite skirt (radial gradient light top-left)
    skirt = _radial_gradient(X, Y, -0.38 * KNOB_BODY_R, -0.42 * KNOB_BODY_R,
                             KNOB_BODY_R * math.hypot(0.44, 0.56),
                             [0.0, 0.26, 0.55, 0.82, 1.0],
                             [(92, 92, 98), (61, 61, 66), (30, 30, 33), (17, 17, 19), (6, 6, 7)])
    skirt_a = np.clip((KNOB_BODY_R - rr) / 0.6 + 0.5, 0, 1)
    rgb = _blend_rgb(rgb, skirt_a, skirt)
    alpha = np.maximum(alpha, skirt_a)

    # rim light (thin ellipse edge) + upper-left arc
    rim = np.clip(1.0 - np.abs(rr - (KNOB_BODY_R - 0.7)) / 0.45, 0, 1) * 0.16
    rgb = _blend_rgb(rgb, rim, (255, 255, 255))
    arc = np.clip(1.0 - np.abs(rr - (KNOB_BODY_R - 1.6)) / 0.7, 0, 1)
    ang_deg = (np.degrees(theta) + 360.0) % 360.0
    arc_m = arc * np.clip((ang_deg - 190.0) / 4.0, 0, 1) * np.clip((275.0 - ang_deg) / 4.0, 0, 1) * 0.30
    rgb = _blend_rgb(rgb, arc_m, (255, 255, 255))

    # 4) rotating pointer nose (u along pointer, v across)
    ang = math.radians(angle_deg)
    dx, dy = math.cos(ang), math.sin(ang)
    U = X * dx + Y * dy
    V = -X * dy + Y * dx
    # build nose mask with a supersampled PIL polygon (design px -> patch px)
    def to_px(u, v):
        return ((u * dx - v * dy + R) * FS, (u * dy + v * dx + R) * FS)
    bx, hb = KNOB_NOSE_BASE_R, 9.2
    sx_, ht = 38.6, 4.6
    tx = KNOB_NOSE_TIP_R
    pts = [(bx, -hb), (sx_, -ht)]
    for i in range(1, 9):                       # quadratic (sx,-ht) -> ctrl (tx,-ht) -> (tx,0)
        t = i / 8.0
        u = (1 - t) ** 2 * sx_ + 2 * t * (1 - t) * tx + t ** 2 * tx
        v = (1 - t) ** 2 * (-ht) + 2 * t * (1 - t) * (-ht) + t ** 2 * 0.0
        pts.append((u, v))
    for i in range(1, 9):                       # (tx,0) -> ctrl (tx,ht) -> (sx,ht)
        t = i / 8.0
        u = (1 - t) ** 2 * tx + 2 * t * (1 - t) * tx + t ** 2 * sx_
        v = (1 - t) ** 2 * 0.0 + 2 * t * (1 - t) * ht + t ** 2 * ht
        pts.append((u, v))
    pts += [(bx, hb)]
    mask_im = Image.new('L', (n, n), 0)
    ImageDraw.Draw(mask_im).polygon([to_px(u, v) for u, v in pts], fill=255)
    nose_a = np.asarray(mask_im).astype(np.float32) / 255.0
    # shadow copy (offset +1.1, +1.4 design px)
    sh_im = Image.new('L', (n, n), 0)
    ImageDraw.Draw(sh_im).polygon([to_px(u, v) for u, v in pts], fill=255)
    sh_arr = np.asarray(sh_im.transform((n, n), Image.AFFINE,
                                        (1, 0, 1.1 * FS, 0, 1, 1.4 * FS), resample=Image.BILINEAR)).astype(np.float32) / 255.0
    sh_a = sh_arr * 0.34 * (1.0 - nose_a)
    rgb = _blend_rgb(rgb, sh_a, (0, 0, 0))
    # nose gradient: light at (base, -7.5) -> dark at (tip, +6.5)
    p1 = to_px(KNOB_NOSE_BASE_R, -7.5)
    p2 = to_px(KNOB_NOSE_TIP_R, 6.5)
    denom = (p2[0] - p1[0]) ** 2 + (p2[1] - p1[1]) ** 2
    tgrad = np.clip(((np.arange(n)[None, :] - p1[0]) * (p2[0] - p1[0]) +
                     (np.arange(n)[:, None] - p1[1]) * (p2[1] - p1[1])) / denom, 0, 1)
    nose_rgb = _interp_stops(tgrad, [0.0, 0.42, 1.0], [(68, 68, 74), (36, 36, 40), (10, 10, 11)])
    rgb = _blend_rgb(rgb, nose_a, nose_rgb)
    alpha = np.maximum(alpha, nose_a * np.clip(np.maximum(alpha, 0.99), 0, 1))

    # lit edge along the pointer (thin bright line near the upper edge)
    e1 = to_px(KNOB_NOSE_BASE_R + 2.0, -6.2)
    e2 = to_px(KNOB_NOSE_TIP_R - 5.0, -3.2)
    layer = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    ImageDraw.Draw(layer).line([e1, e2], fill=(255, 255, 255, 51), width=max(1, int(round(0.8 * FS))))
    comp_over_patch = np.asarray(layer).astype(np.float32)
    la = comp_over_patch[..., 3] / 255.0
    rgb = _blend_rgb(rgb, la * nose_a, comp_over_patch[..., :3])

    # 5) white indicator line (rounded strip from r0 to r1 along the pointer)
    hw = KNOB_LINE_HALF_W
    def line_mask(offset=(0.0, 0.0)):
        im = Image.new('L', (n, n), 0)
        d = ImageDraw.Draw(im)
        a0 = to_px(KNOB_LINE_R0, -hw)
        b0 = to_px(KNOB_LINE_R1, -hw)
        b1 = to_px(KNOB_LINE_R1, hw)
        a1 = to_px(KNOB_LINE_R0, hw)
        d.polygon([a0, b0, b1, a1], fill=255)
        for r_, v_ in ((KNOB_LINE_R0, -hw), (KNOB_LINE_R0, hw), (KNOB_LINE_R1, -hw), (KNOB_LINE_R1, hw)):
            c = to_px(r_, v_)
            rad = hw * FS
            d.ellipse([c[0] - rad, c[1] - rad, c[0] + rad, c[1] + rad], fill=255)
        arr = np.asarray(im).astype(np.float32) / 255.0
        if offset != (0.0, 0.0):
            shifted = im.transform((n, n), Image.AFFINE, (1, 0, -offset[0] * FS, 0, 1, -offset[1] * FS),
                                   resample=Image.BILINEAR)
            arr = np.asarray(shifted).astype(np.float32) / 255.0
        return arr
    lsh = line_mask((0.6, 0.9)) * 0.55
    rgb = _blend_rgb(rgb, lsh, (0, 0, 0))
    alpha = np.maximum(alpha, lsh)
    lw = line_mask()
    rgb = _blend_rgb(rgb, lw, (244, 241, 230))
    alpha = np.maximum(alpha, lw)

    # 6) brushed silver centre cap
    Rc = KNOB_CAP_R
    cap_dark = np.clip((Rc + 1.1 - rr) / 0.5 + 0.5, 0, 1)
    rgb = _blend_rgb(rgb, cap_dark, (8, 8, 10))
    alpha = np.maximum(alpha, cap_dark)
    cap_a = np.clip((Rc - rr) / 0.35 + 0.5, 0, 1)
    # linear chrome gradient light top-left -> dark bottom-right
    p1c = (-Rc * 0.42, -Rc * 0.46)
    p2c = (Rc * 0.50, Rc * 0.56)
    tg = np.clip(((X - p1c[0]) * (p2c[0] - p1c[0]) + (Y - p1c[1]) * (p2c[1] - p1c[1])) /
                 ((p2c[0] - p1c[0]) ** 2 + (p2c[1] - p1c[1]) ** 2), 0, 1)
    chrome = _interp_stops(tg, [0.0, 0.30, 0.55, 0.80, 1.0],
                           [(251, 251, 248), (214, 214, 209), (171, 171, 166), (124, 124, 120), (98, 98, 95)])
    # brushed streaks: alternating light/dark diagonal lines
    streak_coord = (X * 0.85 + Y * 1.0) / (0.19 * Rc)        # roughly 15 bands across the cap
    band_i = np.round(streak_coord).astype(np.int32)
    band_f = np.clip(1.0 - np.abs(streak_coord - band_i) / 0.16, 0, 1)
    light_band = ((band_i % 2) == 0).astype(np.float32)
    streak = band_f * 0.10 * light_band - band_f * 0.08 * (1 - light_band)
    chrome = chrome * (1.0 + streak[..., None])
    # specular sweep band (rotated rounded rect at -38 deg)
    ba = math.radians(-38.0)
    bu = X * math.cos(ba) + Y * math.sin(ba) + (-Rc * 0.15 * math.cos(ba) - Rc * 0.15 * math.sin(ba))
    bv = -X * math.sin(ba) + Y * math.cos(ba) + (Rc * 0.15 * math.sin(ba) - Rc * 0.15 * math.cos(ba))
    band_m = np.clip((Rc * 0.55 - np.abs(bu)) / 0.4 + 0.5, 0, 1) * np.clip((Rc * 0.16 - np.abs(bv)) / 0.4 + 0.5, 0, 1) * 0.32
    chrome = _blend_rgb(chrome, band_m, (255, 255, 255))
    rgb = _blend_rgb(rgb, cap_a, np.clip(chrome, 0, 255))
    alpha = np.maximum(alpha, cap_a)
    # cap rim dark line + highlight arc
    crim = np.clip(1.0 - np.abs(rr - (Rc - 0.3)) / 0.45, 0, 1) * 0.72 * cap_a
    rgb = _blend_rgb(rgb, crim, (0, 0, 0))
    carc = np.clip(1.0 - np.abs(rr - (Rc - 1.5)) / 0.6, 0, 1) * \
        np.clip((ang_deg - 185.0) / 4.0, 0, 1) * np.clip((280.0 - ang_deg) / 4.0, 0, 1) * 0.55
    rgb = _blend_rgb(rgb, carc, (255, 255, 255))

    patch = np.dstack([np.clip(rgb, 0, 255), np.clip(alpha, 0, 1) * 255.0]).astype(np.float32)
    # downsample FS(4) -> F(2)
    im = Image.fromarray(patch.astype(np.uint8), 'RGBA').resize((int(round(KNOB_BOX * F)), int(round(KNOB_BOX * F))), Image.LANCZOS)
    return np.asarray(im).astype(np.float32)


def paste_centered(canvas, patch_rgba, centre_d):
    w = patch_rgba.shape[1]
    h = patch_rgba.shape[0]
    x0 = centre_d[0] * F - w / 2.0
    y0 = centre_d[1] * F - h / 2.0
    comp_over(canvas, patch_rgba, int(round(x0)), int(round(y0)))


def render_switch_patch(angle_deg):
    """Black bakelite rotary OFF/ON switch patch (design px centred at 0,0)."""
    R = TOGGLE_BOX * 0.5
    n = int(round(TOGGLE_BOX * FS))
    xs = (np.arange(n) + 0.5) / FS - R
    ys = (np.arange(n) + 0.5) / FS - R
    X, Y = np.meshgrid(xs, ys)
    rr = np.hypot(X, Y)
    theta = np.arctan2(Y, X)
    ang_deg = (np.degrees(theta) + 360.0) % 360.0
    rgb = np.zeros((n, n, 3), np.float32)
    alpha = np.zeros((n, n), np.float32)

    scx, scy = 1.5, 2.2
    sr = SWITCH_BODY_R + 4.0
    dd = np.hypot(X - scx, Y - scy) / sr
    sh = np.interp(dd, [0.0, 0.72, 1.0], [0.40, 0.20, 0.0])
    sh[dd > 1.0] = 0.0
    rgb = _blend_rgb(rgb, sh, (0, 0, 0))
    alpha = np.maximum(alpha, sh)

    seat = np.clip((SWITCH_BODY_R + 2.4 - rr) / 0.6 + 0.5, 0, 1) * 0.88
    rgb = _blend_rgb(rgb, seat, (14, 12, 10))
    alpha = np.maximum(alpha, seat)

    body = _radial_gradient(X, Y, -0.38 * SWITCH_BODY_R, -0.42 * SWITCH_BODY_R,
                            SWITCH_BODY_R * math.hypot(0.44, 0.56),
                            [0.0, 0.26, 0.58, 0.84, 1.0],
                            [(86, 86, 91), (57, 57, 62), (28, 28, 31), (16, 16, 18), (6, 6, 7)])
    body_a = np.clip((SWITCH_BODY_R - rr) / 0.6 + 0.5, 0, 1)
    rgb = _blend_rgb(rgb, body_a, body)
    alpha = np.maximum(alpha, body_a)
    rim = np.clip(1.0 - np.abs(rr - (SWITCH_BODY_R - 0.6)) / 0.4, 0, 1) * 0.14
    rgb = _blend_rgb(rgb, rim, (255, 255, 255))

    ang = math.radians(angle_deg)
    dx, dy = math.cos(ang), math.sin(ang)

    def to_px(u, v):
        return ((u * dx - v * dy + R) * FS, (u * dy + v * dx + R) * FS)

    hl, ht = SWITCH_BAR_HALF_LEN, SWITCH_BAR_HALF_TH
    # bar mask: rounded rectangle in (u,v), rotated
    im = Image.new('L', (n, n), 0)
    d = ImageDraw.Draw(im)
    pts = []
    for k in range(0, 13):
        a = -math.pi / 2 + math.pi * k / 12.0
        pts.append((hl - ht + ht * math.cos(a), ht * math.sin(a)))
    for k in range(0, 13):
        a = math.pi / 2 + math.pi * k / 12.0
        pts.append((-hl + ht + ht * math.cos(a), ht * math.sin(a)))
    d.polygon([to_px(u, v) for u, v in pts], fill=255)
    bar_im = Image.new('L', (n, n), 0)
    ImageDraw.Draw(bar_im).polygon([to_px(u, v) for u, v in pts], fill=255)
    bar_sh = bar_im.transform((n, n), Image.AFFINE, (1, 0, -1.0 * FS, 0, 1, -1.6 * FS), resample=Image.BILINEAR)
    sh_a = np.asarray(bar_sh).astype(np.float32) / 255.0 * 0.45
    rgb = _blend_rgb(rgb, sh_a, (0, 0, 0))
    bar_a = np.asarray(bar_im).astype(np.float32) / 255.0
    alpha = np.maximum(alpha, bar_a)

    # bar gradient: light at (hl, -ht) -> dark at (hl, +ht) (screen-linear in local v)
    p1 = to_px(hl, -ht)
    p2 = to_px(hl, ht)
    gx = (np.arange(n)[None, :] - p1[0]) * (p2[0] - p1[0])
    gy = (np.arange(n)[:, None] - p1[1]) * (p2[1] - p1[1])
    tg = np.clip((gx + gy) / ((p2[0] - p1[0]) ** 2 + (p2[1] - p1[1]) ** 2), 0, 1)
    bar_rgb = _interp_stops(tg, [0.0, 0.35, 0.70, 1.0], [(74, 74, 80), (42, 42, 46), (19, 19, 21), (11, 11, 12)])
    rgb = _blend_rgb(rgb, bar_a, bar_rgb)

    # top-edge highlight / bottom-edge shadow of the bar
    lay = Image.new('RGBA', (n, n), (0, 0, 0, 0))
    dl = ImageDraw.Draw(lay)
    dl.line([to_px(hl - 4.0, -ht + 1.1), to_px(-hl + 4.0, -ht + 1.1)], fill=(255, 255, 255, 56), width=max(1, int(round(0.7 * FS))))
    dl.line([to_px(hl - 4.0, ht - 0.8), to_px(-hl + 4.0, ht - 0.8)], fill=(0, 0, 0, 153), width=max(1, int(round(0.8 * FS))))
    la = np.asarray(lay).astype(np.float32)
    lm = (la[..., 3:4] / 255.0) * bar_a[..., None]
    rgb = rgb * (1.0 - lm) + la[..., :3] * lm

    # white indicator line from r=2 to hl-4
    hw = SWITCH_LINE_HALF_W
    im2 = Image.new('L', (n, n), 0)
    d2 = ImageDraw.Draw(im2)
    d2.polygon([to_px(2.0, -hw), to_px(hl - 2.0, -hw), to_px(hl - 2.0, hw), to_px(2.0, hw)], fill=255)
    for r_, v_ in ((2.0, -hw), (2.0, hw), (hl - 2.0, -hw), (hl - 2.0, hw)):
        c = to_px(r_, v_)
        rad = hw * FS
        d2.ellipse([c[0] - rad, c[1] - rad, c[0] + rad, c[1] + rad], fill=255)
    lw = np.asarray(im2).astype(np.float32) / 255.0
    lsh = np.asarray(im2.transform((n, n), Image.AFFINE, (1, 0, -0.5 * FS, 0, 1, -0.8 * FS),
                                   resample=Image.BILINEAR)).astype(np.float32) / 255.0 * 0.55
    rgb = _blend_rgb(rgb, lsh, (0, 0, 0))
    rgb = _blend_rgb(rgb, lw, (244, 241, 230))
    alpha = np.maximum(alpha, lw)

    patch = np.dstack([np.clip(rgb, 0, 255), np.clip(alpha, 0, 1) * 255.0]).astype(np.float32)
    im = Image.fromarray(patch.astype(np.uint8), 'RGBA').resize((int(round(TOGGLE_BOX * F)), int(round(TOGGLE_BOX * F))), Image.LANCZOS)
    return np.asarray(im).astype(np.float32)


# ---------------------------------------------------------------------------
# piano keyboard (mirrors KeyToggle::paintButton)
# ---------------------------------------------------------------------------
def draw_piano(canvas, active_pcs):
    def rrect_fill(x, y, w, h, r, stops):
        fill_rrect(canvas, x, y, w, h, r, stops)

    white_left = []
    # white keys
    for wi, pc in enumerate(WHITE_PC):
        x = KEY_X0 + wi * (WHITE_W + WHITE_GAP)
        white_left.append(x)
        y = KEY_Y0
        w, h = WHITE_W, KEY_Y1 - KEY_Y0
        active = pc in active_pcs
        if active:
            fill_rrect(canvas, x + 0.6, y + 0.4, w - 1.2, h - 0.8, 3.5,
                       [(0.0, (255, 246, 221)), (0.40, (248, 220, 150)), (0.78, (239, 187, 88)), (1.0, (217, 152, 58))])
            # top gloss
            fill_rrect_alpha(canvas, x + 3.0, y + 1.9, w - 6.0, 5.5, 2.4, (255, 255, 255), 0.48)
            # lower inner highlight
            fill_rrect_alpha(canvas, x + 3.6, y + h - 11.0, w - 7.2, 5.0, 2.0, (255, 249, 232), 0.45)
            outline_rrect(canvas, x + 0.6, y + 0.4, w - 1.2, h - 0.8, 3.5, (110, 74, 20), 1.0, 1.0)
            label_col = (51, 33, 10)
        else:
            fill_rrect(canvas, x + 0.6, y + 0.4, w - 1.2, h - 0.8, 3.5,
                       [(0.0, (46, 53, 64)), (1.0, (23, 27, 33))])
            fill_rrect_alpha(canvas, x + 3.0, y + 1.9, w - 6.0, 4.5, 2.0, (11, 14, 18), 0.55)
            outline_rrect(canvas, x + 0.6, y + 0.4, w - 1.2, h - 0.8, 3.5, (82, 96, 112), 0.9, 0.9)
            label_col = (147, 161, 180)
        kitems.append(dict(x=x + w / 2, y=KEY_Y1 - 12.0, text=NOTE_NAMES[pc], font=FONT_SANS_BOLD,
                           size=16.0, fill=label_col, anchor='mm'))
    # black keys (drawn on top)
    for bi, pc in enumerate(BLACK_PC):
        wi = BLACK_AFTER_WHITE[bi]
        boundary = white_left[wi] + WHITE_W + WHITE_GAP * 0.5
        cx = boundary + BLACK_OFFSET[bi] * WHITE_W
        x = cx - BLACK_W * 0.5
        y = KEY_Y0
        w, h = BLACK_W, BLACK_H
        active = pc in active_pcs
        # shadow on white keys
        fill_rrect_alpha(canvas, x + 1.2, y + 2.2, w, h, 3.2, (0, 0, 0), 0.45)
        if active:
            rrect_fill(x + 0.5, y + 0.3, w - 1.0, h - 0.6, 3.2,
                       [(0.0, (255, 226, 160)), (0.42, (245, 174, 58)), (0.80, (224, 147, 42)), (1.0, (191, 116, 29))])
            outline_rrect(canvas, x + 0.9, y + 0.7, w - 1.8, h - 1.4, 3.0, (255, 246, 216), 0.65, 1.2)
            fill_rrect_alpha(canvas, x + 2.5, y + 1.5, w - 5.0, 3.5, 1.8, (255, 255, 255), 0.42)
            label_col = (43, 25, 5)
        else:
            rrect_fill(x + 0.5, y + 0.3, w - 1.0, h - 0.6, 3.2,
                       [(0.0, (38, 38, 42)), (1.0, (6, 6, 7))])
            outline_rrect(canvas, x + 1.0, y + 0.8, w - 2.0, h - 1.6, 3.0, (255, 255, 255), 0.16, 0.7)
            label_col = (127, 136, 148)
        kitems.append(dict(x=cx, y=y + h / 2 + 0.4, text=NOTE_NAMES[pc], font=FONT_SANS_BOLD,
                           size=10.0, fill=label_col, anchor='mm'))


# ---------------------------------------------------------------------------
# pitch trace history for the preview (smooth synthetic contour, ~0.75 s)
# ---------------------------------------------------------------------------
def make_history(n=384):
    t = np.linspace(0, 1.0, n)
    drift = 9.0 + 4.0 * np.sin(2 * np.pi * 1.1 * t) + 2.0 * np.sin(2 * np.pi * 3.3 * t + 0.8)
    scoop = 14.0 * np.exp(-((t - 0.05) / 0.035) ** 2)
    in_cents = drift + scoop
    out_cents = 0.6 * np.sin(2 * np.pi * 5.2 * t) * 0.8 + 0.3
    return in_cents, out_cents


kitems = []


def render(state):
    kitems.clear()
    bg = Image.open(BG).convert('RGB').resize((CW, CH), Image.LANCZOS)
    canvas = np.dstack([np.asarray(bg), np.full((CH, CW), 255, np.uint8)]).astype(np.uint8)
    canvas[..., 3] = 255

    # ---- autograph (signature_dark.png) ----
    sig = Image.open(SIG).convert('RGBA')
    sw, sh = int(round(SIG_W * F)), int(round(SIG_H * F))
    sig_r = np.asarray(sig.resize((sw, sh), Image.LANCZOS)).astype(np.float32)
    comp_over(canvas, sig_r, int(round(SIG_X * F)), int(round(SIG_Y * F)))

    # ---- selector plate values ----
    items = []
    for key, x0, x1 in SEL_PLATES:
        items.append(dict(x=(x0 + x1) / 2, y=(SEL_Y0 + SEL_Y1) / 2 + 0.6, text=state['sel'][key],
                          font=FONT_SANS_BOLD, size=17.0, fill=OLED_AMBER, anchor='mm'))
    text_layer(canvas, items, glow=(OLED_AMBER, 1.0, 0.30))

    # ---- OLED display ----
    fill_rrect(canvas, GX0 + 4, GY0 + 4, GX1 - GX0 - 8, GY1 - GY0 - 8, 8.0,
               [(0.0, (26, 30, 20)), (0.5, (18, 22, 15)), (1.0, (10, 13, 9))])
    items = []
    items.append(dict(x=110, y=124, text='DETECTED', font=FONT_SANS_BOLD, size=9.4, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=108, y=168, text=state['detected'], font=FONT_MONO_BOLD, size=50, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=250, y=166, text=state['centsText'], font=FONT_MONO_BOLD, size=25, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=330, y=170, text='¢', font=FONT_SANS_BOLD, size=15, fill=OLED_AMBER, anchor='lm'))

    bar_x0, bar_x1, bar_y, bar_h = 110.0, 336.0, 214.0, 9.0
    fill_rrect(canvas, bar_x0, bar_y, bar_x1 - bar_x0, bar_h, 4.0,
               [(0.0, (44, 38, 24)), (1.0, (30, 26, 16))])
    outline_rrect(canvas, bar_x0, bar_y, bar_x1 - bar_x0, bar_h, 4.0, (120, 96, 52), 0.55, 0.7)
    cx_bar = 0.5 * (bar_x0 + bar_x1)
    for frac in (0.0, 0.5, 1.0):
        tx = bar_x0 + frac * (bar_x1 - bar_x0)
        fill_rrect_alpha(canvas, tx - 0.5, bar_y - 2.0, 1.0, bar_h + 4.0, 0.4, OLED_DIM, 0.8)
    needle_x = cx_bar + max(-1.0, min(1.0, state['cents'] / 50.0)) * (bar_x1 - bar_x0) * 0.5 * 0.96
    l = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    ImageDraw.Draw(l).polygon([(needle_x * FS, (bar_y - 7.0) * FS), ((needle_x + 3.2) * FS, (bar_y + 1.5) * FS), ((needle_x - 3.2) * FS, (bar_y + 1.5) * FS)],
                              fill=(255, 214, 120, 255))
    ImageDraw.Draw(l).polygon([(needle_x * FS, (bar_y + bar_h + 7.0) * FS), ((needle_x + 3.2) * FS, (bar_y + bar_h - 1.5) * FS), ((needle_x - 3.2) * FS, (bar_y + bar_h - 1.5) * FS)],
                              fill=(255, 214, 120, 255))
    comp_over(canvas, np.asarray(l.resize((CW, CH), Image.LANCZOS)).astype(np.float32), 0, 0)
    items.append(dict(x=bar_x0, y=bar_y + bar_h + 10.5, text='-50', font=FONT_SANS, size=7.8, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=cx_bar, y=bar_y + bar_h + 10.5, text='0', font=FONT_SANS, size=7.8, fill=OLED_DIM, anchor='mm'))
    items.append(dict(x=bar_x1 + 4.0, y=bar_y + bar_h + 10.5, text='+50', font=FONT_SANS, size=7.8, fill=OLED_DIM, anchor='rm'))

    # target note + IN TUNE pill
    items.append(dict(x=110, y=246, text='TARGET', font=FONT_SANS_BOLD, size=9.4, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=108, y=267, text=state['target'], font=FONT_MONO_BOLD, size=23, fill=OLED_GREEN, anchor='lm'))
    pill_x, pill_y, pill_w, pill_h = 196.0, 254.0, 78.0, 18.0
    fill_rrect(canvas, pill_x, pill_y, pill_w, pill_h, 9.0, [(0.0, (40, 74, 30)), (1.0, (24, 46, 18))])
    outline_rrect(canvas, pill_x, pill_y, pill_w, pill_h, 9.0, OLED_GREEN, 0.7, 0.8)
    items.append(dict(x=pill_x + pill_w / 2 + 6.0, y=pill_y + pill_h / 2 + 0.4, text='IN TUNE', font=FONT_SANS_BOLD,
                      size=8.6, fill=OLED_GREEN, anchor='mm'))
    draw_led(canvas, (pill_x + 12.0, pill_y + pill_h / 2), (0x5c, 0xf0, 0x4e), 2.6, True)

    # ---- pitch trace panel ----
    px0, py0, px1, py1 = 352.0, 118.0, 886.0, 274.0
    fill_rrect(canvas, px0, py0, px1 - px0, py1 - py0, 6.0, [(0.0, (16, 20, 13)), (1.0, (9, 12, 8))])
    outline_rrect(canvas, px0, py0, px1 - px0, py1 - py0, 6.0, (150, 120, 62), 0.45, 0.7)
    cy_mid = 200.0
    half = 52.0
    for cval, lab in ((50, '+50'), (25, ''), (0, '0'), (-25, ''), (-50, '-50')):
        gy = cy_mid - cval / 50.0 * half
        a = 0.55 if cval == 0 else 0.22
        fill_rrect_alpha(canvas, px0 + 26 - 4, gy - 0.35, (px1 - px0) - 34 + 8, 0.7, 0.2, (170, 140, 80), a)
        if lab:
            items.append(dict(x=px0 + 6, y=gy, text=lab, font=FONT_SANS, size=7.8, fill=OLED_DIM, anchor='lm'))
    for k in range(1, 8):
        gx = px0 + 26 + k * ((px1 - px0) - 34) / 8.0
        fill_rrect_alpha(canvas, gx - 0.3, py0 + 8, 0.6, py1 - py0 - 16, 0.2, (170, 140, 80), 0.14)
    items.append(dict(x=px0 + 30, y=py0 + 12, text='PITCH TRACE', font=FONT_SANS_BOLD, size=8.8, fill=OLED_DIM, anchor='lm'))
    draw_led(canvas, (px1 - 74.0, py0 + 12.0), (255, 190, 92), 2.4, True)
    draw_led(canvas, (px1 - 34.0, py0 + 12.0), (150, 240, 120), 2.4, True)
    items.append(dict(x=px1 - 68.0, y=py0 + 12.5, text='in', font=FONT_SANS, size=8.0, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=px1 - 28.0, y=py0 + 12.5, text='out', font=FONT_SANS, size=8.0, fill=OLED_DIM, anchor='lm'))

    in_c, out_c = state['trace']
    n = len(in_c)
    gx_l, gx_r = 378.0, 878.0

    def trace_pts(vals):
        pts = []
        for i in range(n):
            x = gx_l + (gx_r - gx_l) * i / (n - 1)
            y = cy_mid - max(-50.0, min(50.0, vals[i])) / 50.0 * half
            pts.append((x * FS, y * FS))
        return pts

    layer = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.line(trace_pts(in_c), fill=(255, 190, 92, 235), width=max(1, int(1.3 * FS)), joint='curve')
    d.line(trace_pts(out_c), fill=(150, 240, 120, 255), width=max(1, int(1.3 * FS)), joint='curve')
    gl = layer.filter(ImageFilter.GaussianBlur(1.1 * FS)).resize((CW, CH), Image.LANCZOS)
    glow = np.asarray(gl).astype(np.float32)
    glow[..., 3] *= 0.45
    comp_over(canvas, glow, 0, 0)
    comp_over(canvas, np.asarray(layer.resize((CW, CH), Image.LANCZOS)).astype(np.float32), 0, 0)
    for vals, col in ((in_c, (255, 214, 130)), (out_c, (200, 255, 170))):
        ex = gx_r * F
        ey = (cy_mid - max(-50.0, min(50.0, vals[-1])) / 50.0 * half) * F
        rr = 2.2 * F
        dd = np.zeros((int(2 * rr) + 5, int(2 * rr) + 5, 4), np.float32)
        yy, xx = np.mgrid[0:dd.shape[0], 0:dd.shape[1]].astype(np.float32)
        dist = np.hypot(xx - dd.shape[1] / 2 + 0.5, yy - dd.shape[0] / 2 + 0.5)
        dd[..., 0], dd[..., 1], dd[..., 2] = col
        dd[..., 3] = np.clip((rr - dist) / 1.5 + 0.5, 0, 1) * 255
        comp_over(canvas, dd, int(ex - dd.shape[1] / 2), int(ey - dd.shape[0] / 2))

    # ---- right block ----
    rx = 902.0
    items.append(dict(x=rx, y=124, text='TARGET NOTE', font=FONT_SANS_BOLD, size=9.4, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=rx - 2, y=168, text=state['target'], font=FONT_MONO_BOLD, size=40, fill=OLED_GREEN, anchor='lm'))
    items.append(dict(x=rx, y=201, text=state['shiftText'], font=FONT_MONO_BOLD, size=13.2, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=rx, y=222, text=state['latencyText'], font=FONT_MONO_BOLD, size=13.2, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=rx, y=243, text=state['hzText'], font=FONT_MONO_BOLD, size=13.2, fill=OLED_AMBER, anchor='lm'))
    cb_x, cb_y, cb_w, cb_h = rx + 44.0, 258.0, 226.0, 9.0
    fill_rrect(canvas, cb_x, cb_y, cb_w, cb_h, 4.0, [(0.0, (44, 38, 24)), (1.0, (30, 26, 16))])
    fill_rrect(canvas, cb_x + 1, cb_y + 1, (cb_w - 2) * state['conf'], cb_h - 2, 3.5,
               [(0.0, (255, 214, 120)), (1.0, (210, 140, 50))])
    items.append(dict(x=rx, y=262.5, text='CONF', font=FONT_SANS_BOLD, size=8.8, fill=OLED_DIM, anchor='lm'))
    draw_led(canvas, (1156.0, 126.0), (0x5c, 0xf0, 0x4e), 3.4, True)
    items.append(dict(x=1146.0, y=126.5, text='VOICED', font=FONT_SANS_BOLD, size=8.8, fill=OLED_DIM, anchor='rm'))

    text_layer(canvas, items, glow=((255, 200, 110), 0.8, 0.28))

    # ---- piano keyboard ----
    draw_piano(canvas, state['activeKeys'])
    text_layer(canvas, kitems)

    # ---- WA-2A knobs at the current values ----
    for name, cx, cy, vmin, vmax in KNOBS:
        v = state['knob_values'][name]
        t = min(1.0, max(0.0, (v - vmin) / (vmax - vmin)))
        ang = DIAL_MIN + (DIAL_MAX - DIAL_MIN) * t
        paste_centered(canvas, render_knob_patch(ang), (cx, cy))

    # ---- rotary OFF/ON switches ----
    paste_centered(canvas, render_switch_patch(SWITCH_OFF_DEG if not state['bypassOn'] else SWITCH_ON_DEG), BYPASS_TOGGLE)
    paste_centered(canvas, render_switch_patch(SWITCH_ON_DEG if state['lowLatency'] else SWITCH_OFF_DEG), LOWLAT_TOGGLE)

    # ---- lamps ----
    draw_jewel(canvas, BYPASS_LAMP, 8.6, lit=not state['bypassOn'])
    draw_led(canvas, LOWLAT_LED, (0x5c, 0xf0, 0x4e), 6.4, lit=state['lowLatency'])

    out = Image.fromarray(canvas[..., :3], 'RGB')
    out = out.resize((int(DW * OUT_SCALE), int(DH * OUT_SCALE)), Image.LANCZOS)
    return out


if __name__ == '__main__':
    os.makedirs('/workspace/downloads', exist_ok=True)
    os.makedirs(QA, exist_ok=True)
    in_c, out_c = make_history()
    state = dict(
        sel={'inputType': 'Alto\u00b7Tenor', 'key': 'C', 'scale': 'Major', 'refPitch': '440 Hz'},
        detected='A4', cents=12.0, centsText='+12', target='A4',
        shiftText='SHIFT  -12.0 \u00a2', latencyText='LATENCY  11.4 ms / 547', hzText='DETECT 443.0 Hz',
        conf=0.96, trace=(in_c, out_c),
        activeKeys={0, 2, 4, 5, 7, 9, 11},          # C major: C D E F G A B (white keys)
        knob_values={'retune': 50.0, 'humanize': 0.0, 'vibrato': 0.0, 'formant': 0.0},
        bypassOn=False, lowLatency=True,
    )
    img = render(state)
    img.save(OUT, optimize=True)
    print('wrote', OUT, img.size)

    def crop(name, x0, y0, x1, y1, scale=1.0):
        c = img.crop((int(x0 * 2), int(y0 * 2), int(x1 * 2), int(y1 * 2)))
        if scale != 1.0:
            c = c.resize((int(c.width * scale), int(c.height * scale)), Image.LANCZOS)
        c.save(os.path.join(QA, name))

    crop('pv_full_small.png', 0, 0, 1280, 600, 0.75)
    crop('pv_top.png', 0, 0, 1280, 110)
    crop('pv_oled_left.png', 86, 96, 520, 350, 1.2)
    crop('pv_oled_right.png', 760, 96, 1200, 350, 1.2)
    crop('pv_keys.png', 90, 270, 1200, 350, 1.0)
    crop('pv_knobs_left.png', 60, 340, 660, 600, 1.0)
    crop('pv_knobs_right.png', 620, 340, 1240, 600, 1.0)
    crop('pv_knob.png', 240, 380, 380, 560, 2.0)
    crop('pv_switch_bypass.png', 30, 420, 220, 600, 2.5)
    crop('pv_switch_lowlat.png', 1060, 420, 1250, 600, 2.5)
    print('QA written')
