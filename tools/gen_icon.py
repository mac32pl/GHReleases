#!/usr/bin/env python3
"""Rysuje res/app.ico (strzalka pobierania, 16 kolorow - czytelne dla Win95)."""
import struct, sys
PAL = [(0,0,0),(128,0,0),(0,128,0),(128,128,0),(0,0,128),(128,0,128),(0,128,128),(128,128,128),
       (192,192,192),(255,0,0),(0,255,0),(255,255,0),(0,0,255),(255,0,255),(0,255,255),(255,255,255)]
def img(n):
    px = [[None]*n for _ in range(n)]
    for y in range(n):
        for x in range(n):
            u, v = (x+.5)/n*32, (y+.5)/n*32
            d = ((u-16)**2+(v-16)**2)**.5
            if d < 15.5: px[y][x] = 0 if d > 14 else 4
            if (13 < u < 19 and 6 < v < 15) or (14 <= v < 21 and abs(u-16) < 21-v) or (8 < u < 24 and 22.5 < v < 25):
                px[y][x] = 15
    xor = b''; msk = b''; w = ((n*4+31)//32)*4; mw = ((n+31)//32)*4
    for y in reversed(range(n)):
        r = [px[y][x] or 0 for x in range(n)]
        xor += bytes(r[i] << 4 | r[i+1] for i in range(0, n, 2)).ljust(w, b'\0')
        bits = ''.join('1' if px[y][x] is None else '0' for x in range(n))
        msk += int(bits, 2).to_bytes(n//8, 'big').ljust(mw, b'\0')
    return (struct.pack('<IiiHHIIiiII', 40, n, n*2, 1, 4, 0, len(xor+msk), 0, 0, 0, 0)
            + b''.join(bytes((b, g, r, 0)) for r, g, b in PAL) + xor + msk)
ims = [(n, img(n)) for n in (32, 16)]
out = struct.pack('<HHH', 0, 1, len(ims)); off = 6+16*len(ims)
for n, d in ims:
    out += struct.pack('<BBBBHHII', n, n, 16, 0, 1, 4, len(d), off); off += len(d)
open(sys.argv[1], 'wb').write(out + b''.join(d for _, d in ims))
