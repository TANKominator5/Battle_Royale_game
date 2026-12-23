"""Filmstrips of the descent dumps written by `vault_test.exe assets drop ...` (host tool, never in the APK).

  python tools\\vault_test\\drop_strip.py DUMP.bin OUT.png --times 0,0.5,1.0 --view back
  python tools\\vault_test\\drop_strip.py DUMP.bin OUT.png --every 0.1 --from 2 --to 5 --view side --zoom rig

Views: back / side (from the right, forward = right of the tile) / front are level and orthographic, in the
body's own heading; game is the game camera (perspective). Left limbs are tinted blue, right limbs orange.
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

REF_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 'ref', 'crop')
UNITS, STRIDE = 1024.0, 12
PARTS = ['pelvis', 'chest', 'head', 'helmet', 'vest', 'pack', 'uarmL', 'farmL', 'uarmR', 'farmR',
         'thighL', 'shinL', 'thighR', 'shinR', 'rifle', 'shadow']
LEFT, RIGHT = (6, 7, 10, 11), (8, 9, 12, 13)
INFO = ['t', 'h', 'body_yaw', 'cam_yaw', 'fwd', 'side', 'ff', 'ch', 'tilt', 'bank', 'sw', 'open', 'calm', 'state',
        'd_open', 'vy', 'land_t', 'sf', 'ss', 'turn', 'ff_t', 'ch_t', 'air', 'land', 'speed', 'root_y', 'yaw_rate', 'cam_pitch', 'vh', 'vs']
STATE = ['FALL', 'CHUTE', 'GROUND']
# src/config.h and the MATCH_DROP branch of src/platform/main_android.c
FOV, DROP_DIST, CHUTE_DIST, LAND_BLEND_S, LAND_PITCH = 60.0, 5.5, 12.5, 1.4, -8.0
CAM_PIVOT_Y, CAM_BACK, CAM_RIGHT, CAM_UP = 1.5, 1.8, 0.30, 0.30
SS = 2                                          # supersampling
CHUTE_ID = 100


class Mesh:
    def __init__(self, vb, ib):
        v = np.frombuffer(vb, 'u1').reshape(-1, STRIDE)
        p = np.frombuffer(vb, '<i2').reshape(-1, STRIDE // 2)
        self.pos = p[:, :3].astype('f4') / UNITS
        self.part = p[:, 3].astype(int)
        self.rgb = v[:, 8:11].astype('f4')
        self.other, self.wt = (v[:, 11] >> 4).astype(int), (v[:, 11] & 15).astype('f4')[:, None] / 15.0
        self.tri = np.frombuffer(ib, '<u2').reshape(-1, 3).astype(int)
        self.tpart = self.part[self.tri[:, 0]]

    def pose(self, bones):
        """bones (n, 3, 4) in mesh units -> vertices in metres, visible triangles (the P1 shader's joint blend)."""
        def by(idx):
            b = bones[idx]
            return np.einsum('nij,nj->ni', b[:, :, :3], self.pos) + b[:, :, 3] / UNITS
        q = by(self.part) * (1 - self.wt) + by(self.other) * self.wt
        shown = np.abs(bones[:, :, :3]).sum((1, 2)) > 0
        return q, shown[self.tpart]


class Dump:
    def __init__(self, path):
        b = open(path, 'rb').read()
        magic, ver, n, rec, ninfo, npart, nv, ni, cnv, cni, _, _ = np.frombuffer(b, '<u4', 12)
        if magic != 0x504F5244 or ver != 1:
            sys.exit(path + ': not a drop dump')
        o = 48
        def take(size):
            nonlocal o
            o += int(size)
            return b[o - int(size):o]
        self.body = Mesh(take(nv * STRIDE), take(ni * 2))
        self.chute = Mesh(take(cnv * STRIDE), take(cni * 2))
        r = np.frombuffer(b, '<f4', int(n) * int(rec), o).reshape(int(n), int(rec))
        self.info = {k: r[:, i] for i, k in enumerate(INFO)}
        i, p = int(ninfo), int(npart)
        self.rot = r[:, i:i + p * 3].reshape(-1, p, 3)          # yaw, pitch, roll per part
        self.bones = r[:, i + p * 3:i + p * 15].reshape(-1, p, 3, 4)
        self.cbones = r[:, i + p * 15:i + p * 15 + 24].reshape(-1, 2, 3, 4)
        self.t = self.info['t']


def basis(yaw, pitch):
    y, p = np.radians(yaw), np.radians(pitch)
    f = np.array([np.sin(y) * np.cos(p), np.sin(p), -np.cos(y) * np.cos(p)])
    r = np.array([np.cos(y), 0.0, np.sin(y)])
    return r, np.cross(r, f), f


def game_camera(d, i, pitch):
    """Camera position relative to the feet and its pitch, camera yaw = 0 (main_android.c, flat ground)."""
    g = {k: float(v[i]) for k, v in d.info.items()}
    ou = 1.0 - g['d_open']
    op = 1.0 - ou ** 3 if g['state'] > 0 else 0.0
    lt = g['land_t']
    if g['state'] == 2:                                          # the view tilts up while the camera comes in
        dt = 1.0 / 57.42
        s = 0.0
        while s < lt and s < LAND_BLEND_S:
            pitch += (LAND_PITCH - pitch) * dt / (LAND_BLEND_S - s + dt)
            s += dt
    _, _, f = basis(0.0, pitch)
    dist = DROP_DIST + (CHUTE_DIST - DROP_DIST) * op
    cam = np.array([0.0, 1.0 + 3.8 * op, 0.0]) - f * dist
    cam[1] = max(cam[1], -g['h'] + 0.6)
    if g['state'] == 2:
        to = np.array([0.0, CAM_PIVOT_Y, 0.0]) - f * CAM_BACK + np.array([CAM_RIGHT, CAM_UP, 0.0])
        to[1] = max(to[1], -g['h'] + 0.25)
        w = min(lt / LAND_BLEND_S, 1.0)
        cam = cam + (to - cam) * w * w * (3.0 - 2.0 * w)
    return cam, pitch


def raster(P, Z, C, ID, img, idb):
    """Flat triangles, z-buffered in one go. P (n,3,2) pixels, Z (n,3) linear in screen space, smaller = nearer."""
    H, W = idb.shape
    e1, e2 = P[:, 1] - P[:, 0], P[:, 2] - P[:, 0]
    den = e1[:, 0] * e2[:, 1] - e2[:, 0] * e1[:, 1]
    x0 = np.clip(np.floor(P[..., 0].min(1)), 0, W).astype(int); x1 = np.clip(np.ceil(P[..., 0].max(1)), 0, W).astype(int)
    y0 = np.clip(np.floor(P[..., 1].min(1)), 0, H).astype(int); y1 = np.clip(np.ceil(P[..., 1].max(1)), 0, H).astype(int)
    w, h = np.maximum(x1 - x0, 0), np.maximum(y1 - y0, 0)
    n = np.where(np.abs(den) > 1e-9, w * h, 0)
    k = np.repeat(np.arange(len(P)), n)
    off = np.arange(n.sum()) - np.repeat(np.cumsum(n) - n, n)
    px, py = x0[k] + off % np.maximum(w[k], 1), y0[k] + off // np.maximum(w[k], 1)
    gx, gy = px + 0.5 - P[k, 0, 0], py + 0.5 - P[k, 0, 1]
    l = (gx * e2[k, 1] - e2[k, 0] * gy) / den[k]
    m = (e1[k, 0] * gy - gx * e1[k, 1]) / den[k]
    ok = (l >= 0) & (m >= 0) & (l + m <= 1)
    k, l, m = k[ok], l[ok], m[ok]
    pix, z = py[ok] * W + px[ok], Z[k, 0] + l * (Z[k, 1] - Z[k, 0]) + m * (Z[k, 2] - Z[k, 0])
    # Suspension lines are thinner than a pixel: draw their long edges two subpixels wide.
    el = np.stack([np.linalg.norm(P[:, a] - P[:, b], axis=1) for a, b in ((0, 1), (1, 2), (2, 0))], 1)
    longest = el.max(1)
    thin = np.flatnonzero((ID == CHUTE_ID) & (np.abs(den) < longest * 1.6) & (longest > 2) & (longest < 4 * (W + H)))
    if len(thin):
        ea = el[thin].argmax(1); a, b = ea, (ea + 1) % 3
        ns = np.ceil(longest[thin]).astype(int) + 1
        tk = np.repeat(np.arange(len(thin)), ns)
        s = (np.arange(ns.sum()) - np.repeat(np.cumsum(ns) - ns, ns)) / (ns[tk] - 1)
        A, B = P[thin, a][tk], P[thin, b][tk]
        q = A + (B - A) * s[:, None]
        zz = Z[thin, a][tk] * (1 - s) + Z[thin, b][tk] * s
        for ox, oy in ((0, 0), (1, 0), (0, 1)):
            x, y = np.floor(q[:, 0]).astype(int) + ox, np.floor(q[:, 1]).astype(int) + oy
            g = (x >= 0) & (y >= 0) & (x < W) & (y < H)
            pix = np.concatenate([pix, y[g] * W + x[g]]); z = np.concatenate([z, zz[g]]); k = np.concatenate([k, thin[tk][g]])
    order = np.argsort(-z, kind='stable')                        # far to near: the nearest is written last
    pix, k = pix[order], k[order]
    img.reshape(-1, 3)[pix] = C[k]
    idb.reshape(-1)[pix] = ID[k]


def shade(tri3, base, view_dir, up, right):
    n = np.cross(tri3[:, 1] - tri3[:, 0], tri3[:, 2] - tri3[:, 0])
    n /= np.linalg.norm(n, axis=1)[:, None] + 1e-12
    n *= np.where((n * view_dir).sum(1) > 0, -1.0, 1.0)[:, None]  # towards the viewer (two-sided)
    f = view_dir if view_dir.ndim == 1 else view_dir.mean(0)
    light = -0.62 * f + 0.62 * up - 0.48 * right
    light /= np.linalg.norm(light)
    return np.clip(base * (0.50 + 0.72 * np.clip(n @ light, 0, 1))[:, None], 0, 255)


def draw_tile(d, i, a):
    W, H = a.tw * SS, a.th * SS
    g = {k: float(v[i]) for k, v in d.info.items()}
    game = a.view == 'game'
    q, vis = d.body.pose(d.bones[i])
    pel = q[d.body.part == 0].mean(0)
    base = d.body.rgb[d.body.tri].mean(1)
    if not a.plain:
        lum = base.mean(1, keepdims=True)
        base = 40 + 1.15 * base                                  # the baked light is dark on a light page
        for ids, tint in ((LEFT, (70, 120, 215)), (RIGHT, (225, 125, 50))):
            s = np.isin(d.body.tpart, ids)
            base[s] = 0.45 * base[s] + 0.55 * np.array(tint) * (0.55 + lum[s] / 170.0)
    sets = [(q[d.body.tri[vis]], base[vis], d.body.tpart[vis])]
    if g['state'] == 1 and not a.no_chute:
        c, cv = d.chute.pose(d.cbones[i])
        sets.append((c[d.chute.tri[cv]], d.chute.rgb[d.chute.tri].mean(1)[cv], np.full(int(cv.sum()), CHUTE_ID)))
    T, C, ID = (np.concatenate(x) for x in zip(*sets))
    T = T.astype('f8')

    img = np.empty((H, W, 3), 'f4')
    if game:
        b = np.radians(g['body_yaw'] - g['cam_yaw'])
        R = np.array([[np.cos(b), 0, -np.sin(b)], [0, 1, 0], [np.sin(b), 0, np.cos(b)]])
        T, pel = T @ R.T, R @ pel
        cam, pitch = game_camera(d, i, g['cam_pitch'] if a.pitch is None else a.pitch)
        r, u, f = basis(a.orbit, pitch)
        if a.orbit:                                              # look at the same point from another side
            o = np.radians(a.orbit)
            cam = np.array([[np.cos(o), 0, -np.sin(o)], [0, 1, 0], [np.sin(o), 0, np.cos(o)]]) @ cam
        x0, x1, y0, y1 = a.win                                   # window of the 854 x 480 screen, in screen heights
        k = H / (y1 - y0) if a.zoom == 'rig' else None           # pixels per screen height
        foc = 0.5 / np.tan(np.radians(FOV / 2))
        v = T - cam
        z = v @ f
        keep = z.min(1) > 0.15
        T, C, ID, v, z = T[keep], C[keep], ID[keep], v[keep], z[keep]
        sx, sy = v @ r / z * foc, 0.5 - v @ u / z * foc          # screen heights; x from the centre
        if a.zoom == 'body':                                     # magnified round the soldier
            pv = pel - cam
            pz = max(float(pv @ f), 0.3)
            k = a.ppm * SS * pz / foc
            cx, cy = float(pv @ r) / pz * foc, 0.5 - float(pv @ u) / pz * foc
            x0, y0 = cx - W / 2 / k, cy - H / 2 / k
        P = np.stack([(sx - x0) * k, (sy - y0) * k], 2)
        Z = -1.0 / z
        vd = T.mean(1) - cam
        vd /= np.linalg.norm(vd, axis=1)[:, None]
        # sky and ground: the view ray below the horizon hits the ground
        yy = y0 + (np.arange(H) + 0.5) / k
        slope = f[1] + u[1] * (0.5 - yy) / foc
        img[:] = np.where(slope[:, None] < 0, np.float32([222, 229, 214]), np.float32([222, 234, 243]))[:, None, :]
    else:
        yaw = {'back': 0.0, 'side': -90.0, 'front': 180.0}[a.view] + a.orbit
        r, u, f = basis(yaw, a.pitch)
        k = a.ppm * SS
        mid = pel + np.array([0, 0.05, 0]) if a.zoom == 'body' else np.array([0, a.rig_y, 0])
        cx, cy = float(mid @ r), float(mid @ u)
        P = np.stack([W / 2 + (T @ r - cx) * k, H / 2 - (T @ u - cy) * k], 2)
        Z = T @ f
        vd = f
        img[:] = (232, 236, 239)
        plumb = int(W / 2 + (0 - cx) * k)                        # plumb line through the feet point
        if 0 <= plumb < W - 1:
            img[:, plumb:plumb + 1] = (200, 207, 212)
        if abs(a.pitch) < 1e-3:
            gy = int(H / 2 - (-g['h'] - cy) * k)                 # the ground
            if gy < H:
                img[max(gy, 0):] = (188, 199, 170)
    idb = np.full((H, W), -1)
    raster(P, Z, shade(T, C, vd, u, r), ID, img, idb)
    # outline where a body part borders something else: overlapping limbs stay readable
    e = np.zeros((H, W), bool)
    for ax in (0, 1):
        s0, s1 = [slice(None)] * 2, [slice(None)] * 2
        s0[ax], s1[ax] = slice(0, -1), slice(1, None)
        s0, s1 = tuple(s0), tuple(s1)
        A, B = idb[s0], idb[s1]
        diff = (A != B) & (((A >= 0) & (A < CHUTE_ID)) | ((B >= 0) & (B < CHUTE_ID)))
        e[s0] |= diff
    img[e] *= 0.45
    img = img.reshape(a.th, SS, a.tw, SS, 3).mean((1, 3))
    return Image.fromarray(np.clip(img, 0, 255).astype('u1'))


def label(d, i, a, font):
    g = {k: float(v[i]) for k, v in d.info.items()}
    st = int(g['state'])
    im = Image.new('RGB', (a.tw, 44), 'white')
    dr = ImageDraw.Draw(im)
    dr.text((4, 1), '%6.2f s  %s  h %.1f' % (g['t'] - a.t0, STATE[st], g['h']), fill='black', font=font)
    dr.text((4, 15), 'stick f%+.1f s%+.1f  yaw %+.0f/s' % (g['fwd'], g['side'], g['yaw_rate']), fill=(150, 40, 20), font=font)
    dr.text((4, 29), ('tilt %.0f bank %.0f' if st != 1 else 'sw %.0f tilt %.0f bank %.0f open %.2f')
            % ((g['tilt'], g['bank']) if st != 1 else (g['sw'], g['tilt'], g['bank'], g['open'])), fill=(70, 80, 90), font=font)
    x, y, r = a.tw - 22, 21, 16                                  # the stick
    dr.ellipse((x - r, y - r, x + r, y + r), outline=(150, 150, 150), fill=(240, 240, 240))
    kx, ky = x + g['side'] * 11, y - g['fwd'] * 11
    dr.ellipse((kx - 5, ky - 5, kx + 5, ky + 5), fill=(200, 60, 30))
    return im


def ref_tile(tv, a, font):
    path = os.path.join(a.ref_dir, '%05.1f.jpg' % (round(tv * 10) / 10))
    im = Image.new('RGB', (a.tw, a.th + 16), (60, 60, 60))
    if os.path.exists(path):
        p = Image.open(path).convert('RGB').crop(a.ref_box)
        s = min(a.tw / p.width, a.th / p.height)
        p = p.resize((max(1, int(p.width * s)), max(1, int(p.height * s))), Image.LANCZOS)
        im.paste(p, ((a.tw - p.width) // 2, 16 + (a.th - p.height) // 2))
        txt = 'video %05.1f s' % tv
    else:
        txt = 'video %05.1f s: no frame' % tv
    ImageDraw.Draw(im).text((4, 1), txt, fill='white', font=font)
    return im


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dump'); ap.add_argument('out')
    ap.add_argument('--times', help='comma separated seconds')
    ap.add_argument('--every', type=float, help='one tile every N seconds between --from and --to')
    ap.add_argument('--from', dest='t_from', type=float); ap.add_argument('--to', dest='t_to', type=float)
    ap.add_argument('--origin', choices=['start', 'open', 'land'], default='start', help='what time 0 means: the jump, the parachute opening or touchdown')
    ap.add_argument('--view', choices=['back', 'side', 'front', 'game'], default='back')
    ap.add_argument('--zoom', choices=['body', 'rig'], help='body = the soldier (default), rig = with the canopy; game view: rig = the screen (default)')
    ap.add_argument('--cols', type=int)
    ap.add_argument('--pitch', type=float, help='camera pitch, degrees (game: as in the script; other views: 0)')
    ap.add_argument('--orbit', type=float, default=0.0, help='extra camera yaw, degrees (45 with back = three-quarter view)')
    ap.add_argument('--scale', type=float, default=1.0, help='tile size factor')
    ap.add_argument('--window', choices=['crop', 'full'], help='game rig view: the part of the screen the video crops show (default with --ref) or its full height')
    ap.add_argument('--ref', type=float, help='video time of the first tile: adds a row of reference frames')
    ap.add_argument('--ref-box', default='0,0,1000,1100', help='part of the 1000x1100 reference crop to show: x0,y0,x1,y1')
    ap.add_argument('--ref-dir', default=REF_DIR)
    ap.add_argument('--no-chute', action='store_true', help='leave the canopy and lines out')
    ap.add_argument('--plain', action='store_true', help='mesh colours, no left / right tint')
    ap.add_argument('--angles', action='store_true', help='print the joint angles (yaw, pitch, roll) of every tile')
    argv = sys.argv[1:]
    if '--times' in argv[:-1]:                                   # argparse takes "-1,0,1" for an option
        k = argv.index('--times')
        argv[k:k + 2] = ['--times=' + argv[k + 1]]
    a = ap.parse_args(argv)
    a.ref_box = tuple(int(float(v)) for v in a.ref_box.split(','))
    d = Dump(a.dump)
    state = d.info['state']
    a.t0 = 0.0
    if a.origin != 'start':
        hit = np.flatnonzero(state == (1 if a.origin == 'open' else 2))
        if not len(hit):
            sys.exit('the dump has no such event: ' + a.origin)
        a.t0 = float(d.t[hit[0]])
    if a.times:
        times = [float(v) for v in a.times.split(',')]
    else:
        lo = a.t_from if a.t_from is not None else float(d.t[0]) - a.t0
        hi = a.t_to if a.t_to is not None else float(d.t[-1]) - a.t0
        step = a.every or max((hi - lo) / 11.0, 0.02)
        times = list(np.arange(lo, hi + step * 0.25, step))
    if len(times) > 120:
        sys.exit('%d tiles: too many, narrow --from / --to or raise --every' % len(times))
    a.zoom = a.zoom or ('rig' if a.view == 'game' else 'body')
    a.pitch = 0.0 if a.pitch is None and a.view != 'game' else a.pitch
    a.rig_y = 3.35
    if a.zoom == 'body':
        tw, th, a.ppm = 270, 300, 112.0
    elif a.view == 'game':
        tw, th, a.ppm = 400, 440, 0.0
    else:
        tw, th, a.ppm = 380, 350, 38.0
    # The video crops are 500 x 550 of a 1386 x 640 screen: centred, from 14 % down to the bottom edge.
    window = a.window or ('crop' if a.ref is not None else 'full')
    a.win = (-250 / 640, 250 / 640, 90 / 640, 1.0) if window == 'crop' else (-0.4545, 0.4545, 0.0, 1.0)
    a.tw, a.th, a.ppm = int(tw * a.scale), int(th * a.scale), a.ppm * a.scale
    cols = a.cols or max(1, min(len(times), 1900 // a.tw))
    try:
        font = ImageFont.truetype('consola.ttf', 12)
    except OSError:
        font = ImageFont.load_default()
    row_h = 44 + a.th + ((a.th + 16) if a.ref is not None else 0) + 4
    rows = (len(times) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * (a.tw + 3), rows * row_h), 'white')
    for n, tv in enumerate(times):
        i = int(np.abs(d.t - (tv + a.t0)).argmin())
        x, y = (n % cols) * (a.tw + 3), (n // cols) * row_h
        sheet.paste(label(d, i, a, font), (x, y))
        sheet.paste(draw_tile(d, i, a), (x, y + 44))
        if a.ref is not None:
            sheet.paste(ref_tile(a.ref + tv - times[0], a, font), (x, y + 44 + a.th))
        if a.angles:
            print('%6.2f s ' % tv + '  '.join('%s %.0f/%.0f/%.0f' % (PARTS[p], *d.rot[i, p]) for p in range(14) if p not in (3, 4, 5)))
    sheet.save(a.out)
    print('%s: %d tiles, %d x %d' % (a.out, len(times), sheet.width, sheet.height))


if __name__ == '__main__':
    main()
