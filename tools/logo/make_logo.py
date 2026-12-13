"""Survive Royale logo (own artwork, user: parachute emblem, olive and gold, no lettering).

PC-only helper, never in the APK. Draws the round badge (a parachute dropping
over a small island) and the SURVIVE ROYALE stencil wordmark, then writes:
  design/logo/logo_preview.png   big preview
  design/logo/logo_title.bmp     256 x 512 straight-alpha BGRA for sights.bin
                                 (badge in the top 256 x 256, words below)
  res/mipmap-*/ic_launcher.png   the app icon (badge only)
Run:  python tools/logo/make_logo.py
"""
import math, os, sys
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GOLD_HI, GOLD, GOLD_LO = (244, 214, 116), (214, 172, 70), (138, 102, 34)
OLIVE_HI, OLIVE, OLIVE_LO = (98, 112, 66), (62, 74, 44), (34, 42, 26)
INK = (24, 28, 18)
SAND, SAND_LO = (204, 182, 122), (160, 138, 84)
GREEN, GREEN_LO = (112, 128, 70), (78, 92, 50)
WATER = (40, 58, 50)


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(len(a)))


def radial(size, c0, c1, cx, cy, r):
    img = Image.new('RGB', (size, size))
    px = img.load()
    for y in range(size):
        for x in range(size):
            t = min(1.0, math.hypot(x - cx, y - cy) / r)
            px[x, y] = lerp(c0, c1, t * t)
    return img


def vgrad(w, h, c0, c1):
    img = Image.new('RGB', (w, h))
    d = ImageDraw.Draw(img)
    for y in range(h):
        d.line([(0, y), (w, y)], fill=lerp(c0, c1, y / max(1, h - 1)))
    return img


def badge(S=1024):
    """The round emblem, S x S RGBA, drawn at 2x and filtered down (smooth edges)."""
    F = 2
    big = _badge(S * F)
    return big.resize((S, S), Image.LANCZOS)


def _cloud(d, cx, cy, w, h, col):
    """A soft cumulus: overlapping ellipses with a flat base."""
    for k, (ox, oy, rx, ry) in enumerate(((-0.35, 0.10, 0.30, 0.42), (0.0, -0.05, 0.38, 0.60), (0.33, 0.08, 0.30, 0.45),
                                          (-0.12, 0.18, 0.45, 0.35), (0.18, 0.20, 0.42, 0.32))):
        d.ellipse([cx + (ox - rx) * w, cy + (oy - ry) * h, cx + (ox + rx) * w, cy + (oy + ry) * h], fill=col)
    d.rectangle([cx - 0.62 * w, cy + 0.32 * h, cx + 0.62 * w, cy + 0.62 * h], fill=(0, 0, 0, 0))


def _pine(d, x, y, h, col, shade):
    """Layered pine with a shaded right side and a trunk."""
    d.rectangle([x - h * 0.03, y - h * 0.12, x + h * 0.03, y], fill=(70, 52, 34, 255))
    for j in range(4):
        w = h * (0.30 - j * 0.06)
        y0 = y - h * 0.10 - j * h * 0.20
        top = (x, y0 - h * 0.34)
        d.polygon([(x - w, y0), (x, y0), top], fill=col)
        d.polygon([(x, y0), (x + w, y0), top], fill=shade)


def _badge(S):
    out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    c = S / 2
    def disc(r):
        m = Image.new('L', (S, S), 0)
        ImageDraw.Draw(m).ellipse([c - r, c - r, c + r, c + r], fill=255)
        return m
    R0, R1, R2 = S * 0.49, S * 0.452, S * 0.428
    # ---- ring: dark rim, bevelled gold band, engraved notches and rivets, thin inner line
    out.paste(Image.new('RGB', (S, S), GOLD_LO), (0, 0), disc(R0))
    out.paste(radial(S, GOLD_HI, GOLD, c, c * 0.55, R0 * 1.15), (0, 0), disc(R0 - S * 0.007))
    ring = ImageDraw.Draw(out)
    for k in range(72):                                   # engraved ticks round the band
        a = math.radians(k * 5)
        r_a, r_b = R1 + S * 0.006, R0 - S * 0.012
        if k % 6 == 0: continue
        ring.line([(c + math.cos(a) * r_a, c + math.sin(a) * r_a), (c + math.cos(a) * (r_a + (r_b - r_a) * 0.35),
                   c + math.sin(a) * (r_a + (r_b - r_a) * 0.35))], fill=GOLD_LO + (200,), width=max(1, S // 500))
    for k in range(12):                                   # rivets at the hours
        a = math.radians(k * 30 + 15)
        rr = (R0 + R1) / 2
        x, y, r = c + math.cos(a) * rr, c + math.sin(a) * rr, S * 0.0085
        ring.ellipse([x - r, y - r, x + r, y + r], fill=GOLD_LO + (255,))
        ring.ellipse([x - r * 0.6 - r * 0.2, y - r * 0.6 - r * 0.2, x + r * 0.6 - r * 0.2, y + r * 0.6 - r * 0.2],
                     fill=GOLD_HI + (255,))
    out.paste(Image.new('RGB', (S, S), GOLD_LO), (0, 0), disc(R1))
    out.paste(Image.new('RGB', (S, S), GOLD), (0, 0), disc(R1 - S * 0.006))
    out.paste(Image.new('RGB', (S, S), INK), (0, 0), disc(R1 - S * 0.012))
    field = disc(R2)
    HZ = S * 0.66                                          # horizon
    # ---- sky: dusk olive to warm gold at the horizon, sun glow behind the canopy
    sky = vgrad(S, S, (44, 56, 36), (182, 160, 92)).convert('RGBA')
    glow = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    for k in range(30, 0, -1):
        r = S * 0.012 * k
        gd.ellipse([c - r, HZ - S * 0.05 - r, c + r, HZ - S * 0.05 + r], fill=(255, 224, 140, 7))
    sky.alpha_composite(glow)
    L = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(L)
    for k in range(16):                                    # rays from the sun
        a0 = math.radians(-180 + k * 11.25)
        a1 = a0 + math.radians(4.5)
        sx, sy = c, HZ - S * 0.05
        d.polygon([(sx, sy), (sx + math.cos(a0) * S, sy + math.sin(a0) * S), (sx + math.cos(a1) * S, sy + math.sin(a1) * S)],
                  fill=(255, 230, 160, 22))
    sky.alpha_composite(L)
    L = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(L)
    _cloud(d, S * 0.25, S * 0.24, S * 0.20, S * 0.07, (120, 128, 88, 150))
    _cloud(d, S * 0.78, S * 0.30, S * 0.24, S * 0.08, (130, 136, 94, 140))
    _cloud(d, S * 0.60, S * 0.15, S * 0.14, S * 0.05, (110, 120, 82, 120))
    _cloud(d, S * 0.18, S * 0.52, S * 0.22, S * 0.05, (196, 176, 112, 120))
    _cloud(d, S * 0.84, S * 0.55, S * 0.18, S * 0.045, (200, 180, 116, 120))
    L = L.filter(ImageFilter.GaussianBlur(S / 300))
    sky.alpha_composite(L)
    # far helicopter and a second jumper, small, against the sky
    d = ImageDraw.Draw(sky)
    hx, hy, hs = S * 0.20, S * 0.33, S * 0.035
    d.ellipse([hx - hs, hy - hs * 0.45, hx + hs * 0.6, hy + hs * 0.45], fill=(40, 46, 30, 255))
    d.polygon([(hx + hs * 0.3, hy - hs * 0.12), (hx + hs * 1.6, hy - hs * 0.05), (hx + hs * 1.6, hy + hs * 0.08),
               (hx + hs * 0.3, hy + hs * 0.15)], fill=(40, 46, 30, 255))
    d.line([(hx - hs * 1.3, hy - hs * 0.62), (hx + hs * 1.1, hy - hs * 0.58)], fill=(40, 46, 30, 255), width=max(2, S // 600))
    d.line([(hx - hs * 0.2, hy - hs * 0.6), (hx - hs * 0.2, hy - hs * 0.42)], fill=(40, 46, 30, 255), width=max(2, S // 700))
    d.line([(hx + hs * 1.55, hy - hs * 0.35), (hx + hs * 1.55, hy + hs * 0.25)], fill=(40, 46, 30, 255), width=max(2, S // 800))
    px_, py_, ps = S * 0.80, S * 0.43, S * 0.03                            # far canopy
    d.chord([px_ - ps, py_ - ps * 0.6, px_ + ps, py_ + ps * 0.6], 180, 360, fill=(90, 98, 64, 255))
    for k in (-1, 0, 1):
        d.line([(px_ + k * ps * 0.9, py_), (px_, py_ + ps * 1.3)], fill=(60, 66, 44, 255), width=max(1, S // 1400))
    d.ellipse([px_ - ps * 0.12, py_ + ps * 1.2, px_ + ps * 0.12, py_ + ps * 1.55], fill=(60, 66, 44, 255))
    # ---- sea: darker with distance, shimmer under the sun, wave dashes
    sea = vgrad(S, int(S - HZ) + 1, (86, 106, 88), (28, 44, 40)).convert('RGBA')
    sky.alpha_composite(sea, (0, int(HZ)))
    d = ImageDraw.Draw(sky)
    for k in range(9):                                     # glitter path under the sun
        y = HZ + S * (0.008 + 0.02 * k * (1 + k * 0.1))
        w = S * (0.04 + 0.018 * k)
        d.line([(c - w, y), (c + w, y)], fill=(236, 214, 140, 150 - k * 12), width=max(2, S // 450))
    for k in range(5):
        y = HZ + S * (0.06 + 0.055 * k)
        for x0 in range(int(S * 0.04) + (k * 53) % 90, S, int(S * 0.11)):
            d.line([(x0, y), (x0 + S * 0.045, y)], fill=(108, 132, 112, 180), width=max(2, S // 500))
    # distant hills on the horizon
    d.polygon([(0, HZ), (S * 0.08, HZ - S * 0.02), (S * 0.16, HZ - S * 0.035), (S * 0.24, HZ - S * 0.015), (S * 0.30, HZ)],
              fill=(92, 104, 72, 255))
    d.polygon([(S * 0.70, HZ), (S * 0.78, HZ - S * 0.03), (S * 0.86, HZ - S * 0.045), (S * 0.95, HZ - S * 0.02), (S, HZ)],
              fill=(92, 104, 72, 255))
    # ---- island: foam, beach, rock cliffs, grassy hill lit from the sun, pines, a hut, a dock, the lighthouse
    iy = S * 0.735
    foam = [(S * 0.17, iy + S * 0.012), (S * 0.27, iy - S * 0.035), (S * 0.40, iy - S * 0.058), (S * 0.52, iy - S * 0.07),
            (S * 0.66, iy - S * 0.055), (S * 0.77, iy - S * 0.03), (S * 0.85, iy + S * 0.012), (S * 0.5, iy + S * 0.03)]
    d.polygon(foam, fill=(196, 210, 188, 255))
    beach = [(p[0] + (c - p[0]) * 0.03, p[1] + S * 0.004) for p in foam]
    d.polygon(beach, fill=SAND + (255,))
    rock = [(S * 0.22, iy), (S * 0.30, iy - S * 0.05), (S * 0.42, iy - S * 0.075), (S * 0.53, iy - S * 0.095),
            (S * 0.65, iy - S * 0.075), (S * 0.75, iy - S * 0.045), (S * 0.80, iy), (S * 0.5, iy + S * 0.012)]
    d.polygon(rock, fill=(112, 104, 88, 255))
    d.polygon([(S * 0.53, iy - S * 0.095), (S * 0.65, iy - S * 0.075), (S * 0.75, iy - S * 0.045), (S * 0.80, iy),
               (S * 0.62, iy + S * 0.006)], fill=(86, 80, 68, 255))                        # cliff shade
    hill = [(S * 0.25, iy - S * 0.02), (S * 0.32, iy - S * 0.07), (S * 0.42, iy - S * 0.10), (S * 0.53, iy - S * 0.125),
            (S * 0.63, iy - S * 0.105), (S * 0.72, iy - S * 0.07), (S * 0.77, iy - S * 0.03), (S * 0.5, iy - S * 0.01)]
    d.polygon(hill, fill=GREEN + (255,))
    d.polygon([(S * 0.53, iy - S * 0.125), (S * 0.63, iy - S * 0.105), (S * 0.72, iy - S * 0.07), (S * 0.77, iy - S * 0.03),
               (S * 0.56, iy - S * 0.02)], fill=GREEN_LO + (255,))                         # shaded side
    for k in range(10):                                    # rock strata on the cliff
        x = S * (0.30 + 0.05 * k)
        d.line([(x, iy - S * 0.008), (x + S * 0.02, iy - S * 0.03)], fill=(70, 64, 54, 255), width=max(2, S // 700))
    # dock and a boat on the left
    d.rectangle([S * 0.14, iy - S * 0.004, S * 0.25, iy + S * 0.004], fill=(110, 84, 54, 255))
    for k in range(4):
        x = S * (0.15 + 0.03 * k)
        d.rectangle([x, iy, x + S * 0.004, iy + S * 0.02], fill=(80, 60, 40, 255))
    d.chord([S * 0.155, iy + S * 0.004, S * 0.215, iy + S * 0.03], 0, 180, fill=(150, 72, 50, 255))
    # hut
    hx0, hy0 = S * 0.36, iy - S * 0.088
    d.rectangle([hx0, hy0, hx0 + S * 0.05, hy0 + S * 0.035], fill=(196, 176, 130, 255))
    d.polygon([(hx0 - S * 0.008, hy0), (hx0 + S * 0.025, hy0 - S * 0.025), (hx0 + S * 0.058, hy0)], fill=(140, 60, 44, 255))
    d.rectangle([hx0 + S * 0.02, hy0 + S * 0.014, hx0 + S * 0.03, hy0 + S * 0.035], fill=(60, 44, 30, 255))
    # lighthouse on the right cliff
    lx, ly = S * 0.70, iy - S * 0.07
    d.polygon([(lx - S * 0.018, ly), (lx + S * 0.018, ly), (lx + S * 0.012, ly - S * 0.13), (lx - S * 0.012, ly - S * 0.13)],
              fill=(232, 226, 210, 255))
    for k in range(3):
        y0 = ly - S * (0.025 + 0.04 * k)
        d.polygon([(lx - S * 0.0175 + k * S * 0.002, y0), (lx + S * 0.0175 - k * S * 0.002, y0),
                   (lx + S * 0.016 - k * S * 0.002, y0 - S * 0.014), (lx - S * 0.016 + k * S * 0.002, y0 - S * 0.014)],
                  fill=(176, 58, 44, 255))
    d.rectangle([lx - S * 0.016, ly - S * 0.15, lx + S * 0.016, ly - S * 0.13], fill=(60, 60, 54, 255))
    d.rectangle([lx - S * 0.011, ly - S * 0.147, lx + S * 0.011, ly - S * 0.133], fill=(255, 226, 130, 255))
    d.polygon([(lx - S * 0.02, ly - S * 0.15), (lx + S * 0.02, ly - S * 0.15), (lx, ly - S * 0.17)], fill=(60, 60, 54, 255))
    beam = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(beam).polygon([(lx, ly - S * 0.14), (S * 0.98, ly - S * 0.20), (S * 0.98, ly - S * 0.11)],
                                 fill=(255, 230, 150, 45))
    sky.alpha_composite(beam.filter(ImageFilter.GaussianBlur(S / 200)))
    d = ImageDraw.Draw(sky)
    for tx, th, sh in ((0.29, 0.07, 0), (0.33, 0.095, 0), (0.45, 0.11, 0), (0.49, 0.13, 1), (0.53, 0.10, 1),
                       (0.58, 0.115, 1), (0.62, 0.085, 1), (0.42, 0.075, 0)):
        base = iy - S * 0.03 - S * 0.08 * (1 - abs(tx - 0.53) / 0.28)
        _pine(d, S * tx, base, S * th, (66, 86, 50, 255) if not sh else (58, 76, 44, 255), (44, 58, 34, 255))
    out.paste(sky, (0, 0), field)
    # ---- parachute: ram-air canopy, shaded cells, open cell mouths, rib seams, fanning lines
    d = ImageDraw.Draw(out)
    cx, cy, rw, rh = c, S * 0.36, S * 0.285, S * 0.15
    cells = 9
    def arcpt(u, rr=1.0, dy=0.0):                         # u 0..1 across the arch
        a = math.pi + math.pi * u
        return (cx + math.cos(a) * rw * rr, cy + math.sin(a) * rh * rr + dy)
    thick = S * 0.045
    for k in range(cells):
        u0, u1 = k / cells, (k + 1) / cells
        top = [arcpt(u0 + (u1 - u0) * j / 8) for j in range(9)]
        bot = [arcpt(u1 - (u1 - u0) * j / 8, 0.93, thick) for j in range(9)]
        base = GOLD if k % 2 == 0 else SAND
        edge = abs((u0 + u1) / 2 - 0.5) * 2                # darker towards the tips (curving away)
        col = lerp(base, (90, 70, 30), edge * 0.45)
        d.polygon(top + bot, fill=col + (255,))
        # lit upper half of the cell
        mid = [arcpt(u0 + (u1 - u0) * j / 8, 0.975, thick * 0.25) for j in range(9)]
        d.polygon(top + mid[::-1], fill=lerp(col, (255, 240, 190), 0.25) + (255,))
        # rib seam
        d.line([arcpt(u0), arcpt(u0, 0.93, thick)], fill=lerp(col, INK, 0.5) + (255,), width=max(2, S // 500))
        # cell mouth at the front edge
        mouth = [arcpt(u0 + (u1 - u0) * (0.18 + 0.64 * j / 8), 0.93, thick - S * 0.006 * math.sin(math.pi * j / 8))
                 for j in range(9)]                       # a thin slit along the front edge
        d.polygon(mouth + [arcpt(u0 + (u1 - u0) * (0.82 - 0.64 * j / 8), 0.93, thick) for j in range(9)],
                  fill=(52, 40, 22, 255))
    d.line([arcpt(j / 64) for j in range(65)], fill=INK + (255,), width=max(3, S // 180))       # top outline
    d.line([arcpt(j / 64, 0.93, thick) for j in range(65)], fill=INK + (255,), width=max(2, S // 320))
    d.line([arcpt(0), arcpt(0, 0.93, thick)], fill=INK + (255,), width=max(3, S // 220))
    d.line([arcpt(1), arcpt(1, 0.93, thick)], fill=INK + (255,), width=max(3, S // 220))
    # ---- jumper: helmet, pack, harness, arms up on the toggles, legs bent; gold rim light on the sun side
    jx, jy = c, S * 0.575
    shoulders = ((jx - S * 0.03, jy - S * 0.045), (jx + S * 0.03, jy - S * 0.045))
    for k in range(cells + 1):
        u = k / cells
        p = arcpt(u, 0.93, thick)
        sh = shoulders[0] if u < 0.5 else shoulders[1]
        d.line([p, (sh[0], sh[1] - S * 0.05)], fill=(30, 32, 22, 255), width=max(2, S // 900))
    for sh in shoulders:                                   # risers
        d.line([(sh[0], sh[1] - S * 0.05), sh], fill=INK + (255,), width=max(3, S // 300))
    body = INK + (255,)
    d.line([(jx - S * 0.03, jy - S * 0.04), (jx - S * 0.034, jy - S * 0.095)], fill=body, width=S // 85)      # arms up
    d.line([(jx + S * 0.03, jy - S * 0.04), (jx + S * 0.034, jy - S * 0.095)], fill=body, width=S // 85)
    d.ellipse([jx - S * 0.042, jy - S * 0.105, jx - S * 0.026, jy - S * 0.089], fill=body)                  # fists
    d.ellipse([jx + S * 0.026, jy - S * 0.105, jx + S * 0.042, jy - S * 0.089], fill=body)
    d.rounded_rectangle([jx - S * 0.032, jy - S * 0.05, jx + S * 0.032, jy + S * 0.025], radius=S * 0.014, fill=body)
    d.ellipse([jx - S * 0.020, jy - S * 0.088, jx + S * 0.020, jy - S * 0.050], fill=body)                  # head
    d.chord([jx - S * 0.024, jy - S * 0.094, jx + S * 0.024, jy - S * 0.058], 180, 360, fill=(52, 60, 38, 255))   # helmet
    d.rounded_rectangle([jx - S * 0.026, jy - S * 0.044, jx + S * 0.026, jy + S * 0.010], radius=S * 0.01,
                        fill=(48, 54, 34, 255))                                                            # pack
    d.line([(jx - S * 0.03, jy - S * 0.02), (jx + S * 0.03, jy - S * 0.02)], fill=(20, 22, 14, 255), width=S // 300)
    d.line([(jx - S * 0.014, jy + S * 0.02), (jx - S * 0.040, jy + S * 0.055), (jx - S * 0.030, jy + S * 0.090)],
           fill=body, width=S // 70, joint='curve')                                                        # legs
    d.line([(jx + S * 0.014, jy + S * 0.02), (jx + S * 0.034, jy + S * 0.06), (jx + S * 0.038, jy + S * 0.095)],
           fill=body, width=S // 70, joint='curve')
    d.rounded_rectangle([jx - S * 0.044, jy + S * 0.085, jx - S * 0.022, jy + S * 0.098], radius=S * 0.004, fill=body)
    d.rounded_rectangle([jx + S * 0.030, jy + S * 0.090, jx + S * 0.052, jy + S * 0.103], radius=S * 0.004, fill=body)
    rim = (226, 186, 96, 255)                                                                              # rim light
    d.line([(jx + S * 0.031, jy - S * 0.04), (jx + S * 0.031, jy + S * 0.02)], fill=rim, width=max(2, S // 500))
    d.arc([jx - S * 0.024, jy - S * 0.094, jx + S * 0.024, jy - S * 0.058], 290, 350, fill=rim, width=max(2, S // 500))
    # ---- inner shadow round the scene
    edge = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(edge).ellipse([c - R2, c - R2, c + R2, c + R2], outline=(0, 0, 0, 120), width=S // 35)
    edge = edge.filter(ImageFilter.GaussianBlur(S / 110))
    out.alpha_composite(Image.composite(edge, Image.new('RGBA', (S, S), (0, 0, 0, 0)), field))
    # stars on the ring (left, right, and three at the bottom)
    d = ImageDraw.Draw(out)
    for ang in (180, 0, 90, 75, 105):
        a = math.radians(ang)
        rr = (R0 + R1) / 2
        x, y, r = c + math.cos(a) * rr, c + math.sin(a) * rr, S * (0.020 if ang in (0, 180, 90) else 0.014)
        star = [(x + math.cos(math.radians(-90 + i * 36)) * (r if i % 2 == 0 else r * 0.42),
                 y + math.sin(math.radians(-90 + i * 36)) * (r if i % 2 == 0 else r * 0.42)) for i in range(10)]
        d.polygon(star, fill=INK + (255,))
    return out


# ---- stencil block letters: rectangles / polygons on a unit grid (w x 1), t = stroke --------------
T = 0.25
def R_(x0, y0, x1, y1):
    return [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]

LETTERS = {   # width, polygons, stencil gaps (rectangles cut out)
    'S': (0.78, [R_(0.06, 0, 0.78, T), R_(0, 0.05, T, 0.56), R_(0, 0.375, 0.72, 0.625), R_(0.53, 0.44, 0.78, 0.95),
                 R_(0, 0.75, 0.72, 1.0), [(0, 0.05), (0.06, 0), (0.06, T), (0, T)], [(0.72, 0.75), (0.78, 0.95), (0.72, 1)]],
          [R_(0.30, -0.1, 0.35, 0.3), R_(0.43, 0.70, 0.48, 1.1)]),
    'U': (0.78, [R_(0, 0, T, 0.9), R_(0.53, 0, 0.78, 0.9), R_(0.06, 0.75, 0.72, 1.0), [(0, 0.9), (0.06, 0.9), (0.06, 1.0)],
                 [(0.72, 0.9), (0.78, 0.9), (0.72, 1.0)]], [R_(0.365, 0.7, 0.415, 1.1)]),
    'R': (0.80, [R_(0, 0, T, 1), R_(0, 0, 0.72, T), R_(0.53, 0.05, 0.78, 0.5), R_(0, 0.42, 0.72, 0.64),
                 [(0.42, 0.62), (0.68, 0.62), (0.82, 1.0), (0.56, 1.0)], [(0.72, 0), (0.78, 0.05), (0.72, 0.1)]],
          [R_(0.30, -0.1, 0.35, 0.7)]),
    'V': (0.86, [[(0, 0), (0.26, 0), (0.43, 0.72), (0.60, 0), (0.86, 0), (0.56, 1.0), (0.30, 1.0)]],
          [R_(0.405, 0.55, 0.455, 1.1)]),
    'I': (0.25, [R_(0, 0, T, 1)], [R_(-0.1, 0.475, 0.4, 0.525)]),
    'E': (0.70, [R_(0, 0, T, 1), R_(0, 0, 0.70, T), R_(0, 0.39, 0.62, 0.61), R_(0, 0.75, 0.70, 1.0)],
          [R_(0.28, -0.1, 0.33, 1.1)]),
    'O': (0.84, [R_(0.07, 0, 0.77, T), R_(0.07, 0.75, 0.77, 1), R_(0, 0.07, T, 0.93), R_(0.59, 0.07, 0.84, 0.93),
                 [(0, 0.07), (0.07, 0), (0.07, 0.1)], [(0.77, 0), (0.84, 0.07), (0.77, 0.1)],
                 [(0, 0.93), (0.07, 1), (0.07, 0.9)], [(0.77, 1), (0.84, 0.93), (0.77, 0.9)]],
          [R_(0.395, -0.1, 0.445, 0.3), R_(0.395, 0.7, 0.445, 1.1)]),
    'Y': (0.86, [[(0, 0), (0.27, 0), (0.43, 0.36), (0.59, 0), (0.86, 0), (0.555, 0.62), (0.305, 0.62)],
                 R_(0.305, 0.5, 0.555, 1.0)], [R_(0.25, 0.555, 0.61, 0.605)]),
    'A': (0.86, [[(0.30, 0), (0.56, 0), (0.86, 1.0), (0.60, 1.0), (0.43, 0.32), (0.26, 1.0), (0, 1.0)],
                 R_(0.20, 0.58, 0.66, 0.78)], [R_(0.405, -0.1, 0.455, 0.3)]),
    'L': (0.66, [R_(0, 0, T, 1), R_(0, 0.75, 0.66, 1.0)], [R_(0.28, 0.7, 0.33, 1.1)]),
}


def word(text, H, spacing=0.10):
    """Stencil word, H px tall: gold fill (bright top), dark outline, soft shadow. RGBA."""
    pad = int(H * 0.22)
    W = int(sum(LETTERS[ch][0] + spacing for ch in text) * H - spacing * H) + pad * 2
    SS = 4
    m = Image.new('L', (W * SS, (H + pad * 2) * SS), 0)
    d = ImageDraw.Draw(m)
    x = pad
    for ch in text:
        w, polys, gaps = LETTERS[ch]
        for poly in polys:
            d.polygon([((x + px * H) * SS, (pad + py * H) * SS) for px, py in poly], fill=255)
        for g in gaps:
            d.polygon([((x + px * H) * SS, (pad + py * H) * SS) for px, py in g], fill=0)
        x += (w + spacing) * H
    m = m.resize((W, H + pad * 2), Image.LANCZOS)
    size = m.size
    outline = m.filter(ImageFilter.MaxFilter(2 * max(1, H // 18) + 1))
    shadow = outline.filter(ImageFilter.GaussianBlur(H / 16))
    out = Image.new('RGBA', size, (0, 0, 0, 0))
    sh = Image.new('RGBA', size, (0, 0, 0, 0))
    sh.paste(Image.new('RGBA', size, (0, 0, 0, 170)), (0, 0), shadow)
    out.alpha_composite(sh, (max(1, H // 24), max(1, H // 14)))
    out.paste(Image.new('RGBA', size, INK + (255,)), (0, 0), outline)
    fill = vgrad(size[0], size[1], GOLD_HI, GOLD_LO).convert('RGBA')
    out.paste(fill, (0, 0), m)
    return out


def write_bmp32(path, img):
    """Uncompressed 32-bit BMP, bottom-up, BGRA with straight alpha (read by tools/baker/sights.c)."""
    w, h = img.size
    px = img.convert('RGBA').tobytes()
    rows = [px[(h - 1 - y) * w * 4:(h - y) * w * 4] for y in range(h)]
    data = bytearray()
    for r in rows:
        for i in range(0, len(r), 4):
            data += bytes((r[i + 2], r[i + 1], r[i], r[i + 3]))
    import struct
    hdr = struct.pack('<2sIHHI', b'BM', 14 + 40 + len(data), 0, 0, 54)
    info = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 32, 0, len(data), 2835, 2835, 0, 0)
    with open(path, 'wb') as f:
        f.write(hdr + info + data)


def main():
    out_dir = os.path.join(ROOT, 'design', 'logo')
    os.makedirs(out_dir, exist_ok=True)
    b = badge(1024)                                       # user: the picture only, no lettering
    prev = Image.new('RGBA', (1024, 1024), (30, 34, 26, 255))
    prev.alpha_composite(b)
    prev.convert('RGB').save(os.path.join(out_dir, 'logo_preview.png'))
    # 256 x 512 for the game (sights.bin picture size): the badge in the top 256 x 256, the rest clear
    t = Image.new('RGBA', (256, 512), (0, 0, 0, 0))
    t.alpha_composite(b.resize((256, 256), Image.LANCZOS), (0, 0))
    write_bmp32(os.path.join(out_dir, 'logo_title.bmp'), t)
    for dpi, px in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
        dd = os.path.join(ROOT, 'res', 'mipmap-' + dpi)
        os.makedirs(dd, exist_ok=True)
        b.resize((px, px), Image.LANCZOS).save(os.path.join(dd, 'ic_launcher.png'))
    print('logo written')


if __name__ == '__main__':
    main()
