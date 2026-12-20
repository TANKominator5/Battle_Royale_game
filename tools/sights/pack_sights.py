"""Survive Royale - pack the hand-made sight pictures (and the logo) into assets/sights.bin.

Inputs: design/sights/01..13_*.png (512 x 512 RGBA, from cut_sights.py; 13 is the
pistol red dot) and design/logo/logo_title.bmp (the logo, top 256 x 256 of a
256 x 512 BMP). Writes the shared container (shared/mapfile.h: 128-byte header,
32-byte section entries, 16-byte aligned sections, IEEE CRC32), v5: SIGSEC_INDEX
(per picture: u32 offset, u32 size) and SIGSEC_RUNS (per row: u16 run count, then
u16 x, u16 length and the RGBA bytes of each run of non-zero pixels).
Run by scripts\bake.ps1:  python -P tools/sights/pack_sights.py <out path>
"""
import os, sys, struct, zlib
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MAGIC, VERSION = 0x47495352, 5        # shared/sightsfile.h
W = H = 512
COUNT, LOGO = 14, 13
SIGSEC_INDEX, SIGSEC_RUNS = 2, 3


def a16(v):
    return (v + 15) & ~15


def encode(img):
    """One picture as rows of runs of non-zero pixels (shared/sightsfile.h v5)."""
    nz = img.reshape(H, W, 4).any(axis=2)
    out = bytearray()
    for y in range(H):
        row = np.concatenate([[False], nz[y], [False]]).astype(np.int8)
        d = np.diff(row)
        starts, ends = np.nonzero(d == 1)[0], np.nonzero(d == -1)[0]
        out += struct.pack('<H', len(starts))
        for x0, x1 in zip(starts, ends):
            out += struct.pack('<HH', int(x0), int(x1 - x0))
            out += img[y, x0:x1].tobytes()
    return bytes(out)


def decode(b):
    """The game's decoder (renderer.c sight_decode), for the round-trip check."""
    img = np.zeros((H, W, 4), np.uint8)
    o = 0
    for y in range(H):
        n = struct.unpack_from('<H', b, o)[0]; o += 2
        for _ in range(n):
            x, ln = struct.unpack_from('<HH', b, o); o += 4
            img[y, x:x + ln] = np.frombuffer(b, np.uint8, ln * 4, o).reshape(ln, 4); o += ln * 4
    assert o == len(b)
    return img


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'assets', 'sights.bin')
    d = os.path.join(ROOT, 'design', 'sights')
    files = sorted(f for f in os.listdir(d) if f.endswith('.png'))
    if len(files) != LOGO:
        raise SystemExit('pack_sights: expected %d pictures in %s, found %d' % (LOGO, d, len(files)))
    imgs = []
    for f in files:
        im = Image.open(os.path.join(d, f)).convert('RGBA')
        if im.size != (W, H):
            raise SystemExit('pack_sights: %s is %dx%d, not %dx%d' % (f, im.size[0], im.size[1], W, H))
        imgs.append(np.asarray(im, np.uint8))
    logo = np.zeros((H, W, 4), np.uint8)
    raw = open(os.path.join(ROOT, 'design', 'logo', 'logo_title.bmp'), 'rb').read()   # 32-bit BGRA, bottom-up (keeps alpha)
    po, lw, lh, bpp = struct.unpack_from('<I', raw, 10)[0], struct.unpack_from('<i', raw, 18)[0], struct.unpack_from('<i', raw, 22)[0], raw[28]
    if bpp != 32:
        raise SystemExit('pack_sights: logo_title.bmp must be 32-bit')
    lg = np.frombuffer(raw, np.uint8, lw * lh * 4, po).reshape(lh, lw, 4)[::-1][..., [2, 1, 0, 3]]
    logo[:lh, :lw] = lg
    imgs.append(logo)
    pics = [encode(i) for i in imgs]
    for i, b in zip(imgs, pics):                  # exact round trip through the game's decoder
        if not np.array_equal(decode(b), i):
            raise SystemExit('pack_sights: round trip failed')
    index = bytearray()
    runs = bytearray()
    for b in pics:
        index += struct.pack('<II', len(runs), len(b))
        runs += b
    secs = [(SIGSEC_INDEX, bytes(index), COUNT, 8), (SIGSEC_RUNS, bytes(runs), COUNT, 0)]
    off = a16(128 + 32 * len(secs))
    offs = []
    for _, dat, _, _ in secs:
        offs.append(off); off = a16(off + len(dat))
    size = off
    buf = bytearray(size)
    for k, (sid, dat, cnt, st) in enumerate(secs):
        buf[offs[k]:offs[k] + len(dat)] = dat
        struct.pack_into('<IIIIII', buf, 128 + 32 * k, sid, offs[k], len(dat), zlib.crc32(dat) & 0xFFFFFFFF, cnt, st)
    struct.pack_into('<IIIIIIIIII', buf, 0, MAGIC, VERSION, 0, 0, 1000000, 513, 16, 32, len(secs), 128)
    struct.pack_into('<I', buf, 40, size)
    struct.pack_into('<I', buf, 44, zlib.crc32(bytes(buf[128:])) & 0xFFFFFFFF)
    struct.pack_into('<I', buf, 48, 0)
    struct.pack_into('<I', buf, 48, zlib.crc32(bytes(buf[:128])) & 0xFFFFFFFF)
    with open(out, 'wb') as f:
        f.write(buf)
    print('SIGHTS %s size=%d crc32=%08X %dx%d x %d' % (out, size, zlib.crc32(bytes(buf)) & 0xFFFFFFFF, W, H, COUNT))


if __name__ == '__main__':
    main()
