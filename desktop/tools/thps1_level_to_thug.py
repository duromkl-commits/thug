#!/usr/bin/env python3
"""THPS1 (PS1) level -> THUG level files, for levels ReTHAWed never remade
(Streets, San Francisco: sksf).

    thps1_level_to_thug.py <disc dir> <stem, e.g. sksf> <L, e.g. rt_th1sf> <out Data dir>

writes levels/<L>/<L>.scn.xbx, .tex.xbx, .col.xbx, <L>.qb, <L>_scripts.qb.

Sources (the PS1 disc files, thps1/disc):
 - <stem>.psx: the level's objects, one model each (v4 .psx, as
   thps1_objects.read_psx reads it). Model verts are PS1 units (Y down),
   object positions /4096 the same units.
 - <stem>_l.psx: the textures (4/8 bpp paletted; colour 0x0000 = clear).
 - <stem>_t.trg: restarts (type 8), rail points (10) and rail links (11).

Port coordinates: port = S * (x, -y, -z), S = 0.353, the scale of THUG's own
remake of a THPS1 level (Old Downhill Jam 0.3529) and of ReTHAWed's
Warehouse (0.3533) and Roswell (0.3528). (x,-y,-z) is a rotation, so the
PS1 winding carries over: PS1 faces front-face opposite to THUG's, so each
triangle is written reversed.

Face layout (v4, worked out from sksf.psx): u16 flags, u16 size, 4 x u8
vertex, u32 colour (rgb + GPU code; with flag 0x800 4 x u8 'RGBs' indices,
gouraud), u16 plane, u16 surface, then if textured (flags & 3) u32 texture
index (into the .psx texture-name list) and 4 x (u8 u, u8 v); 0x20 adds 4
bytes. Flags: 0x10 triangle, 0x40 semi-transparent, 0x80 invisible
(collision only), 0x800 gouraud. Surface: 0x1 not collidable (tree
billboards, lamps, shadows), 0x20 vert (quarterpipe curves), 0x80/0x100 on
walls (wallride), bits 9-12 terrain.
Personal use with your own copy of the game data.
"""
import os
import struct
import sys
import zlib

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from thps1_objects import read_psx  # noqa: E402
from PIL import Image  # noqa: E402
from xps_to_thug import write_tex, strip  # noqa: E402

S = 0.353


def crc(s):
    return (zlib.crc32(s.lower().encode()) ^ 0xffffffff) & 0xffffffff


def _u(f, d, o):
    return struct.unpack_from('<' + f, d, o)


def port(p):
    p = np.asarray(p, float)
    return p * np.array([S, -S, -S])


# ---------------------------------------------------------------- reading

def read_level(disc, stem):
    d = open(os.path.join(disc, stem + '.psx'), 'rb').read()
    tag_start, n = _u('2I', d, 4)
    objs = []
    o = 12
    for _ in range(n):
        fl, x, y, z, _a, _b, mi = _u('IiiiIHH', d, o)
        objs.append(dict(flags=fl, pos=np.array((x, y, z), float) / 4096.0, model=mi))
        o += 36
    nm = _u('I', d, o)[0]
    moffs = _u('%dI' % nm, d, o + 4)
    models = []
    for p in moffs:
        fl, nv, nn, nf = _u('4H', d, p); p += 28
        V = np.array([_u('3h', d, p + 8 * j) for j in range(nv)], float).reshape(-1, 3); p += 8 * nv
        N = np.array([_u('3h', d, p + 8 * j) for j in range(nn)], float).reshape(-1, 3) / 4096.0; p += 8 * nn
        F = []
        for _ in range(nf):
            bf, ln = _u('HH', d, p)
            vi = _u('4B', d, p + 4)
            col = _u('4B', d, p + 8)
            pl, sf = _u('HH', d, p + 12)
            tex = uv = None
            if bf & 3:
                tex = _u('I', d, p + 16)[0]
                b = _u('8B', d, p + 20)
                uv = [(b[2 * k], b[2 * k + 1]) for k in range(4)]
            F.append(dict(bf=bf, vi=vi, col=col, plane=N[pl] if pl < nn else None, sf=sf, tex=tex, uv=uv))
            p += ln
        models.append(dict(V=V, F=F))
    # tags ('RGBs' gouraud table), model name checksums, texture names
    p, rgbs = tag_start, []
    while True:
        t = _u('I', d, p)[0]; p += 4
        if t == 0xFFFFFFFF:
            break
        ln = _u('I', d, p)[0]
        if t == 0x73424752:
            rgbs = [tuple(d[p + 4 + 4 * i:p + 7 + 4 * i]) for i in range(ln // 4)]
        p += 4 + ln
    names = _u('%dI' % nm, d, p); p += 4 * nm
    nt = _u('I', d, p)[0]
    tnames = _u('%dI' % nt, d, p + 4)
    lib = read_psx(os.path.join(disc, stem + '_l.psx'))
    return dict(objs=objs, models=models, names=names, tnames=tnames, rgbs=rgbs, texs=lib['texs'])


# ---------------------------------------------------------------- materials / textures

def texture_image(idx, pal):
    """PS1 15-bit paletted texture -> RGBA. Clear: 0x0000 (the PS1's own
    rule) and magenta 0x7c1f, Neversoft's colour key (palette entry 0 of 55
    of Streets' 208 textures: shop signs, stickers, graffiti, fences)."""
    c = np.array(pal, np.uint32)[idx]
    rgba = np.zeros(idx.shape + (4,), np.uint8)
    rgba[..., 0] = (c & 31) * 255 // 31
    rgba[..., 1] = ((c >> 5) & 31) * 255 // 31
    rgba[..., 2] = ((c >> 10) & 31) * 255 // 31
    clear = (c == 0) | ((c & 0x7fff) == 0x7c1f)
    rgba[..., 3] = np.where(clear, 0, 255)
    if clear.any() and not clear.all():		# no key colour fringe in the mips
        rgba[clear, :3] = rgba[~clear, :3].mean(0).astype(np.uint8)
    return Image.fromarray(rgba, 'RGBA')


BLEND_FIXED = 6


def material(mc, tex, acut, blend):
    """THUG material record, single pass (thaw_level_to_thug.material's layout)."""
    o = struct.pack('<4I', mc, mc, 1, acut)
    o += struct.pack('<BfBBiBf', 1 if blend else 0, 1.0 if blend else 0.0, 0, 0, 1 if blend else 0, 0, 0.0)
    pflags = 0x04 if tex else 0
    reg = (BLEND_FIXED | (64 << 32)) if blend else 0	# PS1 semi-transparency 0.5 B + 0.5 F
    o += struct.pack('<IIB3fQII2fI', tex, pflags, 0, 0.5, 0.5, 0.5, reg, 0, 0, 1.0, 1.0, 0x10004)
    o += struct.pack('<IIff', 1, 4, -8.0, -8.0)
    return o


# ---------------------------------------------------------------- terrain

# PS1 surface bits 9-12 -> THUG terrain (index into thaw_level_to_thug's
# TERRAIN_SCRIPTS), picked from the textures each id is drawn with in Streets:
# 0/13 concrete, 2 plaza tiles, 3 planter dirt, 4 road, 5 grass, 6 rough
# concrete, 8 brick, 9 signs (metal), 11 sidewalk, 15 wood.
PS1_TERRAIN = {0: 1, 2: 15, 3: 22, 4: 16, 5: 20, 6: 2, 8: 14, 9: 3, 11: 19, 13: 1, 15: 8}
DEFAULT_TERRAIN = 1	# TERRAIN_CONCSMOOTH


def terrain(sf):
    return PS1_TERRAIN.get((sf >> 9) & 15, DEFAULT_TERRAIN)


# ---------------------------------------------------------------- build

def build(lv, L):
    """-> (scn bytes, col bytes, textures [(crc, img)], sector crcs)."""
    texc = {}			# PS1 texture name crc -> (THUG crc, w, h, has clear pixels)
    textures = []
    mats = {}			# (tex crc, blend, acut) -> material crc
    mat_bytes = []

    def mat_for(tname, blend):
        tc, acut = 0, 1
        if tname is not None:
            if tname not in texc:
                idx, pal = lv['texs'][tname]
                img = texture_image(idx, pal)
                clear = bool((np.array(img)[:, :, 3] == 0).any())
                texc[tname] = (crc('%s_t%08x' % (L, tname)), idx.shape[1], idx.shape[0], clear)
                textures.append((texc[tname][0], img))
            tc = texc[tname][0]
            acut = 64 if texc[tname][3] else 1
        k = (tc, blend, acut)
        if k not in mats:
            mats[k] = crc('%s_m%d' % (L, len(mats)))
            mat_bytes.append(material(mats[k], tc, acut, blend))
        return mats[k]

    sec_out = bytearray()
    col_objs = []
    sectors = []
    for oi, ob in enumerate(lv['objs']):
        m = lv['models'][ob['model']]
        cs = lv['names'][oi]
        base = ob['pos']
        P, UV, C, meshes = [], [], [], {}
        cV, cF = [], []		# collision verts (port) and faces (i0, i1, i2, flags, terrain)
        vmap = {}
        for f in m['F']:
            bf, sf = f['bf'], f['sf']
            corners = [0, 1, 2] if bf & 0x10 else [0, 1, 2, 3]
            wp = [port(base + m['V'][f['vi'][k]]) for k in corners]
            # collision
            if not sf & 1:
                ids = []
                for k in corners:
                    vi = f['vi'][k]
                    if vi not in vmap:
                        vmap[vi] = len(cV); cV.append(port(base + m['V'][vi]))
                    ids.append(vmap[vi])
                fl = 0
                n = f['plane']
                ny = -n[1] if n is not None else 0.0		# port Y up
                if sf & 0x20:
                    fl |= 0x08				# mFD_VERT
                elif abs(ny) < 0.35 and sf & 0x180:
                    fl |= 0x04				# mFD_WALL_RIDABLE
                if bf & 0x80:
                    fl |= 0x1000			# mFD_INVISIBLE
                t = terrain(sf)
                tris = [(ids[0], ids[2], ids[1])] + ([(ids[1], ids[2], ids[3])] if len(ids) == 4 else [])
                for a, b, c in tris:
                    if len({a, b, c}) == 3:
                        cF.append((a, b, c, fl, t))
            # render
            if bf & 0x80:
                continue
            tname = lv['tnames'][f['tex']] if f['tex'] is not None else None
            mc = mat_for(tname, bool(bf & 0x40))
            w = h = 1
            if tname is not None:
                _, w, h, _ = texc[tname]
            ids = []
            for j, k in enumerate(corners):
                P.append(wp[j])
                if f['uv']:
                    u, v = f['uv'][k]
                    UV.append(((u + 0.5) / w, (v + 0.5) / h))
                else:
                    UV.append((0.0, 0.0))
                if bf & 0x800:
                    r, g, b = lv['rgbs'][f['col'][k]]
                else:
                    r, g, b = f['col'][:3]
                C.append(0x80000000 | b | g << 8 | r << 16)
                ids.append(len(P) - 1)
            tl = meshes.setdefault(mc, [])
            tl.append((ids[0], ids[2], ids[1]))
            if len(ids) == 4:
                tl.append((ids[1], ids[2], ids[3]))
        if cF:
            col_objs.append((cs, np.array(cV, np.float32), cF))
        if not P:
            continue
        sectors.append(cs)
        P = np.array(P, np.float32); UV = np.array(UV, np.float32)
        lo, hi = P.min(0), P.max(0); c = (lo + hi) / 2
        rad = float(np.linalg.norm(P - c, axis=1).max())
        sec_out += struct.pack('<IiII', cs, -1, 0x80000003, len(meshes))
        sec_out += struct.pack('<6f', *lo, *hi) + struct.pack('<4f', *c, rad)
        sec_out += struct.pack('<ii', len(P), 24)
        sec_out += P.astype('<f4').tobytes()
        sec_out += struct.pack('<i', 1) + UV.astype('<f4').tobytes()
        sec_out += struct.pack('<%dI' % len(C), *C)
        for mc, tris in meshes.items():
            used = sorted({i for t in tris for i in t})
            q = P[used]; a, b = q.min(0), q.max(0); mcn = (a + b) / 2
            r = float(np.linalg.norm(q - mcn, axis=1).max())
            s = strip(tris)
            sec_out += struct.pack('<4f', *mcn, r) + struct.pack('<6f', *a, *b)
            sec_out += struct.pack('<3I', 0, mc, 1) + struct.pack('<i', len(s)) + struct.pack('<%dH' % len(s), *s)
    scn = bytearray(struct.pack('<3I', 1, 1, 1))
    scn += struct.pack('<I', len(mat_bytes)) + b''.join(mat_bytes)
    scn += struct.pack('<i', len(sectors)) + sec_out + struct.pack('<i', 0)
    return bytes(scn), write_col(col_objs), textures, sectors


def write_col(objs):
    """THUG collision v9 (thaw_level_to_thug.convert_col's output layout):
    float verts, one intensity byte each, 10-byte faces, one BSP leaf per object."""
    total_v = sum(len(v) for _, v, _ in objs)
    total_f = sum(len(f) for _, _, f in objs)
    hdr = struct.pack('<8i', 9, len(objs), total_v, total_f, 0, total_v, 0, 0)
    obj_out = bytearray(); faces = bytearray(); nodes = bytearray(); fidx = bytearray()
    vbase = 0; nidx = 0
    for cs, V, F in objs:
        lo, hi = V.min(0), V.max(0)
        obj_out += struct.pack('<IHHHBBI', cs, 0, len(V), len(F), 0, 0, len(faces))
        obj_out += struct.pack('<8f', *lo, 0.0, *hi, 0.0)
        obj_out += struct.pack('<4I', vbase * 12, len(nodes), vbase, 0)
        for a, b, c, fl, t in F:
            faces += struct.pack('<5H', fl, t, a, b, c)
        nodes += struct.pack('<BBHI', 3, 0, len(F), nidx)
        fidx += struct.pack('<%dH' % len(F), *range(len(F)))
        nidx += len(F)
        vbase += len(V)
    out = bytearray(hdr + obj_out)
    out += bytes(((len(out) + 15) & ~15) - len(out))
    out += np.concatenate([v for _, v, _ in objs]).astype('<f4').tobytes()
    out += bytes([0x80]) * total_v
    out += bytes(((len(out) + 3) & ~3) - len(out))
    out += faces
    if total_f & 1:
        out += bytes(2)
    out += struct.pack('<i', len(nodes)) + nodes + fidx
    return bytes(out)


# ---------------------------------------------------------------- nodes / qb

def trg_nodes(path):
    """The .trg nodes the level needs: restarts (8) with name and yaw, rail
    points (10) and rail links (11) with their links. u16 type, u16 link
    count, links, then (aligned to 4 in the file) 3 x int32 position and
    3 x s16 angles (4096 = 360 degrees; the middle one is the yaw)."""
    d = open(path, 'rb').read()
    n = _u('I', d, 8)[0]
    offs = list(_u('%dI' % n, d, 12)) + [len(d)]
    out = {}
    for i in range(n):
        o = offs[i]
        t = _u('H', d, o)[0]
        if t not in (8, 10, 11):
            continue
        k = _u('H', d, o + 2)[0]
        links = list(_u('%dH' % k, d, o + 4))
        q = (o + 4 + 2 * k + 3) & ~3
        pos = np.array(_u('3i', d, q), float)
        ang = _u('3h', d, q + 12)
        nd = dict(type=t, links=links, pos=pos, yaw=ang[1] * 360.0 / 4096)
        if t == 8:
            e = d.index(b'\0', q + 18)
            nd['name'] = d[q + 18:e].decode('latin-1')
        out[i] = nd
    return out


def restart_kind(name):
    if name.startswith('Ho_'):
        return 'Horse'
    if '2P' in name:
        return 'MultiPlayer'
    return 'Player1'


def build_qb(trg, L, rail_terrain='TERRAIN_METALSMOOTH'):
    """<L>.qb: NodeArray (restarts, rail nodes), LoadTerrain, node names."""
    import thaw_qb as Q
    from thaw_level_to_thug import W, TERRAIN_SCRIPTS
    K = lambda n: Q.Key(Q.crc(n))
    nodes, names, index = [], {}, {}
    rails = sorted(i for i, n in trg.items() if n['type'] in (10, 11))
    restarts = sorted((i for i, n in trg.items() if n['type'] == 8),
                      key=lambda i: (trg[i]['name'] != 'Re_Start_Skate', i))
    seen = set()
    for i in restarts:
        nd = trg[i]
        nm = 'TRG_' + nd['name']
        if nm in seen:
            continue
        seen.add(nm)
        kind = restart_kind(nd['name'])
        title = nd['name'].split('Start_', 1)[-1].replace('_', ' ')
        f = [(K('pos'), tuple(float(v) for v in port(nd['pos']))),
             (K('Angles'), (0.0, float(np.radians(-nd['yaw'])), 0.0)),
             (K('Name'), K(nm)), (K('Class'), K('Restart')), (K('Type'), K(kind)),
             (None, K('CreatedAtStart')),
             (K('RestartName'), '%s: %s' % ({'Player1': 'P1', 'MultiPlayer': 'Multi', 'Horse': 'Horse'}[kind], title)),
             (K('restart_types'), [K(kind)])]
        names[Q.crc(nm)] = nm
        nodes.append(Q.Struct(f))
    base = len(nodes)
    for k, i in enumerate(rails):
        index[i] = base + k
    for k, i in enumerate(rails):
        nd = trg[i]
        nm = '%s_Rail%03d' % (L, k)
        names[Q.crc(nm)] = nm
        f = [(K('pos'), tuple(float(v) for v in port(nd['pos']))), (K('Angles'), (0.0, 0.0, 0.0)),
             (K('Name'), K(nm)), (K('Class'), K('RailNode')), (K('Type'), K('Metal')),
             (None, K('CreatedAtStart')), (K('TerrainType'), K(rail_terrain)), (None, K('TrickObject'))]
        links = [index[j] for j in nd['links'] if j in index and j != i]
        if links:
            f.append((K('Links'), links))
        nodes.append(Q.Struct(f))
    w = W()
    w.nl(); w.name(Q.crc('NodeArray')); w.o.append(7); w.array(nodes)
    # LoadTerrain: the terrains the collision uses
    w.nl(); w.o.append(0x23); w.name(Q.crc('LoadTerrain'))
    for t in sorted(set(PS1_TERRAIN.values()) | {0, DEFAULT_TERRAIN, 3}):
        w.nl(); w.name(Q.crc(TERRAIN_SCRIPTS[t]))
    w.nl(); w.o.append(0x24)
    w.nl()
    q = bytes(w.o) + b''.join(b'\x2b' + struct.pack('<I', c) + nm.encode() + b'\x00' for c, nm in sorted(names.items()))
    return q + b'\x00', len(restarts), len(rails)


def build_scripts(L):
    """<L>_scripts.qb: the level's setup_script (nothing to set up)."""
    import thaw_qb as Q
    return b'\x01\x23\x16' + struct.pack('<I', Q.crc(L + '_setup')) + b'\x01\x24\x01\x00'


if __name__ == '__main__':
    disc, stem, L, out = sys.argv[1:5]
    lv = read_level(disc, stem)
    scn, col, textures, sectors = build(lv, L)
    trg = trg_nodes(os.path.join(disc, stem + '_t.trg'))
    qb, nrs, nrail = build_qb(trg, L)
    o = os.path.join(out, 'levels', L)
    os.makedirs(o, exist_ok=True)
    open(os.path.join(o, L + '.scn.xbx'), 'wb').write(scn)
    open(os.path.join(o, L + '.col.xbx'), 'wb').write(col)
    write_tex(os.path.join(o, L + '.tex.xbx'), textures)
    open(os.path.join(o, L + '.qb'), 'wb').write(qb)
    open(os.path.join(o, L + '_scripts.qb'), 'wb').write(build_scripts(L))
    print('%s: %d sectors, %d textures, %d restarts, %d rail nodes, scn %d, col %d' % (
        L, len(sectors), len(textures), nrs, nrail, len(scn), len(col)))
