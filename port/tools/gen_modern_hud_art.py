#!/usr/bin/env python3
"""Generates port/src/gs/modern_hud_art.h from port/assets/modern_hud/*.png.

The header holds (1) the four PNGs as byte arrays, loaded at run time by modern_hud_ui.cpp (SDL_LoadPNG_IO, then Ui_Texture, as
ui.cpp does with bars_png.h), and (2) the geometry measured from their alpha channels, in texels of each sprite, so the code
places the portrait, the life capsule and the charge fill exactly where the art has them:

  diamond_frame.png      the character diamonds' frame (metal ring, life-capsule slot in the lower-left band). The portrait
                         opening and the capsule slot are transparent in the sprite; the code draws under it.
  center_arrows.png      the two solid arrows of the selector's centre (also used inside the emblem while it charges).
  emblem_silver_ring.png the charge emblem's frame while it charges (the arrows are not in it).
  emblem_gold.png        the charge emblem when it is full (frame and hollow arrows).

Needs numpy, Pillow, scipy. Run from the repository root:  python3 port/tools/gen_modern_hud_art.py
"""
import math, os, struct, sys
import numpy as np
from PIL import Image
from scipy import ndimage as ndi
from scipy.spatial import ConvexHull

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, '..', 'assets', 'modern_hud'))
OUT = os.path.normpath(os.path.join(HERE, '..', 'src', 'gs', 'modern_hud_art.h'))
POLY_POINTS = 64

def load(name):
    path = os.path.join(ASSETS, name)
    with open(path, 'rb') as f:
        raw = f.read()
    img = Image.open(path).convert('RGBA')
    return raw, np.array(img)

def largest(mask):
    lab, n = ndi.label(mask)
    sizes = ndi.sum(mask, lab, range(1, n + 1))
    return lab == (1 + int(np.argmax(sizes)))

def bbox(mask):
    ys, xs = np.nonzero(mask)
    return xs.min(), xs.max() + 1, ys.min(), ys.max() + 1   # continuous coordinates: pixel i spans [i, i+1]

def hull_polygon(mask, n=POLY_POINTS):
    """convex outline of a mask, n points evenly spaced along it, clockwise on the screen (y down: shoelace > 0)"""
    ys, xs = np.nonzero(mask)
    pts = np.concatenate([np.stack([xs, ys], 1), np.stack([xs + 1, ys], 1), np.stack([xs, ys + 1], 1), np.stack([xs + 1, ys + 1], 1)]).astype(float)
    h = pts[ConvexHull(pts).vertices]
    area = sum(h[i][0] * h[(i + 1) % len(h)][1] - h[(i + 1) % len(h)][0] * h[i][1] for i in range(len(h)))
    if area < 0:
        h = h[::-1]
    seg = np.hypot(*(np.roll(h, -1, 0) - h).T); cum = np.concatenate([[0], np.cumsum(seg)])
    out = []
    for k in range(n):
        d = cum[-1] * k / n; i = int(np.searchsorted(cum, d, 'right') - 1); t = (d - cum[i]) / seg[i]
        a, b = h[i], h[(i + 1) % len(h)]; out.append(a + (b - a) * t)
    return np.array(out)

def c_bytes(name, raw):
    rows = []
    for i in range(0, len(raw), 24):
        rows.append('    ' + ', '.join('0x%02X' % b for b in raw[i:i + 24]) + ',')
    return 'static const unsigned char %s[%d] = {\n%s\n};\n' % (name, len(raw), '\n'.join(rows))

def c_poly(name, pts):
    return 'static const float %s[%d][2] = {\n%s\n};\n' % (name, len(pts), '\n'.join('    {%.2ff, %.2ff},' % (x, y) for x, y in pts))

def main():
    dia_raw, dia = load('diamond_frame.png')
    arr_raw, arr = load('center_arrows.png')
    ring_raw, ring = load('emblem_silver_ring.png')
    gold_raw, gold = load('emblem_gold.png')

    # ---- the character diamond
    solid = dia[..., 3] > 128
    frame = largest(solid)
    holes = ndi.binary_fill_holes(frame) & ~frame
    hl, hn = ndi.label(holes)
    sizes = [(hl == i).sum() for i in range(1, hn + 1)]
    if hn != 2:
        sys.exit('diamond_frame.png: expected 2 enclosed holes (portrait opening, capsule slot), found %d' % hn)
    opening = hl == (1 + int(np.argmax(sizes))); slot = hl == (1 + int(np.argmin(sizes)))
    x0, x1, y0, y1 = bbox(frame); sil_w = x1 - x0; sil_c = ((x0 + x1) / 2, (y0 + y1) / 2)
    ys_o, xs_o = np.nonzero(opening); oc = (xs_o.mean() + 0.5, ys_o.mean() + 0.5)
    ys, xs = np.nonzero(slot); sc = np.array([xs.mean() + 0.5, ys.mean() + 0.5])
    d = np.stack([xs + 0.5 - sc[0], ys + 0.5 - sc[1]], 1); w, v = np.linalg.eigh(np.cov(d.T)); ax = v[:, 1]
    if ax[0] < 0: ax = -ax
    proj = d @ v; slot_len = proj[:, 1].max() - proj[:, 1].min() + 1; slot_thk = proj[:, 0].max() - proj[:, 0].min() + 1
    slot_angle = math.atan2(ax[1], ax[0])
    # The portrait is clipped by a symmetric diamond (that is all ModsUi_PortraitFaceDiamond takes), but the opening is a rotated
    # rectangle (the capsule's band narrows it on one axis). So: the smallest diamond that covers every opening texel with a
    # margin, its centre searched so that it stays inside the frame's silhouette (the ring hides what is past the opening). It
    # also reaches into the capsule slot, which the code covers with the capsule's dark backing drawn over the portrait.
    filled = ndi.binary_fill_holes(frame)
    yy, xx = np.mgrid[0:dia.shape[0], 0:dia.shape[1]]
    best = None
    for cx in np.arange(oc[0] - 8, oc[0] + 8.01, 0.5):
        for cy in np.arange(oc[1] - 8, oc[1] + 8.01, 0.5):
            h = float(np.max(np.abs(xs_o + 0.5 - cx) + np.abs(ys_o + 0.5 - cy))) + 3.0   # covers the opening, 3 texels over
            out = int(((np.abs(xx + 0.5 - cx) + np.abs(yy + 0.5 - cy) <= h) & ~filled).sum())
            if best is None or (out, h) < best[0]:
                best = ((out, h), cx, cy, h)
    (mask_out, _), mask_c, mask_cy, mask_half = best
    if mask_out:
        print('warning: the portrait diamond leaves the frame\'s silhouette by %d texels' % mask_out)

    # ---- the emblem
    gring = largest(gold[..., 3] > 128)
    gx0, gx1, gy0, gy1 = bbox(gring)
    interior = ndi.binary_fill_holes(gring) & ~gring
    iy0, iy1 = bbox(interior)[2:]
    outer = hull_polygon(ndi.binary_dilation(gring, iterations=1))
    inner = hull_polygon(ndi.binary_dilation(interior, iterations=2) & ndi.binary_fill_holes(gring))
    rx0, rx1, ry0, ry1 = bbox(largest(ring[..., 3] > 128))
    if (rx0, rx1, ry0, ry1) != (gx0, gx1, gy0, gy1):
        print('note: silver ring and gold sprite silhouettes differ by', (rx0 - gx0, rx1 - gx1, ry0 - gy0, ry1 - gy1))

    def png_size(raw): return struct.unpack('>II', raw[16:24])
    lines = ['// GENERATED by port/tools/gen_modern_hud_art.py from port/assets/modern_hud/*.png: do not edit by hand.',
             '// The art of the Modern HUD\'s team selector and switch-charge emblem (PNG bytes) and what the code needs of it',
             '// (measured on the sprites, in texels of each one). See modern_hud_ui.cpp.',
             '#ifndef PORT_MODERN_HUD_ART_H', '#define PORT_MODERN_HUD_ART_H', '',
             c_bytes('kHudDiamondPng', dia_raw), c_bytes('kHudArrowsPng', arr_raw),
             c_bytes('kHudEmblemRingPng', ring_raw), c_bytes('kHudEmblemGoldPng', gold_raw),
             'namespace hudart {',
             '// character diamond (diamond_frame.png, %dx%d)' % dia.shape[1::-1],
             'static const float kDiaTex = %d.0f;' % dia.shape[0],
             'static const float kDiaSilW = %.2ff;      // the frame\'s width' % sil_w,
             'static const float kDiaSilX = %.2ff, kDiaSilY = %.2ff; // its centre' % sil_c,
             'static const float kDiaOpenX = %.2ff, kDiaOpenY = %.2ff; // the portrait opening\'s centre' % oc,
             'static const float kDiaMaskX = %.2ff, kDiaMaskY = %.2ff, kDiaMaskHalf = %.2ff; // the portrait\'s diamond clip: centre, half the diagonal' % (mask_c, mask_cy, mask_half),
             'static const float kDiaSlotX = %.2ff, kDiaSlotY = %.2ff; // the life capsule\'s slot: centre' % tuple(sc),
             'static const float kDiaSlotLen = %.2ff, kDiaSlotThk = %.2ff, kDiaSlotAngle = %.6ff; // length, thickness, angle (radians, y down)' % (slot_len, slot_thk, slot_angle),
             '// centre arrows (center_arrows.png, %dx%d), the same scale as the diamond sprite' % png_size(arr_raw),
             'static const float kArrowsW = %d.0f, kArrowsH = %d.0f;' % png_size(arr_raw),
             '// switch-charge emblem (emblem_gold.png and emblem_silver_ring.png, %dx%d)' % gold.shape[1::-1],
             'static const float kEmbTex = %d.0f;' % gold.shape[0],
             'static const float kEmbSilW = %.2ff;' % (gx1 - gx0),
             'static const float kEmbSilX = %.2ff, kEmbSilY = %.2ff;' % ((gx0 + gx1) / 2, (gy0 + gy1) / 2),
             'static const float kEmbInTop = %.2ff, kEmbInBottom = %.2ff; // the opening\'s top and bottom: the fill\'s 0 %% and 100 %%' % (iy0, iy1),
             '// convex outlines, clockwise on the screen: the opening (a little over it, the ring covers it) and the whole frame',
             c_poly('kEmbInner', inner), c_poly('kEmbOuter', outer),
             'static const int kEmbPoints = %d;' % POLY_POINTS, '}  // namespace hudart', '', '#endif', '']
    with open(OUT, 'w') as f:
        f.write('\n'.join(lines))
    print('wrote', OUT)
    print('diamond: silhouette %.1f centre (%.2f, %.2f), opening centroid (%.2f, %.2f), portrait diamond centre (%.2f, %.2f) half %.1f' % (sil_w, *sil_c, *oc, mask_c, mask_cy, mask_half))
    print('slot: centre (%.2f, %.2f) len %.1f thk %.1f angle %.4f' % (*sc, slot_len, slot_thk, slot_angle))
    print('emblem: silhouette %.1f centre (%.2f, %.2f) interior y %.0f..%.0f' % (gx1 - gx0, (gx0 + gx1) / 2, (gy0 + gy1) / 2, iy0, iy1))

main()