#!/usr/bin/env python3
"""ReTHAWed (THAW PC) zone -> THUG level files, for the desktop port.

    thaw_level_to_thug.py <z_<zone>.pak.wpc> <L> <out Data folder>

writes levels/<L>/<L>.scn.xbx, .col.xbx, .tex.xbx, <L>.qb, <L>_scripts.qb.

The zone pak holds the zone's textures, scene, collision and qb files. THAW
is THUG's engine two games on, so most things map across directly:
 - scene: THAW's per-mesh vertex buffers (pos, normal, colour, uv; stride 36)
   are merged per sector into THUG's streams; strips carry over; materials are
   single-pass with THUG's own flag bits and blend modes. Vertex colours are
   already THUG's 0-128 range.
 - textures: decoded and written as 32-bit (THUG's tex writer).
 - collision: version 10 -> 9. Same objects, vertices, intensities and
   faces; THAW's header has extra fields and its BSP is rebuilt as one leaf
   per object (like the THPS4 converter).
 - qb: THAW's item-tree qb with LZSS scripts -> THUG's token stream. The
   script bytecode is THUG's, except THAW's short-offset if/else.
   <zone>_NodeArray is renamed NodeArray (THUG's LoadNodeArray wants that name). Game objects (CTF flags, crowns:
   THAW models) are made inert. Gap scripts carry over as they are.
   Node names THAW's prefix scripts need (Warehouse's flickering start room)
   are rebuilt and written as checksum-name entries.
 - sounds the scripts play are LoadSound-ed at the end of the zone's
   LoadTerrain, from THUG's own copies (NJ.pre).
Personal use with your own copy of the game data.
"""
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import thaw_qb as Q  # noqa: E402
from thaw_qb import crc  # noqa: E402


# ---------------------------------------------------------------- pak

def read_pak(fn):
    d = open(fn, 'rb').read()
    out = []
    o = 0
    while o + 32 <= len(d):
        t, off, sz, c1, c2, c3, c4, fl = struct.unpack_from('<8I', d, o)
        if t in (0, 0x2cb3ef3b):
            break
        name = ''
        step = 32
        if fl & 0x20:
            name = d[o + 32:o + 192].split(b'\0')[0].decode('latin-1')
            step = 192
        out.append((t, name, d[o + off:o + off + sz]))
        o += step
    return out


T_TEX, T_SCN, T_COL, T_QB, T_QB2, T_QB3 = 0x8bfa5e8e, 0x7ea7357b, 0x72a6d78c, 0x49875607, 0x5d796624, 0xa7f505c4


# ---------------------------------------------------------------- textures

def raw_dxt(d):
    """{checksum: (w, h, THUG dxt, [mip bytes])} for THAW's power-of-two
    DXT1 (fmt 1, 2) and DXT5 (fmt 5) textures, mips cut at 4x4."""
    out = {}
    n = struct.unpack_from('<H', d, 6)[0]
    p = 8
    for _ in range(n):
        ck, w, h, w2, h2, lv, bpp, fm = struct.unpack_from('<IHHHHBBH', d, p + 8)
        fm &= 0xff
        q = p + 24
        levels = []
        for l in range(lv):
            if fm == 0:
                pitch, rows = struct.unpack_from('<HH', d, q); sz = pitch * rows
            else:
                sz, = struct.unpack_from('<I', d, q)
            q += 4
            levels.append(d[q:q + sz]); q += sz
        p = q
        dxt = {1: 1, 2: 1, 5: 5}.get(fm)
        pow2 = lambda v: v & (v - 1) == 0
        if not dxt or not (pow2(w) and pow2(h)) or w < 4 or h < 4:
            continue
        bs = 8 if dxt == 1 else 16
        keep = []
        for i, l in enumerate(levels):
            mw, mh = max(1, w >> i), max(1, h >> i)
            if mw < 4 or mh < 4 or len(l) != (mw // 4) * (mh // 4) * bs:
                break
            keep.append(l)
        if keep:
            out[ck] = (w, h, dxt, keep)
    return out


def convert_tex(path_or_bytes):
    import tempfile
    import thaw_formats as TF
    from xps_to_thug import write_tex
    with tempfile.NamedTemporaryFile(suffix='.tex.wpc', delete=False) as f:
        f.write(path_or_bytes)
        fn = f.name
    try:
        texs = TF.read_tex(fn)
    finally:
        os.unlink(fn)
    # DXT1/DXT5 textures are written as THUG's own DXT (dxt 1 / 5, blocks
    # unswizzled, THAW's mips as they are): a quarter to an eighth of the
    # 32-bit size (Bullring was 99 MB). Others are decoded to 32-bit.
    raw = raw_dxt(path_or_bytes)
    plain = [(ck, img) for ck, (img, fm) in texs.items() if ck not in raw]
    out = fn + '.xbx'
    write_tex(out, plain)
    data = open(out, 'rb').read()
    os.unlink(out)
    if raw:
        n, = struct.unpack_from('<I', data, 4)
        o = bytearray(struct.pack('<2I', 1, n + len(raw)) + data[8:])
        for ck, (w, h, dxt, levels) in raw.items():
            o += struct.pack('<8I', ck, w, h, len(levels), 32, 32, dxt, 0)
            for l in levels:
                o += struct.pack('<I', len(l)) + l
        data = bytes(o)
    alpha = {}
    for ck, (img, fm) in texs.items():
        a = np.array(img.convert('RGBA'))[:, :, 3]
        alpha[ck] = (a < 250).mean() > 0.01
    return data, alpha


# ---------------------------------------------------------------- scene

def material(m, has_alpha):
    """THAW 0x120-byte material -> THUG material record."""
    mc, name, passes = struct.unpack_from('<3I', m, 0)
    flags0, = struct.unpack_from('<I', m, 0x0c)
    pflags, = struct.unpack_from('<I', m, 0x30)
    tex, = struct.unpack_from('<I', m, 0x40)
    col = struct.unpack_from('<4f', m, 0x50)
    blend, fixed = struct.unpack_from('<2I', m, 0x90)
    tile = struct.unpack_from('<2f', m, 0xb0)
    if passes == 0:
        tex, pflags, blend = 0, 0, 0
    pflags &= 0x00001fff & ~(0x1 | 0x2 | 0x800)	# no wibble/animation data carried over
    if tex:
        pflags |= 0x04
    two_sided = bool(flags0 & 0x100) or blend != 0
    acut = 64 if (has_alpha.get(tex) and blend == 0) else 1
    o = struct.pack('<4I', mc, name, 1, acut)
    # THAW's blended layers (signs, stickers, light pools) sit flat on the
    # surface under them; its draw order (0x2c) sorts them, and a z-bias
    # keeps them in front, as THUG's own decals have.
    order, = struct.unpack_from('<f', m, 0x2c)
    deco = blend != 0
    o += struct.pack('<BfBBiBf', 1 if deco else 0, order if deco else 0.0, 0, 1 if two_sided else 0,
                     1 if deco else 0, 0, 0.0)
    rgb = [max(0.0, min(1.0, c / 2)) for c in col[:3]] if passes else [0.5, 0.5, 0.5]
    reg = (blend & 0xffffff) | ((fixed & 0xff) << 32)
    o += struct.pack('<IIB3fQII2fI', tex, pflags, 1 if rgb != [0.5] * 3 else 0, *rgb, reg, 0, 0,
                     tile[0] or 1.0, tile[1] or 1.0, 0x10004)
    o += struct.pack('<IIff', 1, 4, -8.0, -8.0)
    return o


def convert_scn(d, has_alpha):
    sz, = struct.unpack_from('<I', d, 0x24)
    S = 0x20 + sz
    B = S + 8 + struct.unpack_from('<I', d, S + 4)[0]
    nmat, = struct.unpack_from('<H', d, 0x22)
    nsec, o1, o2, _, o3, o4 = struct.unpack_from('<6I', d, B + 0x80)
    mats = [d[0x30 + i * 0x120:0x30 + (i + 1) * 0x120] for i in range(nmat)]
    out = bytearray(struct.pack('<3I', 1, 1, 1))
    out += struct.pack('<I', nmat)
    for m in mats:
        out += material(m, has_alpha)
    out += struct.pack('<i', nsec)
    mo = B + o4
    dt = np.dtype({'names': ['p', 'n', 'c', 'uv'], 'formats': [('<f4', 3), ('<f4', 3), '<u4', ('<f4', 2)],
                   'offsets': [0, 12, 24, 28], 'itemsize': 36})
    sectors = []
    for s in range(nsec):
        scs, = struct.unpack_from('<I', d, B + o1 + 48 * s + 4)
        nm, = struct.unpack_from('<I', d, B + o2 + 0x68 * s + 0x44)
        P = []; C = []; UV = []; meshes = []; base = 0
        for _ in range(nm):
            # first byte: mesh flags (0x00/0x40/0x42), not a tag
            mat, = struct.unpack_from('<I', d, mo + 0x14)
            # Vertex: pos, normal (when 0x10 is set in the format byte @0x40),
            # colour, then 0-2 uv sets (count @0x41). Only the first set is used.
            st = d[mo + 0x18]
            nuv = d[mo + 0x41]
            co = 24 if d[mo + 0x40] & 0x10 else 12
            assert st == co + 4 + 8 * nuv, (st, nuv, d[mo + 0x40])
            nv, = struct.unpack_from('<H', d, mo + 0x26)
            if not nv:			# empty mesh (School II, Minneapolis)
                mo += 0xe0
                continue
            ni, = struct.unpack_from('<I', d, mo + 0x28)
            io, = struct.unpack_from('<I', d, mo + 0x5c)
            vo, = struct.unpack_from('<I', d, mo + 0x7c)
            a = np.frombuffer(d[B + vo:B + vo + nv * st], np.uint8).reshape(-1, st)
            idx = np.array(struct.unpack_from('<%dH' % ni, d, B + io + 4), np.int64) + base
            P.append(a[:, 0:12].copy().view('<f4')); C.append(a[:, co:co + 4].copy().view('<u4')[:, 0])
            UV.append(a[:, co + 4:co + 12].copy().view('<f4') if nuv else np.zeros((nv, 2), np.float32))
            meshes.append((mat, idx))
            base += nv
            mo += 0xe0
        sectors.append(scs)
        P = np.concatenate(P) if P else np.zeros((0, 3), np.float32)
        C = np.concatenate(C) if C else np.zeros(0, np.uint32)
        UV = np.concatenate(UV) if UV else np.zeros((0, 2), np.float32)
        if base > 65535:
            raise ValueError('sector %08x: %d vertices' % (scs, base))
        flags = 0x80000003
        if len(P):
            lo, hi = P.min(0), P.max(0)
        else:
            lo = hi = np.zeros(3)
        c = (lo + hi) / 2
        rad = float(np.linalg.norm(P - c, axis=1).max()) if len(P) else 0.0
        out += struct.pack('<IiII', scs, -1, flags, len(meshes))
        out += struct.pack('<6f', *lo, *hi) + struct.pack('<4f', *c, rad)
        out += struct.pack('<ii', base, 24)
        out += P.astype('<f4').tobytes()
        out += struct.pack('<i', 1) + UV.astype('<f4').tobytes()
        out += C.astype('<u4').tobytes()
        for mat, idx in meshes:
            q = P[np.unique(idx)] if len(idx) else P[:1]
            a, b = q.min(0), q.max(0); mc = (a + b) / 2
            r = float(np.linalg.norm(q - mc, axis=1).max())
            out += struct.pack('<4f', *mc, r) + struct.pack('<6f', *a, *b)
            out += struct.pack('<3I', 0, mat, 1) + struct.pack('<i', len(idx)) + idx.astype('<u2').tobytes()
    out += struct.pack('<i', 0)
    return bytes(out), sectors


# ---------------------------------------------------------------- collision

def convert_col(d, drop=()):
    version, nobj, total_verts, nfl, nfs = struct.unpack_from('<5i', d, 0)
    if version != 10:
        raise ValueError('col version %d, expected 10' % version)
    ob = 80
    objs = []
    for i in range(nobj):
        o = ob + 64 * i
        cs, fla, nv, nf, small, fixed, foff = struct.unpack_from('<IHHHBBI', d, o)
        bbox = d[o + 16:o + 48]
        voff_b, bsp, vidx, _ = struct.unpack_from('<4I', d, o + 48)
        objs.append([cs, fla, nv, nf, small, fixed, foff, bbox, vidx, voff_b])
    vb = (ob + nobj * 64 + 15) & ~15
    # Vertices: 32-bit float ones, then 16-bit fixed ones (1/16 inch from the
    # object's bbox min) for objects flagged 'fixed'. Both are written out
    # as floats (THUG's v9 reader here takes float verts).
    nlv, nsv = struct.unpack_from('<2i', d, 20)
    ib = vb + nlv * 12 + nsv * 6
    fb = (ib + total_verts + 3) & ~3
    verts = np.zeros((total_verts, 3), np.float32)
    for cs, fla, nv, nf, small, fixed, foff, bbox, vidx, voff_b in objs:
        if fixed:
            lo = np.array(struct.unpack_from('<3f', bbox, 0), np.float32)
            v = np.frombuffer(d, '<u2', nv * 3, vb + voff_b).reshape(-1, 3).astype(np.float32) / 16.0 + lo
        else:
            v = np.frombuffer(d, '<f4', nv * 3, vb + voff_b).reshape(-1, 3)
        verts[vidx:vidx + nv] = v
    nfl -= sum(o[3] for o in objs if o[0] in drop and not o[4])
    nfs -= sum(o[3] for o in objs if o[0] in drop and o[4])
    hdr = struct.pack('<8i', 9, nobj, total_verts, nfl, nfs, total_verts, 0, 0)
    obj_out = bytearray(); faces = bytearray(); nodes = bytearray(); fidx = bytearray(); nidx = 0
    for cs, fla, nv, nf, small, fixed, foff, bbox, vidx, voff_b in objs:
        if cs in drop:
            nf = 0
        new_foff = len(faces)
        fsz = 8 if small else 10
        faces += d[fb + foff:fb + foff + nf * fsz]
        bsp_off = len(nodes)
        nodes += struct.pack('<BBHI', 3, 0, nf, nidx)
        fidx += struct.pack('<%dH' % nf, *range(nf))
        nidx += nf
        obj_out += struct.pack('<IHHHBBI', cs, fla, nv, nf, small, 0, new_foff) + bbox
        obj_out += struct.pack('<4I', vidx * 12, bsp_off, vidx, 0)
    out = bytearray(hdr + obj_out)
    out += bytes(((len(out) + 15) & ~15) - len(out))
    out += verts.astype('<f4').tobytes() + d[ib:ib + total_verts]
    out += bytes(((len(out) + 3) & ~3) - len(out))
    out += faces
    if nfl & 1:
        out += bytes(2)
    out += struct.pack('<i', len(nodes)) + nodes + fidx
    return bytes(out)


# ---------------------------------------------------------------- qb

# THAW script functions THUG doesn't have, and THUG's equivalent.
THAW_ONLY = {crc('SpawnScriptNow'): crc('SpawnScript'), crc('SpawnScriptLater'): crc('SpawnScript')}


def fix_code(code):
    """THAW script bytes -> THUG: short if/else -> THUG's if/else."""
    out = bytearray()
    for i, t, b in Q.tokens(code):
        if t == 0x47:
            out.append(0x25)
        elif t == 0x48:
            out.append(0x26)
        elif t == 0x49:
            pass	# case's jump to the next case: THUG's switch skips by itself
        elif t == 0x4a:
            # inline packed struct (THAW) -> THUG's { ... } tokens; THUG's
            # SkipToken spun forever on it (Chicago hung while loading)
            w = W(); w.struct_(Q.packed_struct(code, i)); out += w.o
        elif t == 0x4c:		# wide string -> THUG string
            txt = b[5:].decode('utf-16-le').rstrip('\0').encode('latin-1', 'replace') + b'\0'
            out += b'\x1b' + struct.pack('<I', len(txt)) + txt
        elif t == 0x16 and struct.unpack_from('<I', b, 1)[0] in THAW_ONLY:
            out += b'\x16' + struct.pack('<I', THAW_ONLY[struct.unpack_from('<I', b, 1)[0]])
        else:
            out += b
    return bytes(out)


class W:
    def __init__(s): s.o = bytearray()
    def nl(s): s.o.append(1)
    def name(s, c): s.o += b'\x16' + struct.pack('<I', c)
    def value(s, v):
        o = s.o
        if isinstance(v, Q.Key): s.name(v)
        elif isinstance(v, bool): o += b'\x17' + struct.pack('<i', int(v))
        elif isinstance(v, int): o += b'\x17' + struct.pack('<i', v)
        elif isinstance(v, float): o += b'\x1a' + struct.pack('<f', v)
        elif isinstance(v, str):
            b = v.encode('latin-1') + b'\0'; o += b'\x1b' + struct.pack('<I', len(b)) + b
        elif isinstance(v, tuple) and len(v) == 3: o += b'\x1e' + struct.pack('<3f', *v)
        elif isinstance(v, tuple) and len(v) == 2: o += b'\x1f' + struct.pack('<2f', *v)
        elif isinstance(v, Q.Struct): s.struct_(v)
        elif isinstance(v, list): s.array(v)
        else:
            raise TypeError(type(v))

    def struct_(s, items):
        s.o.append(3)
        for k, v in items:
            if k:
                s.name(k); s.o.append(7)
            s.value(v)
        s.o.append(4)

    def array(s, v):
        s.o.append(5)
        for e in v:
            s.value(e)
        s.o.append(6)


def _looks_struct(v):
    return isinstance(v, Q.Struct)


def qb_to_thug(data, renames=None, node_fix=None, keep=None, extra=None, add=None):
    q = Q.QB(data)
    extra = extra or {}
    renames = renames or {}
    w = W()
    for t, c, v in q.items:
        c = renames.get(c, c)
        if keep is not None and not keep(t, c, v):
            continue
        w.nl()
        if isinstance(v, Q.Script):
            w.o.append(0x23); w.name(c)
            code = fix_code(v.code)
            if c in extra:
                assert code.endswith(b'\x24'), 'script %08x does not end in endscript' % c
                code = code[:-1] + extra[c] + b'\x24'
            w.o += code
            continue
        if node_fix and t == 0x0c and c in node_fix:
            v = node_fix[c](v)
        w.name(c); w.o.append(7)
        if isinstance(v, Q.Struct):
            w.struct_(v)
        else:
            w.value(v)
    for c, code in (add or {}).items():
        if not any(i == c for t, i, v in q.items):
            w.nl(); w.o.append(0x23); w.name(c); w.o += code
    w.nl()
    w.o.append(0)
    return bytes(w.o), q



# ---------------------------------------------------------------- prefixes

def prefix_strings(qbs):
    """Strings passed as prefix = "..." in the zone's scripts."""
    out = set()
    for b in qbs:
        for t, c, v in Q.QB(b).items:
            if not isinstance(v, Q.Script):
                continue
            toks = list(Q.tokens(v.code))
            for k in range(len(toks) - 2):
                (_, a, ab), (_, e, _), (_, st, sb) = toks[k:k + 3]
                if a == 0x16 and struct.unpack_from('<I', ab, 1)[0] == crc('prefix') and e == 7 and st == 0x1b:
                    out.add(sb[5:-1].decode('latin-1'))
    return out


def sector_geometry(d):
    """{sector crc: (positions, mean vertex brightness)} from a THAW scene."""
    sz, = struct.unpack_from('<I', d, 0x24)
    S = 0x20 + sz
    B = S + 8 + struct.unpack_from('<I', d, S + 4)[0]
    nsec, o1, o2, _, o3, o4 = struct.unpack_from('<6I', d, B + 0x80)
    mo = B + o4
    geo = {}
    for s in range(nsec):
        scs, = struct.unpack_from('<I', d, B + o1 + 48 * s + 4)
        nm, = struct.unpack_from('<I', d, B + o2 + 0x68 * s + 0x44)
        P = []; C = []
        for _ in range(nm):
            nv, = struct.unpack_from('<H', d, mo + 0x26)
            if not nv:			# empty mesh (School II, Minneapolis)
                mo += 0xe0
                continue
            vo, = struct.unpack_from('<I', d, mo + 0x7c)
            st = d[mo + 0x18]
            a = np.frombuffer(d[B + vo:B + vo + nv * st], np.uint8).reshape(-1, st)
            P.append(a[:, :12].copy().view(np.float32)); co = 24 if d[mo + 0x40] & 0x10 else 12; C.append(a[:, co:co + 3].astype(float))
            mo += 0xe0
        if P:
            geo[scs] = (np.concatenate(P), float(np.concatenate(C).mean()))
    return geo


def light_dark_names(geo, prefixes):
    """Node names for a lit/unlit room pair.

    THAW finds prefix = "X" nodes by their names, and the shipped qbs carry
    only name checksums. Warehouse's start room is two copies of the same
    geometry, <X>_Light and <X>_Dark, swapped by a flicker script: without
    names both stay drawn and fight (stripes). Copies are found by identical
    vertices; the darker of each pair is _Dark. Returns {crc: name}, to be
    written as THUG checksum-name entries so its prefix lookup finds them."""
    names = {}
    for light in prefixes:
        if not light.endswith('_Light'):
            continue
        dark = light[:-len('_Light')] + '_Dark'
        if dark not in prefixes:
            continue
        keys = list(geo); n = 0
        for i, a in enumerate(keys):
            for b in keys[i + 1:]:
                Pa, Pb = geo[a][0], geo[b][0]
                if a in names or b in names or len(Pa) != len(Pb):
                    continue
                if np.allclose(np.sort(Pa, 0), np.sort(Pb, 0), atol=0.5):
                    lo, hi = (a, b) if geo[a][1] <= geo[b][1] else (b, a)
                    n += 1
                    names[lo] = '%s%02d' % (dark, n)
                    names[hi] = '%s%02d' % (light, n)
        print('%s/%s: %d sector pairs' % (light, dark, n))
    return names


# ---------------------------------------------------------------- sounds

# THUG's sound files, as the level .pre (NJ.pre) holds them: <dir>/sounds/pcm.
THUG_SOUNDS = os.environ.get('THUG_SOUNDS', '/tmp/claude-0/allpre/NJ/sounds/pcm')


# THUG's terrain ids (Gfx/nxflags.h order, which THAW's collision shares) ->
# the THUG script that loads that terrain's sounds (None: THUG has none)
TERRAIN_SCRIPTS = ['SetTerrainDefault', 'SetTerrainConcSmooth', 'SetTerrainConcRough', 'SetTerrainMetalSmooth', 'SetTerrainMetalRough', 'SetTerrainMetalCorrugated', 'SetTerrainMetalGrating', 'SetTerrainMetalTin', 'SetTerrainWood', 'SetTerrainWoodMasonite', 'SetTerrainWoodPlywood', None, None, 'SetTerrainWoodPier', 'SetTerrainBrick', 'SetTerrainTile', 'SetTerrainAsphalt', None, 'SetTerrainGravel', 'SetTerrainSidewalk', 'SetTerrainGrass', 'SetTerrainGrassDried', 'SetTerrainDirt', 'SetTerrainDirtPacked', 'SetTerrainWater', 'SetTerrainIce', 'SetTerrainSnow', 'SetTerrainSand', 'SetTerrainPlexiglass', 'SetTerrainFiberglass', None, None, 'SetTerrainChainlink', None, None, None, None, 'SetTerrainWetConc', None, None, None, 'SetTerrainGrindWire', 'SetTerrainGrindConc', 'SetTerrainGrindRoundMetalPole', 'SetTerrainGrindChainLink', 'SetTerrainGrindMetal', 'SetTerrainGrindWoodRailing', 'SetTerrainGrindWoodLog', 'SetTerrainGrindWood', 'SetTerrainGrindPlastic', 'SetTerrainGrindElectricWire', 'SetTerrainGrindCable', 'SetTerrainGrindChain', 'SetTerrainGrindPlasticBarrier', 'SetTerrainGrindNeonLight', 'SetTerrainGrindGlassMonster', 'SetTerrainGrindBAnyOnTree', 'SetTerrainGrindBrassRail', 'SetTerrainGrindCatwalk', 'SetTerrainGrindTankTurret']


def terrain_load(col, already):
    """SetTerrainX calls for every terrain the collision uses that the zone's
    LoadTerrain doesn't load (Roswell played plywood for the rest)."""
    version, nobj, tv, nfl, nfs, nlv, nsv = struct.unpack_from('<7i', col, 0)
    vb = (80 + nobj * 64 + 15) & ~15
    fb = (vb + nlv * 12 + nsv * 6 + tv + 3) & ~3
    used = set()
    for i in range(nobj):
        cs, fla, nv, nf, small, fixed, foff = struct.unpack_from('<IHHHBBI', col, 80 + 64 * i)
        fsz = 8 if small else 10
        for k in range(nf):
            used.add(struct.unpack_from('<H', col, fb + foff + k * fsz + 2)[0])
    out = bytearray()
    for t in sorted(used):
        n = TERRAIN_SCRIPTS[t] if t < len(TERRAIN_SCRIPTS) else None
        if n and crc(n) not in already:
            out += b'\x16' + struct.pack('<I', crc(n)) + b'\x01'
    return bytes(out)


def level_sounds(qbs):
    """LoadSound lines for the sounds the zone's scripts play.

    THAW loads a zone's sounds itself; THUG levels LoadSound them from their
    own scripts. Only sounds the .pre the level loads (NJ.pre) has can play."""
    have = {}
    for root, _, fs in os.walk(THUG_SOUNDS):
        for f in fs:
            if f.lower().endswith('.pcm'):
                rel = os.path.relpath(os.path.join(root, f[:-4]), THUG_SOUNDS).replace('/', '\\')
                have[crc(f[:-4])] = rel
    played = set()
    for b in qbs:
        for t, c, v in Q.QB(b).items:
            if not isinstance(v, Q.Script):
                continue
            toks = list(Q.tokens(v.code))
            for k in range(len(toks) - 1):
                (_, a, ab), (_, e, eb) = toks[k:k + 2]
                if a == 0x16 and e == 0x16 and struct.unpack_from('<I', ab, 1)[0] in (crc('PlaySound'), crc('Obj_PlaySound')):
                    played.add(struct.unpack_from('<I', eb, 1)[0])
    out = bytearray()
    for c in sorted(played):
        if c in have:
            p = have[c].encode() + b'\x00'
            out += b'\x16' + struct.pack('<I', crc('LoadSound')) + b'\x1b' + struct.pack('<I', len(p)) + p + b'\x01'
        else:
            print('sound %08x: not in THUG\'s sounds, left silent' % c)
    return bytes(out)


# Zones without a LoadTerrain script (Burnside) get Warehouse's terrain set.
DEFAULT_TERRAINS = ['SetTerrainDefault', 'SetTerrainConcSmooth', 'SetTerrainMetalSmooth', 'SetTerrainWood',
                    'SetTerrainWoodMasonite', 'SetTerrainWoodPlywood', 'SetTerrainBrick', 'SetTerrainDirt',
                    'SetTerrainWater', 'SetTerrainChainlink']


def default_load_terrain():
    return b''.join(b'\x01\x16' + struct.pack('<I', crc(n)) for n in DEFAULT_TERRAINS) + b'\x01'


INERT = crc('th4_unused')


# Node classes whose objects need THAW models/particles THUG doesn't have.
INERT_CLASSES = {crc('GameObject'), crc('Pedestrian'), crc('Vehicle'), crc('ParticleObject'),
                 crc('ParticleEmitter')}


def node_fixer(root_structs, sectors=()):
    """Node array fix-up: THAW's node compression and model objects.

    Bigger zones store shared node fields once, as root structs
    (ncomp_LevelGeometry_1 = { Class = LevelGeometry CreatedAtStart ... })
    that nodes name as a bare flag; they are expanded in place. Objects that
    need THAW models (game objects, peds, cars, particles) are made inert, as are LevelObjects whose sector is missing."""
    def expand(fields, depth):
        # Compressed fields can themselves name another root struct.
        e = []
        for k, v in fields:
            if k == 0 and isinstance(v, int) and v in root_structs and depth < 8:
                e += expand(root_structs[v], depth + 1)
            else:
                e.append((k, v))
        return e

    def fix(nodes):
        out = []
        for n in nodes:
            e = expand(n, 0)
            cls = dict((k, v) for k, v in e if k).get(crc('Class'))
            nm = dict((k, v) for k, v in e if k).get(crc('Name'))
            if cls in INERT_CLASSES or (cls == crc('LevelObject') and nm not in sectors):
                e = [(k, Q.Key(INERT) if k == crc('Class') else v) for k, v in e
                     if k not in (crc('Model'),) and not (k == 0 and v == crc('CreatedAtStart'))]
            out.append(Q.Struct(e))
        return out
    return fix


def convert_level(pak, L, dst):
    files = read_pak(pak)
    zone = os.path.basename(pak).split('.')[0]			# z_ware
    o = os.path.join(dst, 'levels', L)
    os.makedirs(o, exist_ok=True)
    tex = next(b for t, n, b in files if t == T_TEX)
    tex_x, alpha = convert_tex(tex)
    open(os.path.join(o, L + '.tex.xbx'), 'wb').write(tex_x)
    scn, sectors = convert_scn(next(b for t, n, b in files if t == T_SCN), alpha)
    open(os.path.join(o, L + '.scn.xbx'), 'wb').write(scn)
    col = convert_col(next(b for t, n, b in files if t == T_COL))
    open(os.path.join(o, L + '.col.xbx'), 'wb').write(col)
    renames = {crc(zone + '_NodeArray'): crc('NodeArray')}
    qbs = {n: b for t, n, b in files if n.endswith('.qb.wpc')}
    main = next(b for n, b in qbs.items() if n.endswith('/%s.qb.wpc' % zone))
    snd = level_sounds(qbs.values())
    lt = next((v for t, c, v in Q.QB(main).items if c == crc('LoadTerrain') and isinstance(v, Q.Script)), None)
    already = set(struct.unpack_from('<I', b, 1)[0] for i, tk, b in Q.tokens(lt.code) if tk == 0x16) if lt else \
        set(crc(n) for n in DEFAULT_TERRAINS)
    snd = terrain_load(next(b for t, n, b in files if t == T_COL), already) + snd
    roots = {c: v for t, c, v in Q.QB(main).items if isinstance(v, Q.Struct)}
    q, _ = qb_to_thug(main, renames, {crc('NodeArray'): node_fixer(roots, set(sectors))},
                      extra={crc('LoadTerrain'): snd} if snd else None,
                      add={crc('LoadTerrain'): default_load_terrain() + (snd or b'') + b'\x24'})
    scn_raw = next(b for t, n, b in files if t == T_SCN)
    names = light_dark_names(sector_geometry(scn_raw), prefix_strings(qbs.values()))
    if names:
        # THUG reads node names from checksum-name entries in the node qb.
        q = q[:-1] + b''.join(b'\x2b' + struct.pack('<I', c) + nm.encode() + b'\x00'
                              for c, nm in sorted(names.items())) + b'\x00'
    open(os.path.join(o, L + '.qb'), 'wb').write(q)
    sc = next((b for n, b in qbs.items() if n.endswith('/%s_scripts.qb.wpc' % zone)), None)
    # The zone's setup script (Warehouse's light flicker) runs as the level's
    # setup_script, which the game's level struct names <L>_setup.
    s, _ = qb_to_thug(sc, {crc(zone + '_setup'): crc(L + '_setup')}) if sc else (b'\x01\x00', None)
    open(os.path.join(o, L + '_scripts.qb'), 'wb').write(s)
    print('%s: %d sectors, %d bytes scene, %d bytes collision -> %s' % (L, len(sectors), len(scn), len(col), o))


if __name__ == '__main__':
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    convert_level(*sys.argv[1:4])
