"""THUG Xbox .img.xbx single textures (Gfx/Vita/p_NxTexture.cpp loader).
Header <6I2HI: 2, 0xcccccccc, w, h, depth (0 PSMCT32 / 0x13 PSMT8), 0xcccccccc,
w16, h16, palette bytes; then the palette (BGRA), then the texels, swizzled
(Morton, x bit first) when both sides are powers of two."""
import struct
from PIL import Image

def _order(w, h):
    out = []
    for p in range(w * h):
        hw, hh, x, y, bx, by, bit = w // 2, h // 2, 0, 0, 1, 1, 1
        while hw or hh:
            if hw:
                hw //= 2
                if p & bit: x |= bx
                bx *= 2; bit *= 2
            if hh:
                hh //= 2
                if p & bit: y |= by
                by *= 2; bit *= 2
        out.append(x + y * w)
    return out

def _pot(n): return n and not (n & (n - 1))

def read(path):
    d = open(path, 'rb').read()
    _, _, w, h, depth, _, _, _, pal = struct.unpack('<6I2HI', d[:32])
    o = 32
    palette = d[o:o + pal]; o += pal
    bpp = 4 if depth == 0 else 1
    tex = d[o:o + w * h * bpp]
    lin = [None] * (w * h)
    order = _order(w, h) if _pot(w) and _pot(h) else list(range(w * h))
    for i, dst in enumerate(order):
        if bpp == 1:
            k = tex[i] * 4; px = palette[k:k + 4]
        else:
            px = tex[i * 4:i * 4 + 4]
        b, g, r, a = px
        lin[dst] = (r, g, b, min(255, a * 2) if a <= 128 else a)
    im = Image.new('RGBA', (w, h)); im.putdata(lin)
    return im

def write(path, im, alpha=255):
    im = im.convert('RGBA'); w, h = im.size
    px = list(im.getdata())
    order = _order(w, h) if _pot(w) and _pot(h) else list(range(w * h))
    tex = bytearray(w * h * 4)
    for i, src in enumerate(order):
        r, g, b, a = px[src]
        tex[i * 4:i * 4 + 4] = bytes((b, g, r, a if alpha is None else alpha))
    hdr = struct.pack('<6I2HI', 2, 0xcccccccc, w, h, 0, 0xcccccccc, w, h, 0)
    open(path, 'wb').write(hdr + tex)
