"""Compare the human skin silhouette (silhouette_profile output) with the reference sheets.

Usage: silhouette_profile m > m.txt; silhouette_profile f > f.txt;
       python3 compare.py <dir with m.txt/f.txt> [out suffix]
Prints widths (front) / depths (side) as fractions of the height at fixed heights from the
scalp (negative = width of one leg) and writes overlay_<m|f>.png (red both, blue model only,
grey reference only).
"""
import os, sys, numpy as np
from PIL import Image
D=sys.argv[1] if len(sys.argv)>1 else '.'
REF=os.path.join(os.path.dirname(os.path.abspath(__file__)),'reference')
FR=[0.13,0.16,0.18,0.21,0.25,0.30,0.34,0.38,0.42,0.45,0.48,0.52,0.6,0.72,0.85,0.93]
def run(r,cx):
    if not r[cx]: return 0
    l=cx
    while l>0 and r[l-1]: l-=1
    rr=cx
    while rr<len(r)-1 and r[rr+1]: rr+=1
    return rr-l+1
def legw(r,cx):
    # width of the leg run left of center
    xs=np.where(r[:cx])[0]
    if len(xs)==0: return 0
    return run(r,xs[-1])
def measure(a, side=False):
    ys=np.where(a.any(1))[0]; top,bot=ys[0],ys[-1]; H=bot-top+1
    cx=int(np.median(np.where(a[int(top+0.4*H)])[0]))
    res={}
    for f in FR:
        r=a[int(top+f*H)]
        w=run(r,cx)
        if w==0 and not side: w=-legw(r,cx)  # negative = single leg width
        res[f]=w/H
    return res
def ours(fn):
    L=open(fn).read().split('\n')[1:]
    L=[l for l in L if '|' in l]
    fr=np.array([[c=='#' for c in l.split('|')[0]] for l in L])
    sd=np.array([[c=='#' for c in l.split('|')[1]] for l in L])
    H=float(open(fn).readline().split()[1]); k=(1.02*H/len(L))/0.004  # rows -> isotropic
    rs=lambda a: np.asarray(Image.fromarray((a*255).astype(np.uint8)).resize((a.shape[1], int(a.shape[0]*k)), Image.NEAREST))>127
    return rs(fr),rs(sd)
def refimg(fn):
    return np.asarray(Image.open(fn).convert('L'))<235
for who,fn in [('Mann','m'),('Frau','f')]:
    fr,sd=ours(f'{D}/{fn}.txt')
    rf=refimg(f'{REF}/{who}_1_vorne.png'); rs=refimg(f'{REF}/{who}_2_links.png')
    A,B,C,E=measure(rf),measure(fr),measure(rs,True),measure(sd,True)
    print(who,'  h    ref_front ours   | ref_side ours')
    for f in FR: print(f'  {f:.2f}  {A[f]:+.3f}  {B[f]:+.3f}  | {C[f]:.3f}  {E[f]:.3f}')
    # overlay front: scale ours to ref height
    ys=np.where(rf.any(1))[0]; top,bot=ys[0],ys[-1]
    oy=np.where(fr.any(1))[0]; o=fr[oy[0]:oy[-1]+1]
    ox=np.where(o.any(0))[0]
    h=bot-top+1; s=h/o.shape[0]
    im=Image.fromarray((o*255).astype(np.uint8)).resize((int(o.shape[1]*s),h),Image.NEAREST)
    oa=np.asarray(im)>127
    out=np.full(rf.shape+(3,),255,np.uint8)
    out[rf]=[150,150,150]
    cxr=int(np.median(np.where(rf[int(top+0.4*h)])[0])); cxo=int(np.median(np.where(oa[int(0.4*h)])[0]))
    for y in range(h):
        xs=np.where(oa[y])[0]+cxr-cxo
        xs=xs[(xs>=0)&(xs<rf.shape[1])]
        sel=out[top+y,xs]; 
        out[top+y,xs]=np.where(rf[top+y,xs][:,None],[200,60,60],[60,60,200])
    # side
    ys2=np.where(rs.any(1))[0]; t2,b2=ys2[0],ys2[-1]; h2=b2-t2+1
    oy=np.where(sd.any(1))[0]; o=sd[oy[0]:oy[-1]+1]; s=h2/o.shape[0]
    oa=np.asarray(Image.fromarray((o*255).astype(np.uint8)).resize((int(o.shape[1]*s),h2),Image.NEAREST))>127
    oa=oa[:, ::-1]  # facing left like the reference
    out2=np.full(rs.shape+(3,),255,np.uint8); out2[rs]=[150,150,150]
    cr=int(np.median(np.where(rs[int(t2+0.6*h2)])[0])); co=int(np.median(np.where(oa[int(0.6*h2)])[0]))
    for y in range(h2):
        xs=np.where(oa[y])[0]+cr-co; xs=xs[(xs>=0)&(xs<rs.shape[1])]
        out2[t2+y,xs]=np.where(rs[t2+y,xs][:,None],[200,60,60],[60,60,200])
    Image.fromarray(np.concatenate([out,out2],1)).resize((1152,768)).save(f'{D}/overlay_{fn}{sys.argv[2] if len(sys.argv)>2 else ""}.png')
