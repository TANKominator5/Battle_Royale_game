"""Survive Royale - pack the hand-made sight pictures (and the logo) into assets/sights.bin.

Inputs: design/sights/01..13_*.png (512 x 512 RGBA, from cut_sights.py; 13 is the
pistol red dot) and design/logo/logo_title.bmp (the logo, top 256 x 256 of a
256 x 512 BMP). Writes the shared container (shared/mapfile.h: 128-byte header,
32-byte section entries, 16-byte aligned sections, IEEE CRC32) with one section
SIGSEC_IMAGES = SIGHT_COUNT pictures of SIGHT_W x SIGHT_H RGBA, top row first.
Run by scripts\bake.ps1:  python -P tools/sights/pack_sights.py <out path>
"""
import os, sys, struct, zlib
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MAGIC, VERSION = 0x47495352, 4        # shared/sightsfile.h
W = H = 512
COUNT, LOGO = 14, 13
SIGSEC_IMAGES = 1


def a16(v):
    return (v + 15) & ~15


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
    data = b''.join(i.tobytes() for i in imgs)
    stride = W * H * 4
    off = a16(128 + 32)
    size = a16(off + len(data))
    buf = bytearray(size)
    buf[off:off + len(data)] = data
    struct.pack_into('<IIIIII', buf, 128, SIGSEC_IMAGES, off, len(data), zlib.crc32(data) & 0xFFFFFFFF, COUNT, stride)
    struct.pack_into('<IIIIIIIIII', buf, 0, MAGIC, VERSION, 0, 0, 1000000, 513, 16, 32, 1, 128)
    struct.pack_into('<I', buf, 40, size)
    struct.pack_into('<I', buf, 44, zlib.crc32(bytes(buf[128:])) & 0xFFFFFFFF)
    struct.pack_into('<I', buf, 48, 0)
    struct.pack_into('<I', buf, 48, zlib.crc32(bytes(buf[:128])) & 0xFFFFFFFF)
    with open(out, 'wb') as f:
        f.write(buf)
    print('SIGHTS %s size=%d crc32=%08X %dx%d x %d' % (out, size, zlib.crc32(bytes(buf)) & 0xFFFFFFFF, W, H, COUNT))


if __name__ == '__main__':
    main()
