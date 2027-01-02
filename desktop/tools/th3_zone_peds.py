#!/usr/bin/env python3
"""THPS3 ped models a ReTHAWed zone carries in its own ped pak.

ReTHAWed's newPeds\\thps3 has only some of THPS3's peds. The rest (Cruise
Ship's PedFem_A..D, the Neversoft girls) sit in the zone's ped pak,
data\\mod\\Zones\\z_<zone>\\z_<zone>ped.pak.wpc, as unnamed skin + texture
entries: the skin's checksum is models\\<m>\\<m>.skin and its last checksum
names the texture entry.

    th3_zone_peds.py <THUG data dir> <out data dir> <z_zoneped.pak.wpc> <model> [...]

converts each <model> (e.g. pedfem_d) with thaw_to_thug.py into
models/th3peds/th3_<model>/, where th3_level() (thaw_level_to_thug.py)
finds it for the ped type or model of the same name. <THUG data dir> needs
skeletons/thps5_human.ske.xbx (from pre/skeletons.prx)."""

import os
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from thaw_qb import crc  # noqa: E402

T_SKIN = 0x64112e85


def zone_models(pak):
    """{model name checksum: (skin bytes, tex bytes)} of a zone ped pak."""
    d = open(pak, 'rb').read()
    ents, o = [], 0
    while o + 32 <= len(d):
        t, off, sz, c1, _, _, c4, _ = struct.unpack_from('<8I', d, o)
        if t in (0, 0x2cb3ef3b):
            break
        ents.append((t, c1, c4, d[o + off:o + off + sz]))
        o += 32
    by = {c1: b for _, c1, _, b in ents}
    return {c1: (b, by.get(c4)) for t, c1, c4, b in ents if t == T_SKIN}


def convert(data, out, pak, names):
    import thaw_to_thug
    models = zone_models(pak)
    tmp = tempfile.mkdtemp()
    done = []
    for n in names:
        k = crc('models\\%s\\%s.skin' % (n, n))
        if k not in models or not models[k][1]:
            print('%s: not in %s' % (n, os.path.basename(pak)))
            continue
        base = os.path.join(tmp, n)
        open(base + '.skin.wpc', 'wb').write(models[k][0])
        open(base + '.tex.wpc', 'wb').write(models[k][1])
        nv, nt, a, b = thaw_to_thug.convert(data, out, base, 'th3peds', 'th3_' + n.lower())
        print('th3_%-20s %5d v %5d t  h %.1f' % (n.lower(), nv, nt, b[1] - a[1]))
        done.append(n)
    return done


if __name__ == '__main__':
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    convert(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:])
