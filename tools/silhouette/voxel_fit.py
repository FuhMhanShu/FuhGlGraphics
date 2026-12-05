"""Fits blueprint proportions (layer 1) to the voxel target of the measurement sheet.
Coordinate search on multiplicative factors; objective = IoU of target and our voxel body
outside the arms (the visual hull overestimates the A-pose arms).
Usage: python3 voxel_fit.py <sheet dir> <Mann|Frau> <voxel_body binary> <work dir>"""
import subprocess, sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
import voxel_hull as vh

ref, who, exe, work = sys.argv[1:5]
sex = 'm' if who == 'Mann' else 'f'
T, _ = vh.target(ref, who)
T = vh.trunk_tighten(T, ref, who)
H = vh.HREF[who]
# arm mask: above half height, columns outside the run of the front silhouette through x = 0
fr = T.any(1)
keep = np.ones_like(T)
for j in range(vh.NY):
    if (j + 0.5) * vh.VS < 0.5 * H or not fr[j].any():
        continue
    c = vh.NX // 2
    if not fr[j, c]:
        continue
    l = c
    while l > 0 and fr[j, l - 1]: l -= 1
    r = c
    while r < vh.NX - 1 and fr[j, r + 1]: r += 1
    if (j + 0.5) * vh.VS < 0.78 * H:  # below the armpits: arms are separate runs
        keep[j, :, :l] = False; keep[j, :, r + 1:] = False
KEYS = ['chestWidth', 'chestDepth', 'waistWidth', 'waistDepth', 'hipWidth', 'hipDepth', 'shoulderWidth',
        'thighR', 'kneeR', 'ankleR', 'neckR', 'fat']
# blueprint defaults: read via a 0-override run's echo is not available -> factors on the
# voxel_body defaults (the tool prints them with key=? ... ) -> query once
base = {}
out = subprocess.run([exe, sex, os.devnull, 'print'], capture_output=True, text=True).stdout
for l in out.split('\n'):
    w = l.split()
    if len(w) == 2 and w[0] in KEYS: base[w[0]] = float(w[1])
cache = {}
def score(f):
    key = tuple(round(f[k], 4) for k in KEYS)
    if key in cache: return cache[key]
    fn = os.path.join(work, 'fit.bin')
    subprocess.run([exe, sex, fn] + [f'{k}={base[k] * f[k]:.5f}' for k in KEYS], check=True)
    o = vh.fill_holes(np.fromfile(fn, np.uint8).reshape(vh.NY, vh.NZ, vh.NX).astype(bool))
    s = (T & o & keep).sum() / max(((T | o) & keep).sum(), 1)
    cache[key] = s
    return s
f = {k: 1.0 for k in KEYS}
best = score(f)
print(f'start IoU {best:.4f}', flush=True)
for step in (0.08, 0.04, 0.02):
    improved = True
    while improved:
        improved = False
        for k in KEYS:
            for d in (+step, -step):
                g = dict(f); g[k] = f[k] * (1 + d)
                if not 0.85 <= g[k] <= 1.15:  # proportions stay plausible (params trade off)
                    continue
                s = score(g)
                if s > best + 1e-4:
                    best, f, improved = s, g, True
                    print(f'  {k} x{f[k]:.3f} -> IoU {best:.4f}', flush=True)
                    break
print('result IoU %.4f' % best)
for k in KEYS: print(f'{k} {base[k]:.4f} -> {base[k] * f[k]:.4f} (x{f[k]:.3f})')
