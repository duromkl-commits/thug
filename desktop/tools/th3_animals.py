#!/usr/bin/env python3
"""THPS3's animals (AnimatingObjects) from a ReTHAWed zone ped pak, as
THUG static models.

THPS3 levels place sharks and birds as AnimatingObject nodes (Skater
Island's Shark_A, Bird_B, Bird_B_Resting; model = "shark_a" ...). ReTHAWed
keeps their meshes in the zone's ped pak (z_si\\z_siped.pak.wpc) as unnamed
skins: the skin entry's checksum is the path below. ReTHAWed ships no
skeleton or animation for them that THUG could play, so each becomes a
static .mdl (bind pose): the object moves, turns and scales by its THPS3
script (Obj_FollowPathLinked, Obj_MoveToRelPos, Obj_RotY, Obj_ApplyScaling),
and Obj_PlayAnim does nothing on it (no animation component: the member
function is ignored).

    th3_animals.py <out data dir> <z_zone.pak.wpc> <z_zoneped.pak.wpc> [<type> ...]

writes models/th3animals/th3_<type>/th3_<type>.mdl.xbx + .tex.xbx, where
th3_level() (thaw_level_to_thug.py) finds it for AnimatingObjects of that
Type. Skater Island's crowd stands (Crowd_A, Crowd_B) are in the zone's
main pak: pass both paks."""

import os
import struct
import sys
import tempfile

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import thaw_formats as TF  # noqa: E402
from thaw_qb import crc  # noqa: E402
from thaw_to_thug import tris_of, bleed  # noqa: E402
from xps_to_thug import write_tex  # noqa: E402
from markers_to_thug import write_mdl  # noqa: E402

# THPS3 AnimatingObject Type -> ReTHAWed skin path in the zone ped pak
SKINS = {
    'shark_a': 'models/SI/animals/anl_shark/anl_shark_si.skin',
    'bird_b': 'models/SI/animals/anl_birdb/anl_bird_b.skin',
    'bird_b_resting': 'models/SI/animals/anl_birdb/anl_bird_b_resting.skin',
    # Skater Island's crowd stands (a row of seated fans on one bone), in
    # the zone's main pak
    'crowd_a': 'models/Crowd_A/Crowd_A.skin',
    'crowd_b': 'models/crowd_b/crowd_b.skin',
}

SUB = 'th3animals'
T_SKIN = 0x64112e85


def pak_models(pak):
    """{skin path checksum: (skin bytes, tex bytes)} of a zone pak (entry
    headers are 192 bytes long when flag 0x20 is set: Tokyo's main pak)."""
    d = open(pak, 'rb').read()
    ents, o = [], 0
    while o + 32 <= len(d):
        t, off, sz, c1, _, _, c4, fl = struct.unpack_from('<8I', d, o)
        if t in (0, 0x2cb3ef3b):
            break
        ents.append((t, c1, c4, d[o + off:o + off + sz]))
        o += 192 if fl & 0x20 else 32
    by = {c1: b for _, c1, _, b in ents}
    return {c1: (b, by.get(c4)) for t, c1, c4, b in ents if t == T_SKIN}

# ReTHAWed's shark is modelled nose to +Z at full size: ReTHAWed's scripts
# scale it by 1 (big) and 0.5 (small) and turn it along its path
# (Obj_PathHeading On). THPS3's own scripts scale by 5, 3 and 4 and keep
# their heading (Obj_PathHeading off) on paths that run along +X, so its
# shark was smaller and faced +X. The mesh is scaled by 1/5 and turned nose
# to +X, so THPS3's scripts give ReTHAWed's size and a shark that swims
# nose first along the surface leg (the deep return leg runs tail first,
# as THPS3's own heading setting makes it).
def _shark(P):
    return np.stack([P[:, 2], P[:, 1], -P[:, 0]], 1) * 0.2


XFORM = {'shark_a': _shark}


def convert_one(out, skin, tex, name, xform=None):
    tmp = tempfile.mkdtemp()
    sp, tp = os.path.join(tmp, 'a.skin.wpc'), os.path.join(tmp, 'a.tex.wpc')
    open(sp, 'wb').write(skin)
    open(tp, 'wb').write(tex)
    mats, meshes = TF.read_skin(sp)
    texs = TF.read_tex(tp)
    P, UV, groups, n0 = [], [], {}, 0
    for m in meshes:
        v = m['v']
        P.append(v['p'].astype(np.float32)); UV.append(v['uv'].astype(np.float32))
        groups.setdefault(m['mat'], []).extend(tuple(i + n0 for i in t) for t in tris_of(m['idx']))
        n0 += len(v)
    P = np.concatenate(P); UV = np.concatenate(UV)
    if xform:
        P = xform(P).astype(np.float32)
    textures, tlist, mlist = {}, [], []
    for mc, tris in groups.items():
        if not tris:
            continue
        mrec = mats.get(mc)
        tck = struct.unpack_from('<I', mrec, 0x40)[0] if mrec else 0
        tc = crc('%s/%s/%08x' % (SUB, name, tck))
        if tck in texs and tc not in textures:
            textures[tc] = bleed(texs[tck][0])
            tlist.append((tc, textures[tc]))
        mlist.append((crc('%s_%s_%08x' % (SUB, name, mc)), tc, 0, tris))
    d = os.path.join(out, 'models', SUB, name)
    os.makedirs(d, exist_ok=True)
    write_mdl(os.path.join(d, name + '.mdl.xbx'), crc(SUB + '_' + name), P, UV, mlist)
    write_tex(os.path.join(d, name + '.tex.xbx'), tlist)
    return len(P), sum(len(t) for _, _, _, t in mlist), P.min(0), P.max(0)


def convert(out, paks, types=None, quiet=False):
    """paks: the zone's ped pak and/or main pak."""
    models = {}
    for pak in ([paks] if isinstance(paks, str) else paks):
        models.update(pak_models(pak))
    done = []
    for t in types or sorted(SKINS):
        k = crc(SKINS.get(t.lower(), ''))
        if k not in models or not models[k][1]:
            if not quiet:
                print('%s: not in the paks' % t)
            continue
        name = 'th3_' + t.lower()
        nv, nt, a, b = convert_one(out, models[k][0], models[k][1], name, XFORM.get(t.lower()))
        print('%-20s %5d v %5d t  size %s' % (name, nv, nt, np.round(b - a, 1)))
        done.append(t)
    return done


def model_paths(data):
    """{Type checksum: model path} of the converted animals under data/models."""
    mdir = os.path.join(data, 'models', SUB)
    out = {}
    for d in (os.listdir(mdir) if os.path.isdir(mdir) else []):
        if d.lower().startswith('th3_'):
            out[crc(d[4:])] = '%s\\%s\\%s.mdl' % (SUB, d, d)
    return out


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    convert(sys.argv[1], sys.argv[2:4], sys.argv[4:])
