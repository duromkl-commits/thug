#!/usr/bin/env python3
"""THPS1 (PS1) level objects -> THUG static models, for the THPS1 career's
goal objects (Warehouse boxes, ...).

usage: thps1_objects.py <disc dir> <level> <out Data dir> <name>=<trg node>,<trg node>,... [...]
       <name>=@<psx stem>:<object>,... takes objects of that .psx by index instead

Every trg node listed (a baddy/crate node of <level>_t.trg) is matched to the
object of <level>_o.psx at the same position; its model goes into one THUG
model, models/thps1/<name>.mdl.xbx (<name> may hold a folder: ware_box/ware_box_1) + .tex.xbx, placed in PORT units around
the nodes' centre (the career spawns the model there). The transform is the
level's PS1 -> port fit from thps1/levels/<L>.json ('s', 'F', 't').
Textures come from <level>_l.psx (4/8 bpp paletted, colour 0x0000 = clear),
vertex colours are the PS1 gouraud colours (PS1 0x80 = 1.0 = THUG 0x80).

.psx layout after jayfoxrox/thps2-tools convert-psx.py (THPS1 release = v4).
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xps_to_thug import crc, strip, write_tex, MAT_TEMPLATE  # noqa: E402


def _u(f, d, o):
    return struct.unpack_from('<' + f, d, o)


def read_psx(path):
    d = open(path, 'rb').read()
    ver = _u('H', d, 0)[0]
    tag_start, n = _u('2I', d, 4)
    o = 12
    objs = []
    for _ in range(n):
        fl, x, y, z, _a, _b, mi = _u('IiiiIHH', d, o)
        objs.append(dict(pos=(x, y, z), model=mi))
        o += 36
    nm = _u('I', d, o)[0]; o += 4
    moffs = _u('%dI' % nm, d, o); o += 4 * nm
    models = []
    for p in moffs:
        if ver >= 4:
            fl, nv, nn, nf = _u('4H', d, p); p += 8
        else:
            fl, nv, nn, nf = _u('4I', d, p); p += 16
        p += 20					# radius, bbox, unknown
        V = [_u('3h', d, p + 8 * j) for j in range(nv)]; p += 8 * (nv + nn)
        F = []
        for _ in range(nf):
            bf, ln = _u('HH', d, p)
            q = p + 4
            if ver >= 4:
                vi = _u('4B', d, q); q += 4
            else:
                vi = _u('4H', d, q); q += 8
            cmd = _u('4B', d, q); q += 8	# gpu word, normal, surface flags
            tex = uv = None
            if fl & 1 == 0 and bf & 2:
                tex = _u('I', d, q)[0]; q += 4
            if bf & 1:
                b = _u('8B', d, q); uv = [(b[2 * k], b[2 * k + 1]) for k in range(4)]
            F.append(dict(bf=bf, vi=vi, cmd=cmd, tex=tex, uv=uv))
            p += ln
        models.append(dict(V=V, F=F))
    p, rgbs = tag_start, []
    while True:
        t = _u('I', d, p)[0]; p += 4
        if t == 0xFFFFFFFF:
            break
        ln = _u('I', d, p)[0]
        if t == 0x73424752:			# 'RGBs': gouraud colour table
            rgbs = [tuple(d[p + 4 + 4 * i:p + 7 + 4 * i]) for i in range(ln // 4)]
        p += 4 + ln
    p += 4 * nm					# model name checksums
    nt = _u('I', d, p)[0]; p += 4
    tnames = _u('%dI' % nt, d, p); p += 4 * nt
    pal = {}
    for size in (16, 256):
        k = _u('I', d, p)[0]; p += 4
        for _ in range(k):
            pal[_u('I', d, p)[0]] = _u('%dH' % size, d, p + 4); p += 4 + 2 * size
    ntex = _u('I', d, p)[0]; p += 4
    texs = {}
    for to in _u('%dI' % ntex, d, p):
        _unk, cc, pn, ni, w, h = _u('IIIIHH', d, to)
        q = to + 20
        if cc == 16:
            aw, ah = (w + 3) & ~3, (h + 3) & ~3
            raw = np.frombuffer(d, np.uint8, aw * ah // 2, q)
            idx = np.stack([raw & 15, raw >> 4], 1).reshape(ah, aw)
        elif cc == 256:
            aw, ah = (w + 1) & ~1, (h + 1) & ~1
            idx = np.frombuffer(d, np.uint8, aw * ah, q).reshape(ah, aw)
        else:
            continue
        texs[tnames[ni]] = (idx[:h, :w], pal[pn])
    return dict(objs=objs, models=models, tnames=tnames, texs=texs, rgbs=rgbs)


def texture_image(idx, pal):
    c = np.array(pal, np.uint32)[idx]
    rgba = np.zeros(idx.shape + (4,), np.uint8)
    rgba[..., 0] = (c & 31) * 255 // 31
    rgba[..., 1] = ((c >> 5) & 31) * 255 // 31
    rgba[..., 2] = ((c >> 10) & 31) * 255 // 31
    rgba[..., 3] = np.where(c == 0, 0, 255)
    return Image.fromarray(rgba, 'RGBA')


def trg_positions(path):
    """{node index: PS1 position} for baddy (type 1) nodes: u16 type, u16
    subtype, ..., 3 x int32 at node offset + 12, file-aligned to 4."""
    d = open(path, 'rb').read()
    n = _u('I', d, 8)[0]
    out = {}
    for i, o in enumerate(_u('%dI' % n, d, 12)):
        if _u('H', d, o)[0] == 1:
            out[i] = _u('3i', d, (o + 12 + 3) & ~3)
    return out


def write_mdl(fn, sector_crc, P, UV, C, meshes):
    """markers_to_thug.write_mdl with per-vertex colours (BGRA u32)."""
    o = bytearray(struct.pack('<3I', 1, 1, 1))
    o += struct.pack('<I', len(meshes))
    for mc, tc, _ in meshes:
        m = bytearray(MAT_TEMPLATE)
        struct.pack_into('<II', m, 0, mc, mc)
        struct.pack_into('<I', m, 32, tc)
        o += m
    o += struct.pack('<i', 1)
    mn, mx = P.min(0), P.max(0)
    cen = (mn + mx) / 2
    rad = float(np.linalg.norm(P - cen, axis=1).max())
    o += struct.pack('<IiII', sector_crc, -1, 0x80000003, len(meshes))
    o += struct.pack('<6f', *mn, *mx) + struct.pack('<4f', *cen, rad)
    nv = len(P)
    o += struct.pack('<ii', nv, 24)
    o += P.astype('<f4').tobytes()
    o += struct.pack('<i', 1) + UV.astype('<f4').tobytes()
    o += struct.pack('<%dI' % nv, *C)
    for mc, _, tris in meshes:
        used = sorted({i for t in tris for i in t})
        q = P[used]; a, b = q.min(0), q.max(0); c = (a + b) / 2
        r = float(np.linalg.norm(q - c, axis=1).max())
        s = strip(tris)
        o += struct.pack('<4f', *c, r) + struct.pack('<6f', *a, *b)
        o += struct.pack('<3I', 0, mc, 1) + struct.pack('<i', len(s)) + struct.pack('<%dH' % len(s), *s)
    o += struct.pack('<i', 0)
    open(fn, 'wb').write(o)


def convert(disc, level, out, name, nodes, xf, psx=None):
    """nodes: trg baddy nodes matched to <level>_o.psx objects, or, with
    psx='<file stem>' (e.g. skdown), object indices of that .psx (level
    geometry objects such as Downtown's No Skating signs, which are crates
    of skdown.psx, not _o objects)."""
    o_psx = read_psx(os.path.join(disc, (psx or level + '_o') + '.psx'))
    l_psx = read_psx(os.path.join(disc, level + '_l.psx'))
    s, F, t = xf['s'], np.array(xf.get('F', (1, -1, -1)), float), np.array(xf['t'], float)
    port = lambda p: np.asarray(p, float) * F * s + t
    found = []
    if psx:
        found = [o_psx['objs'][i] for i in nodes]
    else:
        trg = trg_positions(os.path.join(disc, level + '_t.trg'))
    for nd in ([] if psx else nodes):
        tp = np.array(trg[nd], float)
        best = min(o_psx['objs'], key=lambda ob: np.abs(np.array(ob['pos']) / 4096.0 - tp).sum())
        err = np.abs(np.array(best['pos']) / 4096.0 - tp).max()
        assert err < 4, (name, nd, err)
        found.append(best)
    centre = np.mean([port(np.array(ob['pos']) / 4096.0) for ob in found], 0)
    P, UV, C, meshes, textures, texc = [], [], [], {}, [], {}
    for ob in found:
        m = o_psx['models'][ob['model']]
        base = np.array(ob['pos']) / 4096.0
        for f in m['F']:
            if f['bf'] & 0x80 or f['tex'] is None:	# invisible/untextured: none on boxes
                continue
            tname = o_psx['tnames'][f['tex']]
            if tname not in texc:
                idx, pal = l_psx['texs'][tname]
                texc[tname] = (crc('%s_t%d' % (os.path.basename(name), len(textures))), idx.shape[1], idx.shape[0])
                textures.append((texc[tname][0], texture_image(idx, pal)))
            tc, w, h = texc[tname]
            corners = [0, 1, 2] if f['bf'] & 0x10 else [0, 1, 2, 3]
            gouraud = f['bf'] & 0x800
            ids = []
            for k in corners:
                P.append(port(base + m['V'][f['vi'][k]]) - centre)
                u, v = f['uv'][k]
                UV.append(((u + 0.5) / w, (v + 0.5) / h))
                r, g, b = o_psx['rgbs'][f['cmd'][k]] if gouraud else f['cmd'][:3]
                C.append(0x80000000 | b | g << 8 | r << 16)
                ids.append(len(P) - 1)
            tris = meshes.setdefault(tc, [])
            tris.append((ids[0], ids[1], ids[2]))
            if len(ids) == 4:
                tris.append((ids[1], ids[3], ids[2]))
    P = np.array(P, np.float32); UV = np.array(UV, np.float32)
    fn = os.path.join(out, 'models', 'thps1', *name.split('/'))
    os.makedirs(os.path.dirname(fn), exist_ok=True)
    base = os.path.basename(fn)
    ml = [(crc('%s_m%d' % (base, i)), tc, tris) for i, (tc, tris) in enumerate(meshes.items())]
    write_mdl(fn + '.mdl.xbx', crc(base), P, UV, C, ml)
    write_tex(fn + '.tex.xbx', textures)
    return [round(float(v), 1) for v in centre], len(found), len(P), len(textures)


if __name__ == '__main__':
    disc, level, out = sys.argv[1:4]
    xf = json.load(open(os.path.join(disc, '..', 'levels', 'rt_' + level[2:] + '.json')))['transform'] \
        if os.environ.get('XF') is None else json.load(open(os.environ['XF']))
    for a in sys.argv[4:]:
        name, ns = a.split('=')
        psx = None
        if ns.startswith('@'):			# name=@<psx stem>:<object>,<object>
            psx, ns = ns[1:].split(':')
        print(name, *convert(disc, level, out, name, [int(n) for n in ns.split(',')], xf, psx))
