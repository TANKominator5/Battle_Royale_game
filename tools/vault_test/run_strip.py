"""Filmstrips of the running dumps written by `vault_test.exe assets run ...` (host tool, never in the APK).

  python tools\\vault_test\\run_strip.py DUMP.bin OUT.png --times 0.5,1.0,1.5 --view game
  python tools\\vault_test\\run_strip.py DUMP.bin OUT.png --every 0.05 --from 2 --to 3 --view side --cols 10

Views: back / side (from the right, forward = right of the tile) / front / top (forward = up) are level and
orthographic, in the camera's heading; game is the shoulder camera (the dark line = the bottom edge of the
screen). Left limbs are tinted blue, right limbs orange. Dial: from above, forward = up, red arrow = travel
direction, blue bar = leg_yaw. Rasteriser and mesh code: drop_strip.py.
"""
import argparse
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.dont_write_bytecode = True                    # no __pycache__ in the repo
import drop_strip as ds

ds.INFO[20], ds.INFO[21] = 'phase', 'crouch'     # what run_run in vault_test.c stores there
ds.INFO += ['dir', 'leg_yaw']
CROUCH_DROP = 0.45                                # src/config.h CAM_CROUCH_DROP_M


def shoulder_camera(d, i, pitch):
    """camera_third_person (src/game/camera.c) on open level ground, camera yaw 0, relative to the feet."""
    _, _, f = ds.basis(0.0, pitch)
    drop = CROUCH_DROP * float(d.info['crouch'][i])
    cam = np.array([ds.CAM_RIGHT, ds.CAM_PIVOT_Y + ds.CAM_UP - drop, 0.0]) - f * ds.CAM_BACK
    cam[1] = max(cam[1], 0.25)
    return cam, pitch


ds.game_camera = shoulder_camera


def part_yaws(d, i):
    """Yaw of pelvis, chest and head against the camera, + = right (part yaws are counter-clockwise)."""
    y = d.facing[i] - np.cumsum(d.rot[i, :3, 0])
    return (y + 180.0) % 360.0 - 180.0


def dial(im, x, y, r, d, i):
    dr = ImageDraw.Draw(im)
    dr.ellipse((x - r, y - r, x + r, y + r), outline=(150, 150, 150), fill=(242, 242, 242))
    ly = np.radians(float(d.info['leg_yaw'][i] + d.facing[i]))
    lx, lz = np.sin(ly) * r * 0.8, -np.cos(ly) * r * 0.8
    dr.line((x - lx, y - lz, x + lx, y + lz), fill=(70, 120, 215), width=2)
    sp = float(np.hypot(d.info['vh'][i], d.info['vs'][i]))
    if sp < 0.05:
        return
    ux, uy = float(d.info['vs'][i]) / sp, -float(d.info['vh'][i]) / sp
    tx, ty = x + ux * r, y + uy * r
    dr.line((x - ux * r * 0.5, y - uy * r * 0.5, tx, ty), fill=(200, 40, 25), width=2)
    for s in (-1, 1):
        dr.line((tx, ty, tx - ux * 7 + s * uy * 5, ty - uy * 7 - s * ux * 5), fill=(200, 40, 25), width=2)


def label(d, i, a, font):
    im = Image.new('RGB', (a.tw, 44), 'white')
    dr = ImageDraw.Draw(im)
    g = {k: float(v[i]) for k, v in d.info.items()}
    p, c, h = part_yaws(d, i)
    dr.text((4, 1), '%.2f s  dir %+.0f' % (g['t'], g['dir']), fill='black', font=font)
    dr.text((4, 15), 'leg_yaw %+.0f  phase %.2f' % (g['leg_yaw'], g['phase']), fill=(40, 80, 170), font=font)
    dr.text((4, 29), 'pel %+.0f chest %+.0f head %+.0f' % (p, c, h), fill=(70, 80, 90), font=font)
    dial(im, a.tw - 23, 22, 18, d, i)
    return im


def tile(d, i, a):
    im = ds.draw_tile(d, i, a)
    if a.view == 'game':                          # everything below this line is off the screen
        y = int((1.0 - a.win[2]) / (a.win[3] - a.win[2]) * a.th)
        if 0 <= y < a.th:
            ImageDraw.Draw(im).line((0, y, a.tw, y), fill=(60, 60, 60), width=1)
    return im


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dump'); ap.add_argument('out')
    ap.add_argument('--times', help='comma separated seconds')
    ap.add_argument('--every', type=float, help='one tile every N seconds between --from and --to')
    ap.add_argument('--from', dest='t_from', type=float); ap.add_argument('--to', dest='t_to', type=float)
    ap.add_argument('--view', choices=['back', 'side', 'front', 'top', 'game'], default='back')
    ap.add_argument('--cols', type=int)
    ap.add_argument('--scale', type=float, default=1.0, help='tile size factor')
    ap.add_argument('--pitch', type=float, help='game view: camera pitch, degrees (default -5)')
    ap.add_argument('--orbit', type=float, default=0.0, help='extra camera yaw, degrees (45 with back = three-quarter view)')
    ap.add_argument('--plain', action='store_true', help='mesh colours, no left / right tint')
    ap.add_argument('--angles', action='store_true', help='print the joint angles (yaw, pitch, roll) of every tile')
    a = ap.parse_args()
    d = ds.Dump(a.dump)
    # Everything is drawn in the camera's heading: turn the body by its facing once, here.
    d.facing = d.info['body_yaw'] - d.info['cam_yaw']
    b = np.radians(d.facing)
    R = np.zeros((len(b), 3, 3), 'f4')
    R[:, 0, 0], R[:, 0, 2], R[:, 1, 1], R[:, 2, 0], R[:, 2, 2] = np.cos(b), -np.sin(b), 1.0, np.sin(b), np.cos(b)
    d.bones = np.einsum('nij,npjk->npik', R, d.bones)
    d.info['body_yaw'] = d.info['cam_yaw']

    if a.times:
        times = [float(v) for v in a.times.split(',')]
    else:
        lo = a.t_from if a.t_from is not None else float(d.t[0])
        hi = a.t_to if a.t_to is not None else float(d.t[-1])
        times = list(np.arange(lo, hi + 1e-6, a.every or max((hi - lo) / 11.0, 0.02)))
    if len(times) > 160:
        sys.exit('%d tiles: too many, narrow --from / --to or raise --every' % len(times))

    a.no_chute, a.zoom, a.rig_y = True, 'rig', 0.93
    tw, th, a.ppm = 230, 270, 125.0
    if a.view == 'top':
        th, a.rig_y = 230, 0.0
    a.tw, a.th, a.ppm = int(tw * a.scale), int(th * a.scale), a.ppm * a.scale
    if a.view == 'game':                          # a fixed window round the soldier, in screen heights
        y0, y1, mid, a.pitch = 0.40, 1.42, -0.145, -5.0 if a.pitch is None else a.pitch
        half = 0.5 * (y1 - y0) * a.tw / a.th
        a.win = (mid - half, mid + half, y0, y1)
    else:
        a.pitch = -90.0 if a.view == 'top' else 0.0
    b_view, a.view = a.view, 'back' if a.view == 'top' else a.view

    cols = a.cols or max(1, min(len(times), 1900 // (a.tw + 3)))
    try:
        font = ImageFont.truetype('consola.ttf', 12)
    except OSError:
        font = ImageFont.load_default()
    row_h, rows = 44 + a.th + 4, (len(times) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * (a.tw + 3), rows * row_h), 'white')
    for n, tv in enumerate(times):
        i = int(np.abs(d.t - tv).argmin())
        x, y = (n % cols) * (a.tw + 3), (n // cols) * row_h
        sheet.paste(label(d, i, a, font), (x, y))
        sheet.paste(tile(d, i, a), (x, y + 44))
        if a.angles:
            print('%6.2f s ' % d.t[i] + '  '.join('%s %.0f/%.0f/%.0f' % (ds.PARTS[p], *d.rot[i, p]) for p in range(14) if p not in (3, 4, 5)))
    sheet.save(a.out)
    print('%s: %s view, %d tiles, %d x %d' % (a.out, b_view, len(times), sheet.width, sheet.height))


if __name__ == '__main__':
    main()
