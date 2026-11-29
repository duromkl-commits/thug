#!/usr/bin/env python3
"""Static props (OBJ or COLLADA, from The Models Resource) -> THUG static
models for the goal givers' floating marker (Element3D, like models/arrow).

usage: markers_to_thug.py <out Data dir> <key> <model.obj|.dae> [<key> <file> ...]

writes models/desktop_mk_<key>/desktop_mk_<key>.mdl.xbx and .tex.xbx. Every
model is scaled so its largest side is the star's (about 64 in), centred on
x/z and stood on y = -5 like the star; unlit (vertex colour 0x80 = 1.0) and
two-sided, like the star."""
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xps_to_thug import crc, strip, write_tex, MAT_TEMPLATE  # noqa: E402

TAILLE = 64.0
# Props that lie flat as modelled (thin in y): stood up on their long side.
STAND = {'cactus_flower', 'fan', 'kunai', 'stitchling', 'revolver'}


def material(mc, tc, alpha):
    m = bytearray(MAT_TEMPLATE)
    struct.pack_into('<II', m, 0, mc, mc)
    struct.pack_into('<I', m, 32, tc)
    m[22] = 1			# no backface culling: flat props show from both sides
    return bytes(m)


def write_mdl(fn, sector_crc, P, UV, meshes):
    """meshes: [(mat_crc, tex_crc, alpha, [tri...])]"""
    o = bytearray(struct.pack('<3I', 1, 1, 1))
    o += struct.pack('<I', len(meshes))
    for mc, tc, al, _ in meshes:
        o += material(mc, tc, al)
    o += struct.pack('<i', 1)
    flags = 0x80000003		# the star's: uv + vertex colours, no normals
    mn = P.min(0); mx = P.max(0); cen = (mn + mx) / 2; rad = float(np.linalg.norm(P - cen, axis=1).max())
    o += struct.pack('<IiII', sector_crc, -1, flags, len(meshes))
    o += struct.pack('<6f', *mn, *mx) + struct.pack('<4f', *cen, rad)
    nv = len(P)
    o += struct.pack('<ii', nv, 24)
    o += P.astype('<f4').tobytes()
    o += struct.pack('<i', 1) + UV.astype('<f4').tobytes()
    o += struct.pack('<%dI' % nv, *([0x80808080] * nv))
    for mc, _, _, tris in meshes:
        used = sorted({i for t in tris for i in t})
        q = P[used]; a = q.min(0); b = q.max(0); c = (a + b) / 2
        r = float(np.linalg.norm(q - c, axis=1).max())
        s = strip(tris)
        o += struct.pack('<4f', *c, r) + struct.pack('<6f', *a, *b)
        o += struct.pack('<3I', 0, mc, 1) + struct.pack('<i', len(s)) + struct.pack('<%dH' % len(s), *s)
    o += struct.pack('<i', 0)
    open(fn, 'wb').write(o)


# --- readers: -> list of (texture path or None, colour, [(p, uv) x3 per tri]) --

def find_file(folder, name):
    if not name:
        return None
    name = name.replace('\\', '/').split('/')[-1]
    for dp, _, fs in os.walk(folder):
        for f in fs:
            if f.lower() == name.lower():
                return os.path.join(dp, f)
    return None


def read_obj(fn):
    folder = os.path.dirname(fn)
    mats = {}
    cur = None
    V, T, groups = [], [], {}
    for l in open(fn, encoding='latin-1'):
        p = l.split()
        if not p:
            continue
        if p[0] == 'mtllib':
            mf = find_file(folder, l.split(None, 1)[1].strip())
            if mf:
                m = None
                for ml in open(mf, encoding='latin-1'):
                    q = ml.split()
                    if not q:
                        continue
                    if q[0] == 'newmtl':
                        m = ml.split(None, 1)[1].strip(); mats[m] = [None, (1, 1, 1)]
                    elif q[0] == 'map_Kd' and m:
                        mats[m][0] = find_file(folder, ml.split(None, 1)[1].strip().split()[-1])
                    elif q[0] == 'Kd' and m:
                        mats[m][1] = tuple(float(x) for x in q[1:4])
        elif p[0] == 'v':
            V.append([float(x) for x in p[1:4]])
        elif p[0] == 'vt':
            T.append([float(x) for x in p[1:3]])
        elif p[0] == 'usemtl':
            cur = l.split(None, 1)[1].strip()
        elif p[0] == 'f':
            idx = []
            for c in p[1:]:
                k = c.split('/')
                vi = int(k[0]); vi = vi - 1 if vi > 0 else len(V) + vi
                ti = None
                if len(k) > 1 and k[1]:
                    ti = int(k[1]); ti = ti - 1 if ti > 0 else len(T) + ti
                idx.append((vi, ti))
            for i in range(1, len(idx) - 1):
                tri = []
                for vi, ti in (idx[0], idx[i], idx[i + 1]):
                    uv = T[ti] if ti is not None else [0, 0]
                    tri.append((V[vi], (uv[0], 1 - uv[1])))
                groups.setdefault(cur, []).append(tri)
    out = []
    for g, tris in groups.items():
        tex, col = mats.get(g, [None, (1, 1, 1)])
        out.append((tex, col, tris))
    return out, 'Y_UP'


def read_dae(fn):
    folder = os.path.dirname(fn)
    t = ET.parse(fn); r = t.getroot()
    ns = {'c': r.tag[1:].split('}')[0]} if r.tag.startswith('{') else {'c': ''}
    q = lambda e, p: e.findall(p.replace('c:', '{%s}' % ns['c']) if ns['c'] else p.replace('c:', ''))
    q1 = lambda e, p: (q(e, p) or [None])[0]
    up = q1(r, './/c:asset/c:up_axis')
    up = up.text.strip() if up is not None else 'Y_UP'
    images = {}
    for im in q(r, './/c:library_images/c:image'):
        f = q1(im, './/c:init_from')
        if f is not None and f.text:
            images[im.get('id')] = f.text.strip()
    effects = {}
    for ef in q(r, './/c:library_effects/c:effect'):
        tex = None
        sams = {}
        for np_ in q(ef, './/c:newparam'):
            s = q1(np_, './/c:surface/c:init_from')
            if s is not None:
                sams[np_.get('sid')] = s.text.strip()
            s2 = q1(np_, './/c:sampler2D/c:source')
            if s2 is not None:
                sams[np_.get('sid')] = sams.get(s2.text.strip(), s2.text.strip())
        tx = q1(ef, './/c:diffuse/c:texture')
        col = (1, 1, 1)
        if tx is not None:
            k = tx.get('texture')
            k = sams.get(k, k); k = sams.get(k, k)
            tex = images.get(k, k)
        cc = q1(ef, './/c:diffuse/c:color')
        if cc is not None:
            col = tuple(float(x) for x in cc.text.split()[:3])
        effects[ef.get('id')] = (tex, col)
    mats = {}
    for m in q(r, './/c:library_materials/c:material'):
        ie = q1(m, './/c:instance_effect')
        mats[m.get('id')] = effects.get(ie.get('url').lstrip('#'), (None, (1, 1, 1)))
    geoms = {g.get('id'): g for g in q(r, './/c:library_geometries/c:geometry')}
    ctrls = {}
    for c in q(r, './/c:library_controllers/c:controller'):
        sk = q1(c, './/c:skin')
        bsm = q1(sk, './/c:bind_shape_matrix')
        M = np.array([float(x) for x in bsm.text.split()]).reshape(4, 4) if bsm is not None else np.eye(4)
        ctrls[c.get('id')] = (sk.get('source').lstrip('#'), M)

    def source(mesh, sid):
        s = [x for x in q(mesh, 'c:source') if x.get('id') == sid][0]
        fa = q1(s, 'c:float_array')
        acc = q1(s, './/c:accessor')
        st = int(acc.get('stride', 1))
        return np.array([float(x) for x in fa.text.split()]).reshape(-1, st)

    out = []

    def geom(gid, M, binds):
        g = geoms[gid]
        mesh = q1(g, 'c:mesh')
        vsrc = {}
        for v in q(mesh, 'c:vertices'):
            for inp in q(v, 'c:input'):
                if inp.get('semantic') == 'POSITION':
                    vsrc[v.get('id')] = inp.get('source').lstrip('#')
        for prim in q(mesh, 'c:triangles') + q(mesh, 'c:polylist') + q(mesh, 'c:polygons'):
            inputs = q(prim, 'c:input')
            stride = max(int(i.get('offset')) for i in inputs) + 1
            pos = uvs = None; po = uo = 0
            for i in inputs:
                sem = i.get('semantic'); src = i.get('source').lstrip('#')
                if sem == 'VERTEX':
                    pos = source(mesh, vsrc.get(src, src)); po = int(i.get('offset'))
                elif sem == 'TEXCOORD' and (i.get('set') in (None, '0') or uvs is None):
                    if uvs is None:
                        uvs = source(mesh, src); uo = int(i.get('offset'))
            P4 = np.c_[pos[:, :3], np.ones(len(pos))] @ M.T
            polys = []
            if prim.tag.endswith('polygons'):
                for pe in q(prim, 'c:p'):
                    a = [int(x) for x in pe.text.split()]
                    polys.append([a[k:k + stride] for k in range(0, len(a), stride)])
            else:
                a = [int(x) for x in q1(prim, 'c:p').text.split()]
                vc = q1(prim, 'c:vcount')
                counts = [int(x) for x in vc.text.split()] if vc is not None else [3] * (len(a) // (3 * stride))
                k = 0
                for n in counts:
                    polys.append([a[(k + j) * stride:(k + j + 1) * stride] for j in range(n)]); k += n
            mname = binds.get(prim.get('material'), prim.get('material'))
            tex, col = mats.get(mname, (None, (1, 1, 1)))
            tris = []
            for pl in polys:
                for j in range(1, len(pl) - 1):
                    tri = []
                    for e in (pl[0], pl[j], pl[j + 1]):
                        uv = uvs[e[uo]][:2] if uvs is not None else (0, 0)
                        tri.append((P4[e[po]][:3], (uv[0], 1 - uv[1])))
                    tris.append(tri)
            texf = find_file(folder, tex) if tex else None
            out.append((texf, col, tris))

    def node(n, M):
        mt = q1(n, 'c:matrix')
        L = np.eye(4)
        if mt is not None:
            L = np.array([float(x) for x in mt.text.split()]).reshape(4, 4)
        else:
            for e in list(n):
                tag = e.tag.split('}')[-1]
                v = [float(x) for x in e.text.split()] if e.text else []
                if tag == 'translate':
                    T = np.eye(4); T[:3, 3] = v; L = L @ T
                elif tag == 'rotate':
                    ax = np.array(v[:3]); ax = ax / (np.linalg.norm(ax) or 1); a = np.radians(v[3])
                    K = np.array([[0, -ax[2], ax[1]], [ax[2], 0, -ax[0]], [-ax[1], ax[0], 0]])
                    R = np.eye(4); R[:3, :3] = np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K; L = L @ R
                elif tag == 'scale':
                    S = np.eye(4); S[0, 0], S[1, 1], S[2, 2] = v; L = L @ S
        W = M @ L
        for ig in q(n, 'c:instance_geometry'):
            binds = {b.get('symbol'): b.get('target').lstrip('#') for b in q(ig, './/c:instance_material')}
            geom(ig.get('url').lstrip('#'), W, binds)
        for ic in q(n, 'c:instance_controller'):
            gid, B = ctrls[ic.get('url').lstrip('#')]
            binds = {b.get('symbol'): b.get('target').lstrip('#') for b in q(ic, './/c:instance_material')}
            geom(gid, B, binds)		# skinned: bind pose as is
        for c in q(n, 'c:node'):
            node(c, W)

    for vs in q(r, './/c:library_visual_scenes/c:visual_scene'):
        for n in q(vs, 'c:node'):
            node(n, np.eye(4))
    return out, up


def convert(out_root, key, fn):
    parts, up = read_obj(fn) if fn.lower().endswith('.obj') else read_dae(fn)
    parts = [p for p in parts if p[2]]
    allp = np.array([v[0] for _, _, tris in parts for t in tris for v in t], float)
    if up == 'Z_UP':
        conv = lambda p: np.array([p[0], p[2], -p[1]])
    elif up == 'X_UP':
        conv = lambda p: np.array([-p[1], p[0], p[2]])
    else:
        conv = lambda p: np.array(p, float)
    if key in STAND:		# lying flat: stood up so the spin shows its face
        c0 = conv
        conv = lambda p: (lambda v: np.array([v[0], -v[2], v[1]]))(c0(p))
    allp = np.array([conv(p) for p in allp])
    mn, mx = allp.min(0), allp.max(0)
    s = TAILLE / max(mx - mn)
    off = np.array([-(mn[0] + mx[0]) / 2, -mn[1], -(mn[2] + mx[2]) / 2])
    name = 'desktop_mk_' + key
    d = os.path.join(out_root, 'models', name)
    os.makedirs(d, exist_ok=True)
    P, UV, meshes, textures, seen = [], [], [], [], {}
    for k, (tex, col, tris) in enumerate(parts):
        tkey = tex or ('col', tuple(round(c, 3) for c in col))
        if tkey not in seen:
            tc = crc('%s_t%d' % (name, len(textures)))
            if tex:
                img = Image.open(tex).convert('RGBA')
                if col != (1, 1, 1) and False:
                    pass
            else:
                img = Image.new('RGBA', (8, 8), tuple(int(max(0, min(1, c)) * 255) for c in col) + (255,))
            textures.append((tc, img)); seen[tkey] = tc
        tc = seen[tkey]
        mc = crc('%s_m%d' % (name, k))
        idx = []
        for t in tris:
            tri = []
            for p, uv in t:
                P.append((conv(p) + off) * s - np.array([0, 5, 0])); UV.append(uv); tri.append(len(P) - 1)
            idx.append(tuple(tri))
        # strips index with u16
        meshes.append((mc, tc, 0, idx))
    P = np.array(P, np.float32); UV = np.array(UV, np.float32)
    assert len(P) < 65535, (key, len(P))
    write_mdl(os.path.join(d, name + '.mdl.xbx'), crc(name), P, UV, meshes)
    write_tex(os.path.join(d, name + '.tex.xbx'), textures)
    return len(P), len(meshes), len(textures)


if __name__ == '__main__':
    out = sys.argv[1]
    a = sys.argv[2:]
    for i in range(0, len(a), 2):
        print(a[i], convert(out, a[i], a[i + 1]))
