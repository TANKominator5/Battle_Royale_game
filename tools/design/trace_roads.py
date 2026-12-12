"""One-off design helper (never part of the build): traces the asphalt and dirt
roads of design/map_reference.png into polylines in map metres.
Usage: python tools/design/trace_roads.py design/map_reference.png out.txt preview.png"""
import sys
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as ndi
from skimage.morphology import skeletonize, remove_small_objects

src, out_txt, out_png = sys.argv[1:4]
im = np.asarray(Image.open(src).convert('RGB')).astype(int)
H, W = im.shape[:2]
K = 1000.0 / W
r, g, b = im[..., 0], im[..., 1], im[..., 2]
mx, mn = im.max(-1), im.min(-1)
water = (b > r + 15) & (b >= g) & (b > 50)
water = ndi.binary_opening(water, iterations=1)
near_water = ndi.binary_dilation(water, iterations=14)

grey = ((mx - mn) < 20) & (mx > 85) & (mx < 210)
tan = (r > 150) & (r - b > 45) & (r - g > 15) & (r - g < 55) & (g > 120)

def lines(mask, min_px, extent):
    m = ndi.binary_closing(mask, iterations=2)
    m = remove_small_objects(m, max_size=min_px)
    lab, n = ndi.label(m)
    keep = np.zeros_like(m)
    for i, sl in enumerate(ndi.find_objects(lab), 1):
        h = sl[0].stop - sl[0].start; w = sl[1].stop - sl[1].start
        if max(h, w) >= extent:
            keep |= lab == i
    return keep

def prune(sk, n):
    k = np.ones((3, 3), int)
    for _ in range(n):
        deg = ndi.convolve(sk.astype(int), k, mode='constant') - 1
        sk = sk & ~((deg <= 1) & sk)
    return sk

def trace(mask):
    sk = prune(skeletonize(mask), 18)
    ys, xs = np.nonzero(sk)
    pts = set(zip(ys.tolist(), xs.tolist()))
    nb = [(-1,-1),(-1,0),(-1,1),(0,-1),(0,1),(1,-1),(1,0),(1,1)]
    def neigh(p):
        return [(p[0]+dy, p[1]+dx) for dy, dx in nb if (p[0]+dy, p[1]+dx) in pts]
    deg = {p: len(neigh(p)) for p in pts}
    nodes = {p for p in pts if deg[p] != 2}
    seen = set(); paths = []
    for s in nodes:
        for q in neigh(s):
            if (s, q) in seen: continue
            path = [s, q]; seen.add((s, q)); prev, cur = s, q
            while cur not in nodes:
                nx = [n for n in neigh(cur) if n != prev and n not in path[-3:]]
                if not nx: break
                prev, cur = cur, nx[0]; path.append(cur)
            seen.add((cur, prev))
            paths.append(path)
    return paths

def dp(pts, eps):
    if len(pts) < 3: return pts
    a, bb = np.array(pts[0], float), np.array(pts[-1], float)
    d = bb - a; L = np.hypot(*d) or 1.0
    best, bi = -1, 0
    for i in range(1, len(pts) - 1):
        p = np.array(pts[i], float)
        dist = abs(d[0] * (a[1] - p[1]) - d[1] * (a[0] - p[0])) / L
        if dist > best: best, bi = dist, i
    if best > eps:
        return dp(pts[:bi + 1], eps)[:-1] + dp(pts[bi:], eps)
    return [pts[0], pts[-1]]

asph = lines(grey & ~water, 300, 120)
asph = ndi.binary_closing(asph, iterations=3)
dirt = lines(tan & ~near_water & ~ndi.binary_dilation(asph, iterations=3), 120, 60)
res = []
for kind, m, minlen in (('asphalt', asph, 12), ('dirt', dirt, 25)):
    for p in trace(m):
        if len(p) < minlen: continue
        s = dp([(x, y) for y, x in p], 2.0)
        res.append((kind, [(round(x * K, 1), round(y * K, 1)) for x, y in s]))

with open(out_txt, 'w') as f:
    for kind, s in res:
        f.write(kind + ' ' + ' '.join(f'{x} {z}' for x, z in s) + '\n')
prev = Image.open(src).convert('RGB')
d = ImageDraw.Draw(prev)
for i, (kind, s) in enumerate(res):
    col = (255, 0, 255) if kind == 'asphalt' else (0, 255, 255)
    d.line([(x / K, z / K) for x, z in s], fill=col, width=3)
    d.text((s[0][0] / K, s[0][1] / K), str(i), fill=(255, 255, 0))
prev.save(out_png)
print(len(res), 'polylines')
