"""One-off design helper (never part of the build). Reads design/map_reference.png
(the user's hand-made map, 1 km square, north up) and writes, at the heightmap
resolution (513 x 513, 1.953 m per sample):
  design/water.pgm   0 land, 1 sea, 2 lake, 3 river, 4 pond
  design/forest.pgm  0..255 tree cover (canopy pixels, blurred)
Usage: python tools/design/trace_masks.py design/map_reference.png design"""
import sys
import numpy as np
from PIL import Image
from scipy import ndimage as ndi

src, outdir = sys.argv[1:3]
N = 513
im = Image.open(src).convert('RGB')
a = np.asarray(im).astype(int)
r, g, b = a[..., 0], a[..., 1], a[..., 2]

# ---- water ------------------------------------------------------------------
water = (b > r + 15) & (b >= g) & (b > 50)
water = ndi.binary_opening(water, iterations=1)
lab, n = ndi.label(water)
sizes = ndi.sum(water, lab, range(1, n + 1))
H, W = water.shape
border = set(np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))) - {0}
cls = np.zeros((H, W), np.uint8)
inland = [(int(s), i + 1) for i, s in enumerate(sizes) if (i + 1) not in border]
inland.sort(reverse=True)
lake_id = inland[0][1]
for i in border:
    cls[lab == i] = 1
# lake: largest inland body, small holes (the label text) filled; the island stays land
lake = ndi.binary_fill_holes(lab == lake_id)
holes = lake & ~(lab == lake_id)
hl, hn = ndi.label(holes)
for i in range(1, hn + 1):
    if (hl == i).sum() < 4000:
        lake[hl == i] = True
    else:
        lake[hl == i] = False
cls[lake] = 2
for s, i in inland[1:]:
    comp = lab == i
    ys, xs = np.nonzero(comp)
    if s < 60:
        continue
    width = s / max(1, np.hypot(np.ptp(ys), np.ptp(xs)))   # mean width of a strip
    cls[comp] = 3 if s > 1500 else (1 if ys.mean() < H * 0.1 else 4)   # river pieces, ponds, sea inlets
# sea pieces cut off by piers are still sea
for s, i in inland[1:]:
    comp = lab == i
    ys, xs = np.nonzero(comp)
    if ys.mean() > H * 0.85 or ys.mean() < H * 0.07 or xs.mean() < W * 0.07 or xs.mean() > W * 0.93:
        cls[comp] = 1

def down(c):
    # majority per output sample (nearest class with water priority by area)
    img = Image.fromarray(c)
    return np.asarray(img.resize((N, N), Image.NEAREST))
wc = down(cls)
Image.fromarray(wc).save(outdir + '/water.pgm')

# ---- forest -----------------------------------------------------------------
lum = 0.3 * r + 0.59 * g + 0.11 * b
tree = (lum < 60) & (g >= r) & (g > b - 5) & (cls == 0)
dens = ndi.gaussian_filter(tree.astype(float), 6.0)
dens = np.clip((dens - 0.05) / 0.22, 0, 1)
fo = np.asarray(Image.fromarray((dens * 255).astype(np.uint8)).resize((N, N), Image.BILINEAR))
Image.fromarray(fo).save(outdir + '/forest.pgm')

prev = np.zeros((N, N, 3), np.uint8)
pal = np.array([[90, 120, 60], [20, 50, 90], [40, 90, 150], [60, 160, 220], [140, 200, 240]], np.uint8)
prev[:] = pal[wc]
prev[..., 1] = np.maximum(prev[..., 1], (fo * 0.6).astype(np.uint8) * (wc == 0))
Image.fromarray(prev).resize((1026, 1026), Image.NEAREST).save(outdir + '/masks_preview.png')
print('classes', [(k, int((wc == k).sum())) for k in range(5)], 'forest mean', fo.mean())
