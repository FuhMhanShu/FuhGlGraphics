"""Table: Koerper_Bauanleitung (Koerper_Masse.json) vs. bauanleitung_compare output.
Usage: python3 bauanleitung_compare.py <Koerper_Masse.json> <ours_m.txt> <ours_f.txt>"""
import json, sys
import numpy as np
ref = json.load(open(sys.argv[1]))['figuren']
JM = {'kopf_mitte': 'head', 'hals': 'neck', 'brust': 'torso', 'taille': 'waist', 'becken': 'pelvis',
      'schulter_L': 'shoulderL', 'ellbogen_L': 'elbowL', 'handgelenk_L': 'wristL', 'huefte_L': 'hipL',
      'knie_L': 'kneeL', 'knoechel_L': 'ankleL'}
for who, fn in (('Mann', sys.argv[2]), ('Frau', sys.argv[3])):
    R = ref[who]; J = {}; T = []; L = {}
    for l in open(fn):
        w = l.split()
        if w[0] == 'joint': J[w[1]] = list(map(float, w[2:5]))
        elif w[0] == 'trunk': T.append(list(map(float, w[1:5])))
        elif w[0] == 'limb' and w[3] != 'nan': L.setdefault(w[1], []).append(list(map(float, w[2:5])))
        elif w[0] == 'stature': hh = float(w[3])
    print(f'== {who}  head height ref {R["kopfhoehe"]:.3f} ours {hh:.3f}')
    print('  joint          ref x    y   | ours x    y   | dy(cm)')
    for k, v in JM.items():
        r = R['gelenke'][k]; o = J[v]
        if k == 'kopf_mitte': o = [o[0], o[1] - 0.07 * hh, o[2]]  # our head node sits 0.07 hh above the centre
        print(f'  {k:13s} {abs(r[0]):.3f} {r[1]:.3f} | {o[0]:.3f} {o[1]:.3f} | {100*(o[1]-r[1]):+5.1f}  dx {100*(o[0]-abs(r[0])):+5.1f}')
    T = np.array(T)
    print('  trunk y     ref hw  hd | ours hw  hd | d hw  hd (cm)')
    for q in R['rumpf_profil']:
        y = q['y']
        if y < T[0, 0] or y > T[-1, 0]: continue
        hw = np.interp(y, T[:, 0], T[:, 1]); hd = np.interp(y, T[:, 0], T[:, 2])
        print(f'  {y:.3f}     {q["halbe_breite"]:.3f} {q["halbe_tiefe"]:.3f} | {hw:.3f} {hd:.3f} | {100*(hw-q["halbe_breite"]):+5.1f} {100*(hd-q["halbe_tiefe"]):+5.1f}')
    for nm, g in R['glieder'].items():
        if nm not in L: continue
        a = np.array(L[nm])
        print(f'  {nm}: t  ref r | ours w  d')
        for p in g['profil']:
            w = np.interp(p['t'], a[:, 0], a[:, 1]); d = np.interp(p['t'], a[:, 0], a[:, 2])
            print(f'     {p["t"]:.3f} {p["radius"]:.3f} | {w:.3f} {d:.3f}')
