"""Voxel target body from the "Koerper_Bauanleitung" sheet + comparison with voxel_body output.

Target = visual hull: intersection of the extruded silhouettes of the orthographic views
vorne (x,y), links (z,y) and schraeg (45 deg, (x - z)/sqrt2, y), same grid as voxel_body
(1 cm, x [-0.6,0.6), y [0,1.84), z [-0.3,0.3)). The trunk is then tightened with the JSON
cross sections (rumpf_profil: superellipse, exponent 2.3 - the JSON has precedence).

Usage: python3 voxel_hull.py <sheet dir> <Mann|Frau> <ours.bin> <out prefix>
Prints IoU, volumes, per-region volume and the worst height bands; writes <prefix>_*.png
(front/side/top-down slice comparisons: grey target only, blue ours only, red both)."""
import json, os, sys
import numpy as np
from PIL import Image

NX, NY, NZ, VS, X0, Z0 = 120, 184, 60, 0.01, -0.6, -0.3
HREF = {'Mann': 1.795, 'Frau': 1.675}


def mask(fn):
    return np.asarray(Image.open(fn).convert('L')).astype(int) < 235


def target(ref, who):
    fr = mask(f'{ref}/{who}_3_Oberflaeche_vorne.png')
    sd = mask(f'{ref}/{who}_3_Oberflaeche_links.png')
    ob = mask(f'{ref}/{who}_3_Oberflaeche_schraeg.png')
    ys = np.where(fr.any(1))[0]
    top, bot = ys[0], ys[-1]
    ppm = (bot - top + 1) / HREF[who]                 # pixels per metre (all views share it)
    cx = fr.shape[1] / 2.0                            # origin column = image centre
    xs = X0 + (np.arange(NX) + 0.5) * VS
    zs = Z0 + (np.arange(NZ) + 0.5) * VS
    yv = (np.arange(NY) + 0.5) * VS
    row = np.clip(np.round(bot + 0.5 - yv * ppm).astype(int), 0, fr.shape[0] - 1)

    def sample(m, u):  # u (metres, image right) -> column
        c = np.round(cx + u * ppm - 0.5).astype(int)
        ok = (c >= 0) & (c < m.shape[1])
        return c.clip(0, m.shape[1] - 1), ok

    X, Z = np.meshgrid(xs, zs)                         # (NZ, NX)
    occ = np.zeros((NY, NZ, NX), bool)
    cf, okf = sample(fr, X)                            # front: image right = +x
    cs, oks = sample(sd, -Z)                           # left view: front (+z) to image left
    co, oko = sample(ob, (X - Z) / np.sqrt(2.0))       # 45 deg between front and left
    for j in range(NY):
        r = row[j]
        occ[j] = fr[r][cf] & okf & sd[r][cs] & oks & ob[r][co] & oko
    return occ, ppm


def trunk_tighten(occ, ref, who):
    """Inside the trunk rows: keep only the superellipse of the JSON cross section."""
    prof = json.load(open(f'{ref}/Koerper_Masse.json'))['figuren'][who]['rumpf_profil']
    ys = np.array([q['y'] for q in prof]); hw = np.array([q['halbe_breite'] for q in prof])
    hd = np.array([q['halbe_tiefe'] for q in prof])
    zc = np.array([q.get('mitte_z', 0.0) for q in prof])
    o = np.argsort(ys); ys, hw, hd, zc = ys[o], hw[o], hd[o], zc[o]
    xs = X0 + (np.arange(NX) + 0.5) * VS
    zs = Z0 + (np.arange(NZ) + 0.5) * VS
    X, Z = np.meshgrid(xs, zs)
    # only between the widest hip row and the widest chest row: above, the shoulders/deltoids
    # and below, the thighs are not part of the trunk cross section
    lo = ys[ys < 1.0][np.argmax(hw[ys < 1.0])]
    hi = ys[(ys > 1.0) & (ys < 0.8 * HREF[who])][np.argmax(hw[(ys > 1.0) & (ys < 0.8 * HREF[who])])]
    for j in range(NY):
        y = (j + 0.5) * VS
        if y < lo or y > hi:
            continue
        a, b, c = np.interp(y, ys, hw), np.interp(y, ys, hd), np.interp(y, ys, zc)
        inside = (np.abs(X) / a) ** 2.3 + (np.abs(Z - c) / b) ** 2.3 <= 1.0
        # only the trunk column is tightened; the arms beside it stay from the hull
        col = np.abs(X) <= a + 0.02
        occ[j] = np.where(col, occ[j] & inside, occ[j])
    return occ


def fill_holes(o):
    """Bone holes of the skin SDF: fill per y slice everything not reachable from the border."""
    out = o.copy()
    for j in range(o.shape[0]):
        s = o[j]
        if not s.any():
            continue
        ext = np.zeros_like(s)
        ext[0, :] |= ~s[0, :]; ext[-1, :] |= ~s[-1, :]; ext[:, 0] |= ~s[:, 0]; ext[:, -1] |= ~s[:, -1]
        while True:  # 4-neighbour flood fill of the outside
            g = ext.copy()
            g[1:, :] |= ext[:-1, :]; g[:-1, :] |= ext[1:, :]; g[:, 1:] |= ext[:, :-1]; g[:, :-1] |= ext[:, 1:]
            g &= ~s
            if (g == ext).all():
                break
            ext = g
        out[j] = ~ext
    return out


def compare(t, o):
    inter = (t & o).sum(); uni = (t | o).sum()
    return inter / max(uni, 1)


def main():
    ref, who, ours, pre = sys.argv[1:5]
    t, _ = target(ref, who)
    t = trunk_tighten(t, ref, who)
    o = np.fromfile(ours, np.uint8).reshape(NY, NZ, NX).astype(bool)
    o = fill_holes(o)
    np.save(pre + '_target.npy', t)
    v = VS ** 3
    print(f'{who}: IoU {compare(t, o):.3f}  volume target {t.sum() * v * 1000:.1f} l  ours {o.sum() * v * 1000:.1f} l')
    # height bands (5 cm): area target vs ours, over / under
    print('  band(m)    target(l) ours(l)  over(l) under(l)')
    for y0 in range(0, NY, 5):
        tb, ob = t[y0:y0 + 5], o[y0:y0 + 5]
        if not (tb.any() or ob.any()):
            continue
        print(f'  {y0 * VS:4.2f}-{(y0 + 5) * VS:4.2f}  {tb.sum() * v * 1000:6.2f}  {ob.sum() * v * 1000:6.2f}  '
              f'{(ob & ~tb).sum() * v * 1000:6.2f}  {(tb & ~ob).sum() * v * 1000:6.2f}')
    # images: projections + horizontal slices
    def rgb(a, b):
        img = np.full(a.shape + (3,), 255, np.uint8)
        img[a & ~b] = (170, 170, 170); img[b & ~a] = (60, 60, 230); img[a & b] = (200, 60, 60)
        return img
    fr = rgb(t.any(1), o.any(1))[::-1]                 # (y, x)
    sd = rgb(t.any(2), o.any(2))[::-1, ::-1]           # (y, z), front to the left
    W = np.full((NY, NX + NZ + 10, 3), 255, np.uint8)
    W[:, :NX] = fr; W[:, NX + 10:] = sd
    Image.fromarray(W).resize(((NX + NZ + 10) * 4, NY * 4), Image.NEAREST).save(pre + '_proj.png')
    hs = [0.30, 0.50, 0.80, 0.90, 1.00, 1.10, 1.20, 1.30]
    tiles = [rgb(t[int(h / VS)], o[int(h / VS)])[::-1] for h in hs]  # (z front up, x)
    S = np.full((NZ, (NX + 4) * len(hs), 3), 255, np.uint8)
    for i, tl in enumerate(tiles):
        S[:, i * (NX + 4):i * (NX + 4) + NX] = tl
    Image.fromarray(S).resize((S.shape[1] * 3, S.shape[0] * 3), Image.NEAREST).save(pre + '_slices.png')


if __name__ == '__main__':
    main()
