#!/usr/bin/env python3
"""Rigged Collada (.dae) characters with readable biped bone names (3DS Mario
Party, Disney/PSP rips with Bone_<who>__L_Thigh style names, Bip01 rigs...)
-> THUG skaters.

usage: rigdae_to_thug.py <thug data dir> <out data dir> <sub> <key>=<model.dae>[|drop:<texture>,...] ...

Every skinned mesh in the file is used (one controller each). Bone names are
read loosely (prefix up to '__' dropped, L_/R_/Left/Right sides, spine bones
ranked hips-up) and mapped like gmod_to_thug's ValveBiped rig; joints a rig
lacks (neck, chest, fingers, toes) are filled in by gmod_to_thug.canon, so a
three-bone-spine rig and a one-bone one both work. Unknown bones (face, props,
tails, attach points) hand their weights to their nearest mapped parent.
"""
import os
import re
import sys
import tempfile
from urllib.parse import unquote
import xml.etree.ElementTree as ET

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gtadae_to_thug import build, frame, fl, it, NS  # noqa: E402
from gmod_to_thug import canon  # noqa: E402
from PIL import Image  # noqa: E402


def bake_eye(tris, lid_fn, eye_fn, out_fn, frame=0.125):
    """3DS Mario Party eye: an eyelid strip (8 frames, uv set 0, alpha where
    the eye shows) over the eyeball (uv set 1 right eye, 2 left; the other
    set is zero). Bake frame 0 over the eyeball into one texture laid out in
    uv0's own range. tris: [[uv0 x3, uv1 x3, uv2 x3]]. Returns (lo, hi)."""
    lid = np.asarray(Image.open(lid_fn).convert('RGBA')).astype(float)
    eye = np.asarray(Image.open(eye_fn).convert('RGBA')).astype(float)
    lh, lw = lid.shape[:2]; eh, ew = eye.shape[:2]
    a0 = np.array([x for tr in tris for x in tr[0]]); lo = a0.min(0); hi = a0.max(0)
    S = 128; out = np.zeros((S, S, 4))
    for y in range(S):
        for x in range(S):
            q = lo + (np.array([x + .5, y + .5]) / S) * (hi - lo)
            for tr in tris:
                A, Bv, C = [np.asarray(c) for c in tr[0]]
                try:
                    l = np.linalg.solve(np.array([Bv - A, C - A]).T, q - A)
                except np.linalg.LinAlgError:
                    continue
                if l.min() >= -0.02 and l.sum() <= 1.02:
                    bc = np.array([1 - l.sum(), l[0], l[1]])
                    s = 1 if np.abs(np.array(tr[1])).sum() > 0 else 2
                    e = np.clip(bc @ np.array(tr[s]), 0, 0.999)
                    ec = eye[int((1 - e[1]) * eh) % eh, int(e[0] * ew) % ew]
                    lc = lid[int((1 - q[1] % 1) * lh) % lh, int((q[0] * frame) % 1 * lw) % lw]
                    al = lc[3] / 255
                    out[y, x] = lc * al + ec * (1 - al); out[y, x, 3] = 255
                    break
    Image.fromarray(out[::-1].astype(np.uint8)).save(out_fn)
    return lo, hi

BASE = {'pelvis': 'root hips', 'hips': 'root hips', 'hip': 'root hips',
        'neck': 'head neck lower', 'neck1': 'head neck lower', 'head': 'head neck upper', 'head1': 'head neck upper'}
SIDED = {'clavicle': 'arm %s shoulder 1', 'shoulder': 'arm %s shoulder 1', 'collar': 'arm %s shoulder 1',
         'upperarm': 'arm %s shoulder 2', 'arm': 'arm %s shoulder 2',
         'forearm': 'arm %s elbow', 'lowerarm': 'arm %s elbow', 'elbow': 'arm %s elbow',
         'hand': 'arm %s wrist', 'wrist': 'arm %s wrist',
         'finger': 'arm %s finger 2a', 'finger0': 'arm %s finger 2a', 'finger1': 'arm %s finger 2a',
         'finger2': 'arm %s finger 2a', 'finger21': 'arm %s finger 2b', 'finger11': 'arm %s finger 2b',
         'thigh': 'leg %s thigh', 'upleg': 'leg %s thigh', 'upperleg': 'leg %s thigh',
         'calf': 'leg %s knee', 'knee': 'leg %s knee', 'shin': 'leg %s knee', 'leg': 'leg %s knee', 'lowerleg': 'leg %s knee',
         'foot': 'leg %s ankle', 'ankle': 'leg %s ankle',
         'toe': 'leg %s toes', 'toe0': 'leg %s toes', 'toes': 'leg %s toes', 'toebase': 'leg %s toes'}


# Toy Story 3 (the game) rips: bones named by hash, same rig for every toy
ALIAS = {'-18157325': 'Pelvis', '-2042932436': 'Spine', '2103076592': 'Spine1', '-2137762884': 'Neck',
         '-31607671': 'Head',
         '1494631021': 'R_Clavicle', '-872517566': 'R_UpperArm', '-147681141': 'R_Forearm', '482870281': 'R_Hand',
         '968320263': 'R_Finger2', '888423390': 'R_Finger21',
         '350156543': 'L_Clavicle', '2074315361': 'L_UpperArm', '-1531551273': 'L_Forearm', '-1994864182': 'L_Hand',
         '505000292': 'L_Finger2', '324704189': 'L_Finger21',
         '1785056311': 'L_Thigh', '78534108': 'L_Calf', '-1386318876': 'L_Foot', '-1160429207': 'L_Toe0',
         '976857786': 'R_Thigh', '-1259098113': 'R_Calf', '948878887': 'R_Foot', '-380522443': 'R_Toe0'}


def parse_name(raw):
    """-> ('spine', None) | (target name) | None."""
    raw = ALIAS.get(raw, raw)
    n = raw.split('__')[-1]
    n = re.sub(r'^(Bip0?1|Bip|mixamorig:?)', ' ', n)
    n = re.sub(r'([a-z])([A-Z])', r'\1 \2', n)
    t = [x for x in re.split(r'[\s_.\-:]+', n.lower()) if x]
    side = None
    for s, w in (('l', 'left'), ('r', 'right'), ('left', 'left'), ('right', 'right')):
        if s in t:
            side = w; t.remove(s)
    b = ''.join(t)
    if re.fullmatch(r'spine\d*|chest|upperchest|stomach|torso', b) and side is None:
        return 'spine'
    if b in BASE and side is None:
        return BASE[b]
    if b in SIDED and side:
        return SIDED[b] % side
    return None


def split_eyes(root, ids):
    """Rips that split the 3DS eye material into one mesh per uv set
    (<x>_eye_m_uv0 = eyelid, _uv1/_uv2 = each eyeball): match their triangles
    by position so the eyelid mesh can be baked like the unsplit kind.
    Returns ({uv0 material: per-triangle [uv0 x3, uv1 x3, uv2 x3]}, materials to drop)."""
    groups = {}
    for g in root.iter(NS + 'geometry'):
        mesh = g.find(NS + 'mesh')
        if mesh is None:
            continue
        for prim in list(mesh.findall(NS + 'triangles')):
            m = re.match(r'(.*eye_m)_uv(\d)', prim.get('material') or '')
            if not m:
                continue
            ins = {i.get('semantic'): (int(i.get('offset')), i.get('source')[1:]) for i in prim.findall(NS + 'input')}
            if 'TEXCOORD' not in ins:
                continue
            vs = mesh.find(NS + 'vertices')
            ps = [i for i in vs.findall(NS + 'input') if i.get('semantic') == 'POSITION'][0]
            pos = fl(ids[ps.get('source')[1:]].find(NS + 'float_array')).reshape(-1, 3)
            uv = fl(ids[ins['TEXCOORD'][1]].find(NS + 'float_array')).reshape(-1, 2)
            st = max(o for o, _ in ins.values()) + 1
            p = it(prim.find(NS + 'p')).reshape(-1, st)
            tl = []
            for q in range(0, len(p), 3):
                cs = [(tuple(np.round(pos[p[q + j][ins['VERTEX'][0]]], 4)), uv[p[q + j][ins['TEXCOORD'][0]]]) for j in range(3)]
                tl.append(cs)
            groups.setdefault(m.group(1), {})[int(m.group(2))] = (prim.get('material'), tl)
    bake = {}; drop = set()
    for g in groups.values():
        if 0 not in g or len(g) < 2:
            continue
        look = {}
        for k in (1, 2):
            if k in g:
                drop.add(g[k][0])
                for cs in g[k][1]:
                    look[frozenset(c[0] for c in cs)] = (k, {c[0]: c[1] for c in cs})
        ets = []
        for cs in g[0][1]:
            k, m = look.get(frozenset(c[0] for c in cs), (1, {}))
            e = [m.get(c[0], np.zeros(2)) for c in cs]
            z = [np.zeros(2)] * 3
            ets.append([[c[1] for c in cs], e if k == 1 else z, e if k == 2 else z])
        bake[g[0][0]] = ets
    return bake, drop


def read(fn):
    src_dir = os.path.dirname(os.path.abspath(fn))
    work = tempfile.mkdtemp(prefix='rigdae')	# textures: links to the originals + baked ones
    for f in os.listdir(src_dir):
        if f.lower().endswith(('.png', '.tga', '.jpg', '.bmp', '.dds')):
            os.symlink(os.path.join(src_dir, f), os.path.join(work, f))
    root = ET.parse(fn).getroot()
    ids = {e.get('id'): e for e in root.iter() if e.get('id')}
    up = root.find('.//' + NS + 'up_axis')
    up = up.text.strip() if up is not None and up.text else 'Y_UP'
    to_z = {'Z_UP': np.eye(3), 'Y_UP': np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0.]]),
            'X_UP': np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0.]])}[up]

    def mat_tex(mid):
        m = ids.get(mid)
        if m is None or m.find(NS + 'instance_effect') is None:
            return None
        eff = ids.get(m.find(NS + 'instance_effect').get('url')[1:])
        if eff is None:
            return None
        for t in eff.iter(NS + 'texture'):
            samp = t.get('texture'); img = None
            for p in eff.iter(NS + 'newparam'):
                if p.get('sid') == samp:
                    s = p.find('.//' + NS + 'source')
                    if s is None:
                        continue
                    for p2 in eff.iter(NS + 'newparam'):
                        if p2.get('sid') == s.text:
                            img = p2.find('.//' + NS + 'init_from').text
            ie = ids.get(img or samp)
            if ie is not None:
                f = ie.find(NS + 'init_from')
                if f is not None and f.find(NS + 'ref') is not None:
                    f = f.find(NS + 'ref')
                return unquote(f.text).replace('file://', '') if f is not None and f.text else None
        return None

    # joints in hierarchy order, world node matrices
    split_bake, split_drop = split_eyes(root, ids)
    bones = []	# [raw name, parent, sid, world]
    placed = {}	# instance_controller -> its node's world matrix

    def walk(n, parent, W):
        m = n.find(NS + 'matrix')
        L = fl(m).reshape(4, 4) if m is not None else np.eye(4)
        tr = n.find(NS + 'translate')
        if m is None and tr is not None:
            L = np.eye(4); L[:3, 3] = fl(tr)
        W2 = W @ L
        me = parent
        for ic in n.findall(NS + 'instance_controller'):
            placed[id(ic)] = W2
        if n.get('type') == 'JOINT':
            bones.append([n.get('name') or n.get('id'), parent, n.get('sid') or n.get('name'), W2])
            me = len(bones) - 1
        for c in n.findall(NS + 'node'):
            walk(c, me, W2)
    for n in root.find('.//' + NS + 'visual_scene').findall(NS + 'node'):
        walk(n, -1, np.eye(4))
    by_sid = {}
    for i, b in enumerate(bones):
        by_sid.setdefault(b[2], i); by_sid.setdefault(b[0], i)
    bind = [None] * len(bones)

    P = []; N = []; UV = []; VW = []; tris = []
    for ic in root.iter(NS + 'instance_controller'):
        ctrl = ids[ic.get('url')[1:]]
        skin = ctrl.find(NS + 'skin')
        geom = ids[skin.get('source')[1:]]
        bsm = skin.find(NS + 'bind_shape_matrix')
        bsm = fl(bsm).reshape(4, 4) if bsm is not None else np.eye(4)
        symbols = {im.get('symbol'): im.get('target')[1:] for im in ic.iter(NS + 'instance_material')}

        def src(e, sem):
            for i in e.findall(NS + 'input'):
                if i.get('semantic') == sem:
                    return ids[i.get('source')[1:]]
        je = skin.find(NS + 'joints')
        na = src(je, 'JOINT')
        jn = (na.find(NS + 'Name_array') if na.find(NS + 'Name_array') is not None else na.find(NS + 'IDREF_array')).text.split()
        ibm = fl(src(je, 'INV_BIND_MATRIX').find(NS + 'float_array')).reshape(-1, 4, 4)
        jg = []
        for k, s in enumerate(jn):
            g = by_sid.get(s, -1)
            jg.append(g)
            if g >= 0 and bind[g] is None:
                bind[g] = np.linalg.inv(ibm[k])[:3, 3]
        vw = skin.find(NS + 'vertex_weights')
        wts = fl(src(vw, 'WEIGHT').find(NS + 'float_array'))
        offs = {i.get('semantic'): int(i.get('offset')) for i in vw.findall(NS + 'input')}
        vcount = it(vw.find(NS + 'vcount')); v = it(vw.find(NS + 'v')); st = len(offs); k = 0
        PW = []
        mesh = geom.find(NS + 'mesh')
        verts = mesh.find(NS + 'vertices')
        pos = fl(src(verts, 'POSITION').find(NS + 'float_array')).reshape(-1, 3)
        pos = (np.c_[pos, np.ones(len(pos))] @ bsm.T)[:, :3]
        # a skin under a transformed node (Blender: mesh parented to a
        # rotated Armature) is placed by it like the joints are
        bsm = placed.get(id(ic), np.eye(4)) @ bsm
        pos = (np.c_[pos, np.ones(len(pos))] @ placed.get(id(ic), np.eye(4)).T)[:, :3]
        vnorm = src(verts, 'NORMAL')
        vnorm = fl(vnorm.find(NS + 'float_array')).reshape(-1, 3) @ bsm[:3, :3].T if vnorm is not None else None
        vuv = src(verts, 'TEXCOORD')	# per-vertex uvs given on <vertices>
        if vuv is not None:
            vuv = fl(vuv.find(NS + 'float_array')).reshape(-1, int(vuv.find('.//' + NS + 'accessor').get('stride')))[:, :2]
        for c in vcount:
            PW.append([(jg[v[(k + j) * st + offs['JOINT']]], wts[v[(k + j) * st + offs['WEIGHT']]]) for j in range(c)
                       if v[(k + j) * st + offs['JOINT']] >= 0 and jg[v[(k + j) * st + offs['JOINT']]] >= 0])
            k += c
        # one output vertex per (position, normal, uv) corner
        corner = {}
        for prim in list(mesh.findall(NS + 'triangles')) + list(mesh.findall(NS + 'polylist')):
            ins = {i.get('semantic') + ((i.get('set') or '') if i.get('semantic') == 'TEXCOORD' else ''): (int(i.get('offset')), i.get('source')[1:]) for i in prim.findall(NS + 'input')}
            tcall = sorted(k_ for k_ in ins if k_.startswith('TEXCOORD'))
            tcin = tcall[0] if tcall else None
            stp = max(o for o, _ in ins.values()) + 1
            p = it(prim.find(NS + 'p')).reshape(-1, stp)
            nrm = fl(ids[ins['NORMAL'][1]].find(NS + 'float_array')).reshape(-1, 3) @ bsm[:3, :3].T if 'NORMAL' in ins else None
            uv = None
            if tcin:
                se = ids[ins[tcin][1]]
                uv = fl(se.find(NS + 'float_array')).reshape(-1, int(se.find('.//' + NS + 'accessor').get('stride')))[:, :2]
            vc = it(prim.find(NS + 'vcount')) if prim.tag.endswith('polylist') else np.full(len(p) // 3, 3)
            mat = prim.get('material')
            tex = mat_tex(symbols.get(mat, mat)) or mat_tex(mat)
            remapuv = None
            if mat in split_drop:
                continue
            if mat in split_bake and tex and 'eyelid' in os.path.basename(tex):
                eye_fn = os.path.join(src_dir, os.path.basename(tex).replace('eyelid', 'eye'))
                if os.path.exists(eye_fn):
                    nm = '%s_baked%d.png' % (os.path.splitext(os.path.basename(tex))[0], len(os.listdir(work)))
                    lo, hi = bake_eye(split_bake[mat], os.path.join(src_dir, os.path.basename(tex)), eye_fn, os.path.join(work, nm))
                    tex = nm; remapuv = (lo, hi)
            elif len(tcall) >= 3 and tex and 'eyelid' in os.path.basename(tex):
                eye_fn = os.path.join(src_dir, os.path.basename(tex).replace('eyelid', 'eye'))
                sets = [fl(ids[ins[k_][1]].find(NS + 'float_array')).reshape(-1, 2) for k_ in tcall[:3]]
                ets = []
                for q in range(0, len(p), 3):
                    ets.append([[sets[si][p[q + j][ins[tcall[si]][0]]] for j in range(3)] for si in range(3)])
                if os.path.exists(eye_fn):
                    nm = '%s_baked%d.png' % (os.path.splitext(os.path.basename(tex))[0], len(os.listdir(work)))
                    lo, hi = bake_eye(ets, os.path.join(src_dir, os.path.basename(tex)), eye_fn, os.path.join(work, nm))
                    tex = nm; remapuv = (lo, hi)
            mirror = False
            if remapuv is None and tex and re.search(r'(eyelid|mouth)', os.path.basename(tex)):
                # 3DS face strips: frames side by side, the mesh's u spans one
                # frame. Frame 0, made opaque (its clear texels hold skin colour)
                fn0 = os.path.join(src_dir, os.path.basename(tex))
                if os.path.exists(fn0):
                    im = Image.open(fn0).convert('RGBA')
                    w, h = im.size
                    if w >= 2 * h:
                        im = im.crop((0, 0, h, h))
                        im.putalpha(255)
                        nm = '%s_f0_%d.png' % (os.path.splitext(os.path.basename(tex))[0], len(os.listdir(work)))
                        im.save(os.path.join(work, nm))
                        tex = nm
                        mirror = os.environ.get('RIGDAE_MIRROR') == '1'
            q = 0
            for c in vc:
                cs = []
                for j in range(c):
                    r = p[q + j]
                    vi = r[ins['VERTEX'][0]]
                    ni = r[ins['NORMAL'][0]] if nrm is not None else -1
                    ti = r[ins[tcin][0]] if uv is not None else -1
                    key = (vi, ni, ti)
                    if key not in corner:
                        corner[key] = len(P)
                        P.append(pos[vi])
                        N.append(nrm[ni] if ni >= 0 else (vnorm[vi] if vnorm is not None else np.array([0, 0, 1.])))
                        u = uv[ti] if ti >= 0 else (vuv[vi] if vuv is not None else (0.0, 1.0))
                        if remapuv is not None:
                            u = (u - remapuv[0]) / (remapuv[1] - remapuv[0])
                        if mirror:
                            u = (1 - abs(2 * u[0] - 1), u[1])
                        UV.append((u[0], u[1]))	# raw Collada v: build() flips it
                        VW.append(PW[vi])
                    cs.append(corner[key])
                for j in range(1, c - 1):
                    tris.append((tex, (cs[0], cs[j], cs[j + 1])))
                q += c
    # bones never in a skin: parent's bind + node offset
    for i, b in enumerate(bones):
        if bind[i] is None:
            par = b[1]
            if par >= 0:
                bind[i] = bind[par] + (b[3][:3, 3] - bones[par][3][:3, 3])
            else:
                bind[i] = b[3][:3, 3].copy()
    P = np.array(P) @ to_z.T
    N = np.array(N) @ to_z.T
    B = [(b[0], b[1], bind[i] @ to_z.T) for i, b in enumerate(bones)]
    return B, P, N, UV, tris, VW, work


def target_map(B):
    """Raw bone name -> mapped target, spine bones ranked from the hips up."""
    T = {}
    spines = [i for i, b in enumerate(B) if parse_name(b[0]) == 'spine']
    names = ['spine lower', 'belly', 'spine upper']
    if len(spines) == 1:
        rank = {spines[0]: 'spine lower'}
    elif len(spines) == 2:
        rank = {spines[0]: 'spine lower', spines[1]: 'spine upper'}
    else:
        rank = {s: names[min(2, round(k * 2 / (len(spines) - 1)))] for k, s in enumerate(spines)}
    seen = set()
    for i, b in enumerate(B):
        t = rank.get(i) if i in rank else parse_name(b[0])
        if t == 'spine':
            t = None
        if t in seen and not t.startswith('spine'):
            t = None	# second "head" etc: a helper
        if t:
            seen.add(t)
        T[b[0]] = t
    return T


def load(fn, drop=()):
    """drop: texture names whose triangles are left out (add-on costume parts)."""
    B, P, N, UV, tris, VW, td = read(fn)
    if drop:
        tris = [t for t in tris if not (t[0] and any(d in t[0] for d in drop))]
    T = target_map(B)
    # a second character in the file (Bullseye with Early Woody): its bones
    # have no mapped ancestor; drop the triangles it carries
    def rooted(i):
        while i >= 0:
            if T.get(B[i][0]):
                return True
            i = B[i][1]
        return False
    ok = [rooted(i) for i in range(len(B))]
    if not all(ok):
        keep = [t for t in tris if all(VW[v] and ok[max(VW[v], key=lambda x: x[1])[0]] for v in t[1])]
        if len(keep) < len(tris):
            print('  dropped %d triangles of an unrigged second model' % (len(tris) - len(keep)))
            tris = keep
    # vertices no triangle uses any more (they'd still count for height)
    used = sorted({v for t in tris for v in t[1]})
    if len(used) < len(P):
        nv = {o: i for i, o in enumerate(used)}
        P = P[used]; N = N[used]; UV = [UV[o] for o in used]; VW = [VW[o] for o in used]
        tris = [(t, tuple(nv[v] for v in tr)) for t, tr in tris]
    # stub-legged rigs (Toad: pelvis -> ankle) get a thigh and knee on the line
    have = {t: i for i, (n, _, _) in enumerate(B) for t in [T.get(n)] if t}
    for s in ('left', 'right'):
        a = have.get('leg %s ankle' % s); h = have.get('root hips')
        if a is None or h is None:
            continue
        hip, ank = B[h][2], B[a][2]
        top = np.array([ank[0], ank[1], hip[2] - (hip[2] - ank[2]) * 0.1])
        for part, x in (('thigh', top), ('knee', (top + ank) / 2)):
            if 'leg %s %s' % (s, part) not in have:
                nm = '_synth_%s_%s' % (part, s)
                B.append((nm, h, x)); T[nm] = 'leg %s %s' % (s, part)
    # canon() measures toes/fingers with z-damping (Source is z-up): ours too
    # ...and the body below the hips (Toad's shorts) becomes those legs, so
    # stretching onto THUG's legs doesn't leave the feet hanging apart
    synth = {T[b[0]]: i for i, b in enumerate(B) if b[0].startswith('_synth_')}
    if synth:
        h = have['root hips']; hip = B[h][2]
        for v, w in enumerate(VW):
            if not w:
                continue
            dom = max(w, key=lambda t: t[1])[0]
            if T.get(B[dom][0]) not in ('root hips', 'spine lower') or P[v][2] > hip[2]:
                continue
            s = 'left' if P[v][0] > 0 else 'right'
            if 'leg %s thigh' % s not in synth:
                continue
            knee = B[synth['leg %s knee' % s]][2] if 'leg %s knee' % s in synth else None
            part = 'knee' if knee is not None and P[v][2] < knee[2] else 'thigh'
            VW[v] = [(synth['leg %s %s' % (s, part)], 1.0)]
    Bc, VWc = canon(B, P, VW, lambda n: T.get(n))
    M, mirrored = frame(Bc)
    if mirrored:
        sw = lambda n: n.replace('left', '#').replace('right', 'left').replace('#', 'right')
        Bc = [(sw(n), p, x) for n, p, x in Bc]
        M, _ = frame(Bc)
    P = P @ M.T; N = N @ M.T
    Bc = [(n, p, x @ M.T) for n, p, x in Bc]
    floor = P[:, 1].min()
    pel = dict((b[0], b[2]) for b in Bc)['root hips']
    shift = np.array([pel[0], floor, pel[2]])
    T3 = [(t, ((a, a, a), (b, b, b), (c, c, c))) for t, (a, b, c) in tris]
    return [(n, p, x - shift) for n, p, x in Bc], P - shift, N, UV, T3, VWc, td, mirrored


if __name__ == '__main__':
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    data, out, sub = sys.argv[1:4]
    for arg in sys.argv[4:]:
        key, fn = arg.split('=', 1)
        fn, _, drop = fn.partition('|drop:')
        try:
            B, pos, N, uvs, tris, VW, td, mir = load(fn, [d for d in drop.split(',') if d])
            nv, nt, a, b = build(data, out, key, B, pos, N, uvs, tris, VW, td, sub)
            print('%s: %d vertices, %d triangles, height %.1f%s' % (key, nv, nt, b[1], ' MIRRORED' if mir else ''))
        except Exception as e:
            print('%s: FAILED %s' % (key, e))
