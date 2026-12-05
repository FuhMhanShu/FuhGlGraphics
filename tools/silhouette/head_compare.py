"""Head silhouette vs. reference: python3 head_compare.py <dir with m.txt/f.txt> tools/silhouette/reference_head <out.png>
(head_profile m > m.txt; head_profile f > f.txt)
Aligns head top and chin bottom (side view), overlays model (red) on reference (grey)."""
import sys
import numpy as np
from PIL import Image

def load_model(p):
    L = open(p).read().split('\n')
    rows = [l for l in L[1:] if '|' in l]
    fr = np.array([[c == '#' for c in r.split('|')[0]] for r in rows])
    sd = np.array([[c == '#' for c in r.split('|')[1]] for r in rows])
    return fr, sd

def load_ref(p):
    a = np.asarray(Image.open(p).convert('RGB')).astype(int)
    m = a.sum(2) < 3 * 235
    shirt = (a[:, :, 2] > a[:, :, 0] + 5)
    return m & ~shirt

def chin_rows(sd):
    """top row, chin bottom row of a side mask (face to the left)."""
    rows = np.where(sd.any(1))[0]
    top = rows[0]
    f = np.array([np.argmax(r) if r.any() else 10**6 for r in sd])
    nose = top + np.argmin(f[top:top + int(0.8 * (rows[-1] - top))])
    span = rows[-1] - top
    # chin point: most forward row in the lower face (below the mouth)
    lo = nose + int(0.12 * span)
    seg = f[lo:lo + int(0.3 * span)]
    chin = lo + np.argmin(seg)
    # neck front: profile well below the chin
    neck = f[chin + int(0.25 * span)]
    thr = f[chin] + 0.6 * (neck - f[chin])
    b = chin
    while b < len(f) - 1 and f[b] < thr: b += 1
    return top, b

def norm(mask, top, bot, n=400):
    h = bot - top
    s = n / h
    im = Image.fromarray((mask * 255).astype(np.uint8))
    im = im.resize((max(1, int(mask.shape[1] * s)), max(1, int(mask.shape[0] * s))), Image.BILINEAR)
    a = np.asarray(im) > 127
    return a, int(top * s)

def place(a, t, cx, W=700, Hh=560, off=60):
    o = np.zeros((Hh, W), bool)
    y0 = off - t
    x0 = W // 2 - cx
    ys, xs = slice(max(0, y0), min(Hh, y0 + a.shape[0])), slice(max(0, x0), min(W, x0 + a.shape[1]))
    o[ys, xs] = a[ys.start - y0:ys.stop - y0, xs.start - x0:xs.stop - x0]
    return o

def center_x(a, t, n=400):
    r = a[t + int(0.3 * n)]
    xs = np.where(r)[0]
    return (xs[0] + xs[-1]) // 2

out = []
d, R = sys.argv[1], sys.argv[2]
for g, G in (('m', 'Mann'), ('f', 'Frau')):
    fr, sd = load_model(f'{d}/{g}.txt')
    rf = load_ref(f'{R}/Kopf_{G}_1_vorne.png'); rs = load_ref(f'{R}/Kopf_{G}_2_links.png')
    mt, mb = chin_rows(sd); rt, rb = chin_rows(rs)
    for (mm, rm, side) in ((fr, rf, False), (sd, rs, True)):
        a, ta = norm(mm, mt, mb); b, tb = norm(rm, rt, rb)
        if side:  # align the back of the skull
            ca = max(np.where(r)[0][-1] for r in a[ta:ta + 400] if r.any()) - 300
            cb = max(np.where(r)[0][-1] for r in b[tb:tb + 400] if r.any()) - 300
        else:
            ca, cb = center_x(a, ta), center_x(b, tb)
        A, Bm = place(a, ta, ca), place(b, tb, cb)
        img = np.full(A.shape + (3,), 255, np.uint8)
        img[Bm] = (170, 170, 170)
        img[A & ~Bm] = (230, 60, 60)
        img[A & Bm] = (120, 60, 60)
        for y in range(60, 560, 40): img[y, ::4] = (0, 0, 255)
        out.append(img)
        # widths per 1/10 head height
        print(g, 'side' if side else 'front', ' '.join(f'{A[60 + int(k * 40)].sum():3d}/{Bm[60 + int(k * 40)].sum():3d}' for k in range(1, 12)))
top = np.concatenate(out[:2], 1); bot = np.concatenate(out[2:], 1)
Image.fromarray(np.concatenate([top, bot], 0)).save(sys.argv[3])
