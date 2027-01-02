#!/usr/bin/env python3
"""THAW PC (ReTHAWed) skater models -> THUG skater bodies for the desktop port.

    thaw_to_thug.py <thug data dir> <out data dir> <model base path> <sub> <name>

<model base path> is e.g. .../Models/newPeds/thps3/THPS3Hawk (no extension);
writes models/<sub>/<name>/<name>.skin.xbx, .tex.xbx and .cas.xbx. THAW skins
are already in THUG's T-pose, facing +Z, in inches, and THAW's human skeleton is
THUG's with the legs renumbered, so the vertices carry over as they are and only
the bone indices are remapped.
"""

import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xps_to_thug import crc, read_skeleton, pack_weights, write_skin, write_tex, MAT_TEMPLATE  # noqa: E402
import xps_to_thug  # noqa: E402
import thaw_formats as TF  # noqa: E402

# THAW bone (index / 3) -> THUG thps5_human bone. The body, arms and hands
# (0..14, 16..26, 28..30) are the same bones; the rest differ:
#   15/27 upper-arm twist (THUG's 15/27 are the unanimated forearm cuff
#         cloth bones: shoulders "wormed" on them) -> bicep
#   31 hat, 32 ponytail, 33 brow, 34 jaw
#   35 breast/shirt jiggle (would be THUG's ponytail 2) -> chest
#   36..38 shirt-tail cloth at the hips -> pelvis
#   39..46 legs, renumbered round THUG's trouser cloth bones.
MAP = {15: 6, 27: 18, 31: 32, 32: 34, 33: 33, 34: 31, 35: 4, 36: 1, 37: 1, 38: 1,
       39: 40, 40: 41, 41: 42, 42: 43, 43: 45, 44: 46, 45: 48, 46: 49}


def thug_index(b):
    b //= 3
    return MAP.get(b, b)


def unpack_normal(n):
    def s(v, bits):
        v = v.astype(np.int32)
        return np.where(v >= 1 << (bits - 1), v - (1 << bits), v)
    x = s(n & 0x7ff, 11) / 1023.0; y = s((n >> 11) & 0x7ff, 11) / 1023.0; z = s(n >> 22, 10) / 511.0
    v = np.stack([x, y, z], 1)
    return v / np.maximum(1e-6, np.linalg.norm(v, axis=1))[:, None]


def bleed(img):
    """See-through texels keep whatever colour the artist left (THPS1 Steamer's
    hair: magenta), which filtering and mips smear onto the edges. Fill them
    with their opaque neighbours' colour instead."""
    from PIL import Image
    a = np.array(img.convert('RGBA')).astype(np.float64)
    solid = a[:, :, 3] >= 128
    if solid.all() or not solid.any():
        return img
    rgb = a[:, :, :3] * solid[:, :, None]; have = solid.astype(np.float64)
    for _ in range(64):
        if have.all():
            break
        s = np.zeros_like(rgb); n = np.zeros_like(have)
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0), (1, 1), (-1, -1), (1, -1), (-1, 1)):
            s += np.roll(np.roll(rgb * have[:, :, None], dy, 0), dx, 1)
            n += np.roll(np.roll(have, dy, 0), dx, 1)
        new = (have == 0) & (n > 0)
        rgb[new] = s[new] / n[new][:, None]
        have[new] = 1
    rgb[have == 0] = a[:, :, :3][solid].mean(0)
    keep = solid[:, :, None]
    a[:, :, :3] = np.where(keep, a[:, :, :3], rgb)
    return Image.fromarray(a.round().astype(np.uint8), 'RGBA')


def tris_of(idx):
    out = []
    for k in range(len(idx) - 2):
        a, b, c = idx[k], idx[k + 1], idx[k + 2]
        if a == b or b == c or a == c:
            continue
        out.append((a, c, b) if k % 2 else (a, b, c))
    return out


def drop_outlines(P, UV, groups, mats, texs):
    """Jet Set Radio style mods draw a cel outline as an inflated copy of the
    body (inverted hull) mapped onto one flat dark texel; THUG has no culling
    trick for it, so it would cover the body. Drop the triangles that sit
    wholly on one dark flat colour when that colour covers a big share
    (over 35%; real dark parts such as a suit stay) of the model's triangles."""
    tot = sum(len(ts) for ts in groups.values())
    flat = {}
    for mc, ts in groups.items():
        mrec = mats.get(mc)
        tck = struct.unpack_from('<I', mrec, 0x40)[0] if mrec else 0
        if tck not in texs:
            continue
        img = np.asarray(texs[tck][0])[:, :, :3].astype(int)
        h, w = img.shape[:2]
        def px(u, v):
            return tuple(img[int(v % 1 * h) % h, int(u % 1 * w) % w])
        for t in ts:
            cs = {px(*UV[v]) for v in t}
            cs.add(px(*(sum(UV[v] for v in t) / 3)))
            if len(cs) == 1:
                c = cs.pop()
                if sum(c) < 3 * 80:
                    flat.setdefault((tck, c), []).append((mc, t))
    drop = set()
    for k, lst in flat.items():
        if len(lst) > 0.35 * tot:
            drop.update((mc, t) for mc, t in lst)
            print('  dropped outline hull: %d triangles of colour %s' % (len(lst), k[1]))
    return {mc: [t for t in ts if (mc, t) not in drop] for mc, ts in groups.items()}


def longer_arms(P, pos, f):
    """Lengthen and thicken arms that came out short and thin (The Warriors
    mods, Marcus 2026-11-26: "baby arms"). Past the elbow joint the arm is
    stretched along X by f; the upper arm gets a little more girth and the
    forearm and hand more, round each arm's own axis."""
    ex = abs(pos['Bone_Forearm_L'][0])
    sx = abs(pos['Bone_Bicep_L'][0]) + 2.0
    P = P.copy()
    for side in (1, -1):
        x = P[:, 0] * side
        arm = (x > sx) & (P[:, 1] > 45)
        if not arm.any():
            continue
        cy = np.median(P[arm & (x > ex), 1]); cz = np.median(P[arm & (x > ex), 2])
        t = np.clip((x - sx) / max(ex - sx, 1e-3), 0, 1)
        g = 1.0 + 0.08 * t + 0.07 * np.clip((x - ex) / 2.0, 0, 1)	# girth: 1 at the shoulder, 1.15 past the elbow
        g = np.where(arm, g, 1.0)
        P[:, 1] = np.where(arm, cy + (P[:, 1] - cy) * g, P[:, 1])
        P[:, 2] = np.where(arm, cz + (P[:, 2] - cz) * g, P[:, 2])
        far = arm & (x > ex)
        P[:, 0] = np.where(far, side * (ex + (x - ex) * f), P[:, 0])
    return P


def convert(data, out, base, sub, name, arms=None):
    _, skel = read_skeleton(os.path.join(data, 'skeletons', 'thps5_human.ske.xbx'))	# sanity: THUG data present
    mats, meshes = TF.read_skin(base + '.skin.wpc')
    texs = TF.read_tex(base + '.tex.wpc')
    P = []; N = []; UV = []; W = []; BI = []
    groups = {}; n0 = 0
    for m in meshes:
        v = m['v']
        P.append(v['p'].astype(np.float64)); N.append(unpack_normal(v['n'])); UV.append(v['uv'])
        ws = TF.weights(v['w'])
        for k in range(len(v)):
            W.append(pack_weights(list(ws[k])))
            BI.append([thug_index(int(b)) for b in v['b'][k][:3]] + [0])
        groups.setdefault(m['mat'], []).extend(tuple(i + n0 for i in t) for t in tris_of(m['idx']))
        n0 += len(v)
    P = np.concatenate(P); N = np.concatenate(N); UV = np.concatenate(UV).astype(np.float64)
    if arms:
        P = longer_arms(P, skel, arms)
    groups = {mc: ts for mc, ts in drop_outlines(P, UV, groups, mats, texs).items() if ts}
    if len(P) > 65535:
        raise ValueError('%s: too many vertices' % name)

    textures = {}; mlist = []; flags = {}
    for mc, tris in groups.items():
        mrec = mats.get(mc)
        tck = struct.unpack_from('<I', mrec, 0x40)[0] if mrec else 0
        tc = crc('%s/%s/%08x' % (sub, name, tck))
        cut = 1
        if tck in texs and tc not in textures:
            img = bleed(texs[tck][0])
            textures[tc] = img
        if tck in texs:
            a = np.array(texs[tck][0])[:, :, 3]
            if (a < 250).mean() > 0.01:
                cut = 64	# hair cards, laces, see-through bits: alpha test, two-sided
        mcrc = crc('%s_%s_%08x' % (sub, name, mc))
        flags[mcrc] = cut
        mlist.append((mcrc, tc, tris))

    orig = xps_to_thug.material
    def material(mat_crc, tex_crc):
        m = bytearray(orig(mat_crc, tex_crc))
        if flags.get(mat_crc, 1) > 1:
            struct.pack_into('<I', m, 12, flags[mat_crc]); m[22] = 1
        return bytes(m)
    xps_to_thug.material = material
    try:
        d = os.path.join(out, 'models', sub, name)
        os.makedirs(d, exist_ok=True)
        write_skin(os.path.join(d, name + '.skin.xbx'), crc(sub + '_' + name), P, N, UV, W, BI, mlist)
    finally:
        xps_to_thug.material = orig
    write_tex(os.path.join(d, name + '.tex.xbx'), list(textures.items()))
    open(os.path.join(d, name + '.cas.xbx'), 'wb').write(struct.pack('<3I', 2, 0, 0))
    return len(P), sum(len(t) for _, _, t in mlist), P.min(0), P.max(0)


if __name__ == '__main__':
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    nv, nt, a, b = convert(*sys.argv[1:6])
    print('%s: %d vertices, %d triangles, bbox %s %s' % (sys.argv[5], nv, nt, np.round(a, 1), np.round(b, 1)))
