"""Survive Royale - cut the hand-made iron sights out of the user's pictures.

The user drew every sight over a game view (HandmadeIronSights/<Name>.jpg, full
screen, 16:9). Their editing tool redrew the scenery near each sight, so a plain
background subtraction is not enough: this combines a GrabCut, a match against
the game view's flat colours, colour rules (sky, trees, grass, roofs, walls),
hand-measured erase areas and outlines, and fills solid metal while keeping the
openings at the aim point. Four sights are shifted so their aim feature sits on
the screen centre. Output: design/sights/NN_name.png, 512 x 512 RGBA covering
reference x 203..651, y 40..480 (shared/sightsfile.h).
Run:  python -P tools/sights/cut_sights.py     then  python -P tools/sights/pack_sights.py
"""
import os, sys
import numpy as np, cv2
from PIL import Image, ImageDraw
from scipy import ndimage as ndi
from scipy.spatial import cKDTree

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'HandmadeIronSights')
OUT = os.path.join(ROOT, 'design', 'sights')
bg0 = Image.open(os.path.join(ROOT, 'docs', 'shots', 'M25_pc_street.png')).convert('RGB')
_bgsrc = np.asarray(bg0, np.float32).reshape(-1, 3)
pal = np.unique((_bgsrc / 2).round().astype(np.int32), axis=0) * 2.0
tree = cKDTree(pal)
SC = 3
ORDER = [('Viper', '01_viper9'), ('Cobra', '02_cobra'), ('Hornet', '03_hornet'), ('Mamba', '04_mamba'),
         ('Raptor', '05_raptor'), ('Falcon', '06_falcon'), ('Hawk', '07_hawk'), ('Grizzly', '08_grizzly'),
         ('Bulldog', '09_bulldog'), ('Jackal', '10_jackal'), ('Longbow', '11_longbow'), ('ReddotOnRifle', '12_reddot_rifle')]

SHIFT={'Cobra':-3,'Mamba':-5,'Jackal':-7,'Longbow':3}
# erase: ('box', x0,y0,x1,y1, [circle cx,cy,r kept])
ERASE={
 'Hornet':[(345,150,398,206,(427,237,43.5))],
 'Falcon':[(352,195,395,268,(427,237,46.0))],
 'Raptor':[(348,165,386,206.5,(427,237,40.0))],
 'ReddotOnRifle':[(325,150,372,200,None),(325,200,357.5,255,None)],
 'Viper':[(355,195,421.5,234.5,None),(432.5,195,500,234.5,None),(355,234,386.3,257.5,None),(466.5,234,500,257.5,None)],
 'Longbow':[(345,238,393,262,None)],
}
WINDOW={'ReddotOnRifle':[(384,194),(468,194),(478,200),(485,215),(488,240),(486,262),(480,278),(470,284),(385,284),(374,278),(368,262),(366,240),(369,215),(375,200)]}
OLIVE_Y={'Hornet':300,'Falcon':284,'Bulldog':345,'Viper':300,'Raptor':300,'Grizzly':300,'Hawk':260,'Longbow':300,'Cobra':300,'Jackal':240,'ReddotOnRifle':300}
KEEP={'Cobra':[(404,248),(449,248),(455,258),(484,290),(493,300),(493,400),(490,408),(490,480),(362,480),(362,408),(366,400),(366,300),(371,290),(399,258)]}

def stage_grabcut(nm):
    im=Image.open(os.path.join(SRC, nm + '.jpg')).convert('RGB')
    w,h=im.size[0]//SC, im.size[1]//SC
    sm=im.resize((w,h),Image.LANCZOS); bg=bg0.resize((w,h),Image.BICUBIC)
    a=np.asarray(sm,np.float32); b=np.asarray(bg,np.float32)
    d=ndi.median_filter(np.abs(a-b).max(2),5)
    k=w/854.0
    coarse=d>22
    coarse=ndi.binary_closing(coarse,iterations=3)
    lab,n=ndi.label(coarse)
    keep=np.zeros_like(coarse)
    for i in range(1,n+1):
        ys,xs=np.nonzero(lab==i)
        if len(ys)>0.002*w*h and ys.max()>h*0.97: keep|=lab==i      # big parts that reach the bottom (the gun)
    r,g,bb=a[...,0],a[...,1],a[...,2]
    mx=a.max(2); mn=a.min(2); sat=(mx-mn)/(mx+1)
    sky=(bb>r+18)&(bb>g)&(mx>140)
    grass=(g>bb+18)&(g>r-4)&(mx>70)&(sat>0.2)
    mask=np.full((h,w),cv2.GC_PR_BGD,np.uint8)
    near=ndi.binary_dilation(keep,iterations=int(18*k))
    mask[~near]=cv2.GC_BGD
    mask[keep]=cv2.GC_PR_FGD
    core=ndi.binary_erosion(keep,iterations=int(3*k))&~sky&~grass&(d>30)
    mask[core]=cv2.GC_FGD
    mask[sky]=cv2.GC_BGD
    bgm=np.zeros((1,65),np.float64); fgm=np.zeros((1,65),np.float64)
    cv2.grabCut(np.ascontiguousarray(a[...,::-1].astype(np.uint8)),mask,None,bgm,fgm,6,cv2.GC_INIT_WITH_MASK)
    fg=(mask==cv2.GC_FGD)|(mask==cv2.GC_PR_FGD)
    lab,n=ndi.label(fg); keep2=np.zeros_like(fg)
    for i in range(1,n+1):
        ys,xs=np.nonzero(lab==i)
        if len(ys) < 40: continue
        bottom = ys.max() > h - 3 and len(ys) > 0.001*w*h
        central = abs(xs.mean()/k - 427) < 70 and 140 < ys.mean()/k < 340
        if bottom or central: keep2|=lab==i
    # the clear difference from the background (catches dark metal over the dark road)
    dfg=ndi.binary_opening(d>9,iterations=2)
    holes=ndi.binary_fill_holes(dfg)&~dfg
    hl,hn=ndi.label(holes)
    if hn:
        sizes=ndi.sum(holes,hl,range(1,hn+1))
        for i,sz in enumerate(sizes):
            if sz<0.0015*w*h: dfg|=hl==(i+1)
    tree=(g>r+8)&(g>bb+4)&(mx<120)&(sat>0.18)
    dfg&=~sky&~grass&~tree
    lab,n=ndi.label(dfg)
    for i in range(1,n+1):
        ys,xs=np.nonzero(lab==i)
        if len(ys)<40: continue
        bottom=ys.max()>h-3 and len(ys)>0.001*w*h
        central=abs(xs.mean()/k-427)<70 and 140<ys.mean()/k<340
        if bottom or central: keep2|=lab==i
    keep2&=~sky
    return keep2


def stage_palette(nm, gc):
    im=Image.open(os.path.join(SRC, nm + '.jpg')).convert('RGB')
    w,h=im.size[0]//SC,im.size[1]//SC
    a=np.asarray(im.resize((w,h),Image.LANCZOS),np.float32)
    k=w/854.0
    sm=ndi.uniform_filter(a,size=(3,3,1))
    dist,_=tree.query(sm.reshape(-1,3),k=1,distance_upper_bound=60)
    dist=np.minimum(dist,60).reshape(h,w)
    fg=dist>9
    fg=ndi.binary_opening(fg,iterations=2)
    fg|=gc
    # keep the gun (touches the bottom) and the parts near the aim point (front sight)
    lab,n=ndi.label(fg); keep=np.zeros_like(fg)
    yy,xx=np.mgrid[0:h,0:w]
    for i in range(1,n+1):
        sl=lab==i; cnt=sl.sum()
        if cnt<30: continue
        ys,xs=np.nonzero(sl)
        bottom=ys.max()>h-3 and cnt>0.002*w*h
        near=np.hypot(xs.mean()/k-427,ys.mean()/k-240)<45 and cnt>120
        if bottom or near: keep|=sl
    # fill enclosed holes, except the openings around the aim point (apertures, the red-dot window)
    holes=ndi.binary_fill_holes(keep)&~keep
    hl,hn=ndi.label(holes)
    for i in range(1,hn+1):
        sl=hl==i
        ys,xs=np.nonzero(sl)
        aimhole=(xs.min()/k<427<xs.max()/k and ys.min()/k<240+6 and ys.max()/k>240-6) or np.hypot(xs.mean()/k-427,ys.mean()/k-240)<20
        if not aimhole: keep|=sl
    return keep


def stage_clean(nm, m0):
    im=Image.open(os.path.join(SRC, nm + '.jpg')).convert('RGB')
    w,h=im.size[0]//SC,im.size[1]//SC
    a=np.asarray(im.resize((w,h),Image.LANCZOS),np.float32)
    k=w/854.0
    m=m0.copy()
    yy,xx=np.mgrid[0:h,0:w]; X=xx/k; Y=yy/k
    r,g,b=a[...,0],a[...,1],a[...,2]
    mx=a.max(2); mn=a.min(2); sat=(mx-mn)/(mx+1)
    upper=Y<300
    sky=(b>r+15)&(b>=g)&(mx>130)
    green=(g>r+6)&(g>b+4)&(sat>0.15)
    roof=(r>g+40)&(g-b<45)&(r<185)
    beige=(r>b+15)&(mx>140)&(sat>0.06)&(sat<0.32)&(nm!='Mamba')
    m&=~(upper&(sky|green|roof|beige))
    olive=(g>=r-6)&(r>b+18)&(g>b+24)&(sat>0.22)
    m&=~((Y<OLIVE_Y.get(nm,0))&olive)
    if nm in WINDOW:
        pw=Image.new('L',(w,h),0); ImageDraw.Draw(pw).polygon([(x*k,y*k) for x,y in WINDOW[nm]],fill=255)
        win=np.asarray(pw)>0
        m&=~(win&~((r>150)&(r>g+60)&(r>b+50)))
    for (x0,y0,x1,y1,c) in ERASE.get(nm,[]):
        e=(X>=x0)&(X<=x1)&(Y>=y0)&(Y<=y1)
        if c: e&=np.hypot(X-c[0],Y-c[1])>c[2]
        m&=~e
    if nm in KEEP:
        pm=Image.new('L',(w,h),0); ImageDraw.Draw(pm).polygon([(x*k,y*k) for x,y in KEEP[nm]],fill=255)
        m|=np.asarray(pm)>0
    # thin leftovers (road edges, outlines) in the lower part
    lower=Y>=300
    op=ndi.binary_opening(m,iterations=3)
    m=np.where(lower,op,m)
    vop=ndi.binary_opening(m,structure=np.ones((int(14*k),1),bool))   # flat slivers of road at the bottom
    m=np.where(Y>=425,vop,m)
    # the main body and what it encloses (rings, the red-dot window)
    lab,n=ndi.label(m)
    sizes=ndi.sum(m,lab,range(1,n+1))
    keep=np.zeros_like(m)
    for i in range(1,n+1):
        ys,xs=np.nonzero(lab==i)
        if len(ys)<25: continue
        bottom=ys.max()>h-3 and sizes[i-1]>0.002*w*h
        near=np.hypot(xs.mean()/k-427,ys.mean()/k-240)<45 and len(ys)>60
        if bottom or near: keep|=lab==i
    main=np.zeros_like(m)
    lab2,n2=ndi.label(keep)
    for i in range(1,n2+1):
        ys,xs=np.nonzero(lab2==i)
        if ys.max()>h-3: main|=lab2==i
    filled=ndi.binary_fill_holes(main)
    interior=filled&~main
    metal=(sat<0.16)&(mx<(105 if nm=='Falcon' else 125))
    reddot=(r>150)&(r>g+60)&(r>b+50)
    inside_keep=(reddot if nm=='ReddotOnRifle' else (metal|reddot|(g>b+40)&(r>g)))   # brass/orange beads
    fixed=main|(keep&~filled)|(interior&keep&inside_keep)
    # small enclosed specks in solid metal: fill (not around the aim point)
    holes=ndi.binary_fill_holes(fixed)&~fixed
    hl,hn=ndi.label(holes)
    for i in range(1,hn+1):
        ys,xs=np.nonzero(hl==i)
        if len(ys)<0.0004*w*h and np.hypot(xs.mean()/k-427,ys.mean()/k-240)>14: fixed|=hl==i
    alpha=ndi.gaussian_filter(fixed.astype(np.float32),0.6)
    rgba=np.dstack([a,alpha*255]).clip(0,255).astype(np.uint8)
    full=Image.fromarray(rgba,'RGBA')
    dy=SHIFT.get(nm,0)
    if dy:
        sh=Image.new('RGBA',full.size,(0,0,0,0)); sh.paste(full,(0,int(round(-dy*k)))); full=sh   # shift so the aim feature lands on (427,240)
    return full, k


def frame(full, k):
    """The picture area of the game (x 203..651, y 40..480) at 512 x 512, premultiplied resampling."""
    box = (int(round(203 * k)), int(round(40 * k)), int(round(651 * k)), int(round(480 * k)))
    return full.crop(box).convert('RGBa').resize((512, 512), Image.LANCZOS).convert('RGBA')


def main():
    only = sys.argv[1:]
    for nm, out in ORDER:
        if only and nm not in only:
            continue
        gcm = stage_grabcut(nm)
        m = stage_palette(nm, gcm)
        full, k = stage_clean(nm, m)
        frame(full, k).save(os.path.join(OUT, out + '.png'))
        print('cut', out, flush=True)


if __name__ == '__main__':
    main()
