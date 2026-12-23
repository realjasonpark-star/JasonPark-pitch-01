#!/usr/bin/env python3
"""JasonPark Pitch-01 — UI preview renderer (mirrors PluginEditor.cpp).

Renders the live editor layer over Resources/panel_bg.png at 2x the 1280 x 600
design grid (2560 x 1200):
  * selector plate values (INPUT TYPE / KEY / SCALE / A4)
  * the OLED pitch display: detected note + cents needle, scrolling pitch trace
    (amber = detected, green = corrected), target note, shift / latency read-out,
    confidence bar, VOICED lamp
  * the 12-note keyboard toggle (active = amber lit, inactive = dark)
  * the five red knob pointers, the two silver toggle levers, pilot lamp / LED,
    and the Jasonpark script autograph

Writes: downloads/jasonpark_pitch01_ui_preview.png (2560 x 1200)
QA crops: tmp/pitch01_preview/*
"""
import math
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = '/workspace/scratch/vst3-pitch-01'
BG = os.environ.get('PITCH_BG', ROOT + '/Resources/panel_bg.png')
SIG = ROOT + '/Resources/signature_dark.png'
TOGGLE = ROOT + '/Resources/toggle_lever.png'
OUT = os.environ.get('PITCH_OUT', '/workspace/downloads/jasonpark_pitch01_ui_preview.png')
QA = os.environ.get('PITCH_PV_QA', '/workspace/tmp/pitch01_preview')

DW, DH = 1280, 600
OUT_SCALE = 2.0
SS = 2                      # supersampling factor for polygon / line layers
F = OUT_SCALE               # canvas px per design px (2.0)
CW, CH = int(DW * F), int(DH * F)
CWS, CHS = CW * SS, CH * SS     # supersampled layer size
FS = F * SS                     # layer px per design px

FONT_MONO_BOLD = '/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf'
FONT_SANS = '/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf'
FONT_SANS_BOLD = '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf'

# ---- palette (OLED amber-green phosphor) ----
OLED_AMBER = (255, 190, 92)
OLED_GREEN = (150, 240, 120)
OLED_DIM = (150, 118, 66)
OLED_DARK = (22, 26, 18)

# ---- geometry (design px, shared with PluginEditor.h) ----
SEL_PLATES = [('inputType', 610, 742), ('key', 752, 826), ('scale', 836, 980), ('refPitch', 990, 1106)]
SEL_Y0, SEL_Y1 = 34.0, 82.0

KNOBS = [
    ('retune', 236.0, 480.0, 0.0, 400.0, 20.0),
    ('humanize', 436.0, 480.0, 0.0, 100.0, 35.0),
    ('vibrato', 636.0, 480.0, -12.0, 12.0, 0.0),
    ('formant', 836.0, 480.0, -4.0, 4.0, 0.0),
    ('mix', 1036.0, 480.0, 0.0, 100.0, 100.0),
]
DIAL_MIN, DIAL_MAX = 135.0, 405.0
PTR_R1, PTR_R2 = 15.8, 41.0
PTR_HB, PTR_HT = 1.75, 1.0
COLOUR_PTR = {'bright': (232, 72, 58), 'main': (194, 32, 28), 'dark': (124, 16, 14)}

TOGGLE_SIDE = 152.0 * 0.625      # 95 design px sprite
TOGGLE_REST_DEG = -18.0
BYPASS_TOGGLE = (96.0, 512.0)
LOWLAT_TOGGLE = (1184.0, 512.0)
BYPASS_LAMP = (141.0, 530.0)
LOWLAT_LED = (1139.0, 530.0)

SIG_X, SIG_Y, SIG_W = 300.0, 14.0, 112.0
SIG_H = 112.0 * 301.0 / 512.0

# OLED glass interior
GX0, GY0, GX1, GY1 = 91.5, 101.5, 1188.5, 344.5
KEY_Y0, KEY_Y1 = 282.0, 332.0
KEY_X0, KEY_X1 = 104.0, 1176.0
KEY_GAP = 6.0
N_KEYS = 12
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
    """rounded rect with a vertical (default) or horizontal gradient (design coords)."""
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
    """items: list of dict(x, y, text, font, fill, anchor). Drawn supersampled with optional phosphor glow."""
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
    # chrome bezel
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
    # lens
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
    # chrome bezel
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
    # jewel lens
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
    # highlight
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


def draw_pointer(layer_img, cx, cy, angle_deg):
    d = ImageDraw.Draw(layer_img)
    ang = math.radians(angle_deg)
    dx, dy = math.cos(ang), math.sin(ang)
    nx, ny = -dy, dx

    fs = layer_img.size[0] / float(DW)

    def pt(r, side, off=(0.0, 0.0)):
        return ((cx + dx * r + nx * side + off[0]) * fs, (cy + dy * r + ny * side + off[1]) * fs)

    def poly(rA, rB, wA, wB, off=(0.0, 0.0)):
        return [pt(rA, wA, off), pt(rB, wB, off), pt(rB, -wB, off), pt(rA, -wA, off)]

    def circ(r, w, off=(0.0, 0.0), colour=(0, 0, 0, 255)):
        c = pt(r, 0.0, off)
        rad = w * fs
        d.ellipse([c[0] - rad, c[1] - rad, c[0] + rad, c[1] + rad], fill=colour)

    off = (1.1, 1.3)
    d.polygon(poly(PTR_R1, PTR_R2, PTR_HB, PTR_HT, off), fill=(0, 0, 0, 72))
    circ(PTR_R1, PTR_HB, off, (0, 0, 0, 72))
    circ(PTR_R2, PTR_HT, off, (0, 0, 0, 72))

    def quad_alpha(rB, wB, colour, alpha):
        l2 = Image.new('RGBA', layer_img.size, (0, 0, 0, 0))
        d2 = ImageDraw.Draw(l2)
        d2.polygon(poly(PTR_R1, rB, PTR_HB, wB), fill=colour + (alpha,))
        for r, w in ((PTR_R1, PTR_HB), (rB, wB)):
            c = pt(r, 0.0)
            rad = w * fs
            d2.ellipse([c[0] - rad, c[1] - rad, c[0] + rad, c[1] + rad], fill=colour + (alpha,))
        layer_img.alpha_composite(l2)

    quad_alpha(PTR_R2, PTR_HT, COLOUR_PTR['dark'], 255)
    quad_alpha(PTR_R1 + (PTR_R2 - PTR_R1) * 0.72, PTR_HB + (PTR_HT - PTR_HB) * 0.72, COLOUR_PTR['main'], 230)
    quad_alpha(PTR_R1 + (PTR_R2 - PTR_R1) * 0.30, PTR_HB + (PTR_HT - PTR_HB) * 0.30, COLOUR_PTR['bright'], 165)
    d.line([pt(PTR_R1 + 1.4, PTR_HB * 0.35), pt(PTR_R2 - 1.4, PTR_HT * 0.30)], fill=(255, 255, 255, 82),
           width=max(1, int(0.5 * fs)))


def paste_sprite(canvas, sprite_rgba_img, centre, rot_deg=0.0, side_design=None):
    spr = sprite_rgba_img.convert('RGBA')
    if side_design is not None:
        w = int(round(side_design * F))
        spr = spr.resize((w, w), Image.LANCZOS)
    if abs(rot_deg) > 1e-6:
        spr = spr.rotate(-rot_deg, resample=Image.BICUBIC, expand=True)
    x0 = int(round(centre[0] * F - spr.width / 2))
    y0 = int(round(centre[1] * F - spr.height / 2))
    comp_over(canvas, np.asarray(spr).astype(np.float32), x0, y0)


# ---------------------------------------------------------------------------
# pitch trace history for the preview (smooth synthetic contour, ~0.75 s)
# ---------------------------------------------------------------------------
def make_history(n=384):
    t = np.linspace(0, 1.0, n)
    drift = 9.0 + 4.0 * np.sin(2 * np.pi * 1.1 * t) + 2.0 * np.sin(2 * np.pi * 3.3 * t + 0.8)
    # a small scoop at the note start then settled
    scoop = 14.0 * np.exp(-((t - 0.05) / 0.035) ** 2)
    in_cents = drift + scoop
    out_cents = 0.6 * np.sin(2 * np.pi * 5.2 * t) * 0.8 + 0.3
    return in_cents, out_cents


def render(state):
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
        items.append(dict(x=(x0 + x1) / 2, y=(SEL_Y0 + SEL_Y1) / 2 + 0.5, text=state['sel'][key],
                          font=FONT_MONO_BOLD, size=13.5, fill=OLED_AMBER, anchor='mm'))
    text_layer(canvas, items, glow=(OLED_AMBER, 1.0, 0.35))

    # ---- OLED display ----
    # inner panel (very subtle phosphor tint over the dark glass)
    fill_rrect(canvas, GX0 + 4, GY0 + 4, GX1 - GX0 - 8, GY1 - GY0 - 8, 8.0,
               [(0.0, (26, 30, 20)), (0.5, (18, 22, 15)), (1.0, (10, 13, 9))])
    items = []
    # left block: DETECTED note + cents
    items.append(dict(x=110, y=124, text='DETECTED', font=FONT_SANS_BOLD, size=7.6, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=108, y=170, text=state['detected'], font=FONT_MONO_BOLD, size=52, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=250, y=168, text=state['centsText'], font=FONT_MONO_BOLD, size=25, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=330, y=172, text='¢', font=FONT_SANS_BOLD, size=15, fill=OLED_AMBER, anchor='lm'))
    # cents bar
    bar_x0, bar_x1, bar_y, bar_h = 110.0, 336.0, 214.0, 9.0
    fill_rrect(canvas, bar_x0, bar_y, bar_x1 - bar_x0, bar_h, 4.0,
               [(0.0, (44, 38, 24)), (1.0, (30, 26, 16))])
    outline_rrect(canvas, bar_x0, bar_y, bar_x1 - bar_x0, bar_h, 4.0, (120, 96, 52), 0.55, 0.7)
    cx_bar = 0.5 * (bar_x0 + bar_x1)
    for frac, lab in ((0.0, '-50'), (0.5, '0'), (1.0, '+50')):
        tx = bar_x0 + frac * (bar_x1 - bar_x0)
        fill_rrect_alpha(canvas, tx - 0.5, bar_y - 2.0, 1.0, bar_h + 4.0, 0.4, OLED_DIM, 0.8)
    # cents needle (triangle over the bar)
    needle_x = cx_bar + max(-1.0, min(1.0, state['cents'] / 50.0)) * (bar_x1 - bar_x0) * 0.5 * 0.96
    fill_rrect_alpha(canvas, cx_bar - 0.45, bar_y - 1.5, 0.9, bar_h + 3.0, 0.3, OLED_DIM, 0.9)
    nx0, nx1 = needle_x - 3.2, needle_x + 3.2
    l = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    ImageDraw.Draw(l).polygon([(needle_x * FS, (bar_y - 7.0) * FS), (nx1 * FS, (bar_y + 1.5) * FS), (nx0 * FS, (bar_y + 1.5) * FS)],
                              fill=(255, 214, 120, 255))
    ImageDraw.Draw(l).polygon([(needle_x * FS, (bar_y + bar_h + 7.0) * FS), (nx1 * FS, (bar_y + bar_h - 1.5) * FS), (nx0 * FS, (bar_y + bar_h - 1.5) * FS)],
                              fill=(255, 214, 120, 255))
    comp_over(canvas, np.asarray(l.resize((CW, CH), Image.LANCZOS)).astype(np.float32), 0, 0)
    items.append(dict(x=bar_x0, y=bar_y + bar_h + 9.5, text='-50', font=FONT_SANS, size=6.2, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=cx_bar, y=bar_y + bar_h + 9.5, text='0', font=FONT_SANS, size=6.2, fill=OLED_DIM, anchor='mm'))
    items.append(dict(x=bar_x1, y=bar_y + bar_h + 9.5, text='+50', font=FONT_SANS, size=6.2, fill=OLED_DIM, anchor='rm'))

    # target note + IN TUNE pill
    items.append(dict(x=110, y=250, text='TARGET', font=FONT_SANS_BOLD, size=7.6, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=108, y=272, text=state['target'], font=FONT_MONO_BOLD, size=24, fill=OLED_GREEN, anchor='lm'))
    pill_x, pill_y, pill_w, pill_h = 196.0, 258.0, 78.0, 18.0
    fill_rrect(canvas, pill_x, pill_y, pill_w, pill_h, 9.0,
               [(0.0, (40, 74, 30)), (1.0, (24, 46, 18))])
    outline_rrect(canvas, pill_x, pill_y, pill_w, pill_h, 9.0, OLED_GREEN, 0.7, 0.8)
    items.append(dict(x=pill_x + pill_w / 2 + 4, y=pill_y + pill_h / 2 + 0.3, text='IN TUNE', font=FONT_SANS_BOLD,
                      size=7.2, fill=OLED_GREEN, anchor='mm'))
    draw_led(canvas, (pill_x + 11.0, pill_y + pill_h / 2), (0x5c, 0xf0, 0x4e), 2.6, True)

    # ---- pitch trace panel ----
    px0, py0, px1, py1 = 352.0, 118.0, 886.0, 274.0
    fill_rrect(canvas, px0, py0, px1 - px0, py1 - py0, 6.0,
               [(0.0, (16, 20, 13)), (1.0, (9, 12, 8))])
    outline_rrect(canvas, px0, py0, px1 - px0, py1 - py0, 6.0, (150, 120, 62), 0.45, 0.7)
    cy_mid = 0.5 * (py0 + py1) + 4.0
    half = 52.0
    for cval, lab in ((50, '+50'), (25, ''), (0, '0'), (-25, ''), (-50, '-50')):
        gy = cy_mid - cval / 50.0 * half
        a = 0.55 if cval == 0 else 0.22
        fill_rrect_alpha(canvas, px0 + 26, gy - 0.35, (px1 - px0) - 34, 0.7, 0.2, (170, 140, 80), a)
        if lab:
            items.append(dict(x=px0 + 6, y=gy, text=lab, font=FONT_SANS, size=6.2, fill=OLED_DIM, anchor='lm'))
    for k in range(1, 8):
        gx = px0 + 26 + k * ((px1 - px0) - 34) / 8.0
        fill_rrect_alpha(canvas, gx - 0.3, py0 + 8, 0.6, py1 - py0 - 16, 0.2, (170, 140, 80), 0.14)
    items.append(dict(x=px0 + 30, y=py0 + 11, text='PITCH TRACE', font=FONT_SANS_BOLD, size=7.0, fill=OLED_DIM, anchor='lm'))
    # legend: amber = detected input, green = corrected output
    draw_led(canvas, (px1 - 74.0, py0 + 11.0), (255, 190, 92), 2.2, True)
    draw_led(canvas, (px1 - 34.0, py0 + 11.0), (150, 240, 120), 2.2, True)
    items.append(dict(x=px1 - 69.0, y=py0 + 11.5, text='in', font=FONT_SANS, size=6.6, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=px1 - 29.0, y=py0 + 11.5, text='out', font=FONT_SANS, size=6.6, fill=OLED_DIM, anchor='lm'))

    # traces
    in_c, out_c = state['trace']
    n = len(in_c)
    gx_l, gx_r = px0 + 26.0, px1 - 8.0

    def trace_pts(vals):
        pts = []
        for i in range(n):
            x = gx_l + (gx_r - gx_l) * i / (n - 1)
            y = cy_mid - max(-50.0, min(50.0, vals[i])) / 50.0 * half
            pts.append((x * FS, y * FS))
        return pts

    layer = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    # amber (detected input) then green (corrected output) on top
    d.line(trace_pts(in_c), fill=(255, 190, 92, 235), width=max(1, int(1.35 * FS)), joint='curve')
    d.line(trace_pts(out_c), fill=(150, 240, 120, 255), width=max(1, int(1.35 * FS)), joint='curve')
    gl = layer.filter(ImageFilter.GaussianBlur(1.1 * FS)).resize((CW, CH), Image.LANCZOS)
    glow = np.asarray(gl).astype(np.float32)
    glow[..., 3] *= 0.45
    comp_over(canvas, glow, 0, 0)
    comp_over(canvas, np.asarray(layer.resize((CW, CH), Image.LANCZOS)).astype(np.float32), 0, 0)
    # dots at the live end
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
    items.append(dict(x=rx, y=124, text='TARGET NOTE', font=FONT_SANS_BOLD, size=7.6, fill=OLED_DIM, anchor='lm'))
    items.append(dict(x=rx - 2, y=168, text=state['target'], font=FONT_MONO_BOLD, size=40, fill=OLED_GREEN, anchor='lm'))
    items.append(dict(x=rx, y=202, text=state['shiftText'], font=FONT_MONO_BOLD, size=11.5, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=rx, y=220, text=state['latencyText'], font=FONT_MONO_BOLD, size=11.5, fill=OLED_AMBER, anchor='lm'))
    items.append(dict(x=rx, y=238, text=state['hzText'], font=FONT_MONO_BOLD, size=11.5, fill=OLED_AMBER, anchor='lm'))
    # confidence bar
    cb_x, cb_y, cb_w, cb_h = rx + 44.0, 254.0, 226.0, 9.0
    fill_rrect(canvas, cb_x, cb_y, cb_w, cb_h, 4.0, [(0.0, (44, 38, 24)), (1.0, (30, 26, 16))])
    fill_rrect(canvas, cb_x + 1, cb_y + 1, (cb_w - 2) * state['conf'], cb_h - 2, 3.5,
               [(0.0, (255, 214, 120)), (1.0, (210, 140, 50))])
    items.append(dict(x=rx, y=258.5, text='CONF', font=FONT_SANS_BOLD, size=7.2, fill=OLED_DIM, anchor='lm'))
    # VOICED lamp
    draw_led(canvas, (1156.0, 126.0), (0x5c, 0xf0, 0x4e), 3.4, True)
    items.append(dict(x=1146.0, y=126.5, text='VOICED', font=FONT_SANS_BOLD, size=7.0, fill=OLED_DIM, anchor='rm'))

    text_layer(canvas, items, glow=((255, 200, 110), 0.8, 0.30))

    # ---- 12-note keyboard ----
    kw = (KEY_X1 - KEY_X0 - KEY_GAP * (N_KEYS - 1)) / N_KEYS
    for i in range(N_KEYS):
        kx = KEY_X0 + i * (kw + KEY_GAP)
        active = i in state['activeKeys']
        if active:
            fill_rrect(canvas, kx, KEY_Y0, kw, KEY_Y1 - KEY_Y0, 4.5,
                       [(0.0, (255, 206, 104)), (0.45, (242, 168, 62)), (1.0, (188, 112, 34))])
            fill_rrect_alpha(canvas, kx + 2.0, KEY_Y0 + 1.5, kw - 4.0, 7.0, 3.0, (255, 240, 200), 0.38)
            outline_rrect(canvas, kx, KEY_Y0, kw, KEY_Y1 - KEY_Y0, 4.5, (90, 54, 14), 0.9, 0.8)
        else:
            fill_rrect(canvas, kx, KEY_Y0, kw, KEY_Y1 - KEY_Y0, 4.5,
                       [(0.0, (46, 40, 26)), (1.0, (26, 22, 14))])
            outline_rrect(canvas, kx, KEY_Y0, kw, KEY_Y1 - KEY_Y0, 4.5, (120, 96, 52), 0.5, 0.7)
    kitems = []
    for i in range(N_KEYS):
        kx = KEY_X0 + i * (kw + KEY_GAP)
        active = i in state['activeKeys']
        name = NOTE_NAMES[i]
        col = (38, 22, 6) if active else (128, 106, 68)
        size = 15.0 if len(name) == 1 else 11.5
        kitems.append(dict(x=kx + kw / 2, y=(KEY_Y0 + KEY_Y1) / 2 + 0.5, text=name, font=FONT_MONO_BOLD,
                           size=size, fill=col, anchor='mm'))
    text_layer(canvas, kitems)

    # ---- knob pointers ----
    ptr_layer = Image.new('RGBA', (CWS, CHS), (0, 0, 0, 0))
    for name, cx, cy, vmin, vmax, val in KNOBS:
        v = state['knob_values'][name]
        t = min(1.0, max(0.0, (v - vmin) / (vmax - vmin)))
        draw_pointer(ptr_layer, cx, cy, DIAL_MIN + (DIAL_MAX - DIAL_MIN) * t)
    ptr_layer = ptr_layer.resize((CW, CH), Image.LANCZOS)
    comp_over(canvas, np.asarray(ptr_layer).astype(np.float32), 0, 0)

    # ---- toggle levers + lamps ----
    tog = Image.open(TOGGLE).convert('RGBA')
    paste_sprite(canvas, tog, BYPASS_TOGGLE, rot_deg=TOGGLE_REST_DEG + (0.0 if state['bypassActive'] else 180.0),
                 side_design=TOGGLE_SIDE)
    paste_sprite(canvas, tog, LOWLAT_TOGGLE, rot_deg=TOGGLE_REST_DEG + (0.0 if state['lowLatency'] else 180.0),
                 side_design=TOGGLE_SIDE)
    draw_jewel(canvas, BYPASS_LAMP, 8.6, lit=state['bypassActive'])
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
        activeKeys={0, 2, 4, 5, 7, 9, 11},          # C major: C D E F G A B
        knob_values={'retune': 20.0, 'humanize': 35.0, 'vibrato': 0.0, 'formant': 0.0, 'mix': 100.0},
        bypassActive=True, lowLatency=True,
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
    crop('pv_keys.png', 90, 270, 1200, 345, 1.0)
    crop('pv_knobs_left.png', 40, 360, 660, 600, 1.0)
    crop('pv_knobs_right.png', 620, 360, 1240, 600, 1.0)
    print('QA written')
