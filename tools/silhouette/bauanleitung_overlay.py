"""Overlay the human silhouette (silhouette_profile output, metres) on the Koerper_Bauanleitung
surface sheets (orthographic, same scale for both figures).
Usage: silhouette_profile m 0.698 0 > m.txt; silhouette_profile f 0.698 0 > f.txt
       python3 bauanleitung_overlay.py <sheet dir> <dir with m.txt/f.txt>
Writes bau_overlay.png (grey reference only, blue model only, red both) and prints the
silhouette widths at sheet heights."""
import os, sys, numpy as np
from PIL import Image
REF, D = sys.argv[1], sys.argv[2]
HREF = {'Mann': 1.795, 'Frau': 1.675}
def ours(fn):
    L = open(fn).read().split('\n')
    H = float(L[0].split()[1]); L = [l for l in L[1:] if '|' in l]
    fr = np.array([[c == '#' for c in l.split('|')[0]] for l in L])
    sd = np.array([[c == '#' for c in l.split('|')[1]] for l in L])
    return H, fr, sd
def refmask(fn):
    a = np.asarray(Image.open(fn).convert('L')).astype(int)
    return a < 235
outs = []
for who, f in (('Mann', 'm'), ('Frau', 'f')):
    H, fr, sd = ours(f'{D}/{f}.txt')
    rows = []
    for view, om in (('vorne', fr), ('links', sd)):
        rm = refmask(f'{REF}/{who}_3_Oberflaeche_{view}.png')
        ys = np.where(rm.any(1))[0]; top, bot = ys[0], ys[-1]
        px = (bot - top + 1) / HREF[who]                      # reference pixels per metre
        # ours: rows span 1.02 H from the top (y = 1.02 H .. 0), columns 0.004 m
        oy = np.where(om.any(1))[0]
        o = om[oy[0]:oy[-1] + 1]
        hm = (oy[-1] - oy[0] + 1) * 1.02 * H / om.shape[0]      # our silhouette height (m)
        sy = hm * HREF[who] / H * px / o.shape[0]              # scale ours to the sheet's stature
        sx = 0.004 * HREF[who] / H * px
        if view == 'links': o = o[:, ::-1]
        img = Image.fromarray((o * 255).astype(np.uint8)).resize((max(1, int(o.shape[1] * sx)), int(o.shape[0] * sy)), Image.NEAREST)
        oa = np.asarray(img) > 127
        out = np.full(rm.shape + (3,), 255, np.uint8); out[rm] = [170, 170, 170]
        y0 = bot + 1 - oa.shape[0]
        # align the horizontal centres at mid-height (pelvis)
        yr = int(top + 0.45 * (bot - top)); yo = yr - y0
        cr = np.mean(np.where(rm[yr])[0]); co = np.mean(np.where(oa[yo])[0]) if oa[yo].any() else oa.shape[1] / 2
        dx = int(round(cr - co))
        for y in range(oa.shape[0]):
            Y = y0 + y
            if Y < 0 or Y >= rm.shape[0]: continue
            xs = np.where(oa[y])[0] + dx; xs = xs[(xs >= 0) & (xs < rm.shape[1])]
            out[Y, xs] = np.where(rm[Y, xs][:, None], [200, 60, 60], [60, 60, 220])
        rows.append(Image.fromarray(out).resize((576, 768)))
    outs += rows
o = Image.new('RGB', (576 * 4, 768), 'white')
for i, im in enumerate(outs): o.paste(im, (576 * i, 0))
o.save(f'{D}/bau_overlay.png')
