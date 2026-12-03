"""Makes launcher/src/icon.ico (used by the launcher and the game) from docs/images/icon.png.

    python tools/make_ico.py

Every size is an uncompressed bitmap, none PNG: PNG icon entries are compressed data, and compressed data inside an
exe looks packed to machine learning antivirus scores. Windows reads bitmap entries of every size, 256 included.
"""
import os
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZES = [16, 24, 32, 48, 64, 128, 256]


def main():
    src = Image.open(os.path.join(ROOT, 'docs', 'images', 'icon.png')).convert('RGBA')
    out = os.path.join(ROOT, 'launcher', 'src', 'icon.ico')
    src.save(out, format='ICO', sizes=[(s, s) for s in SIZES], bitmap_format='bmp')
    data = open(out, 'rb').read()
    count = struct.unpack('<H', data[4:6])[0]
    for i in range(count):
        w, h, _, _, _, bpp, size, off = struct.unpack('<BBBBHHII', data[6 + 16 * i:22 + 16 * i])
        kind = 'PNG' if data[off:off + 4] == b'\x89PNG' else 'BMP'
        print('%3d x %-3d %2d bit %7d bytes %s' % (w or 256, h or 256, bpp, size, kind))
        if kind != 'BMP':
            print('an entry is PNG: this Pillow cannot write bitmap icons')
            return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
