#!/usr/bin/env python3
"""THPS1 levels: their gaps as THPS1 had them, per level (after
thaw_level_to_thug.py; patches <L>.qb and <L>.col.xbx in place, a second run
changes nothing).

THPS1's own gaps: SLUS_008.60's gap table (u16 id, u16 score, u32 name, see
/mnt/project-files/thps1/exe_gap_table.txt) and the level's .trg command
points (op 0xc9 <start trigger crc> <gap id>: crossing the trigger object
whose psx model has that name starts it, the command point's own trigger
ends it). ReTHAWed's zone has most of them as EndGap scripts on rails and
trigger planes; per level, LEVELS says what differs:

  score   {text: score}          EndGap score = THPS1's
  rename  {text: new text}       EndGap text = THPS1's (same string token,
                                 the new text NUL-padded: no byte moves)
  drop    [text]                 EndGaps THPS1 never had become blank lines
  planes  [(name, quad, script)] trigger planes ReTHAWed lacks: a double-
                                 sided non-collidable trigger quad in the
                                 collision (like ReTHAWed's own gap planes,
                                 face flags 0x50), a LevelGeometry node of
                                 that name and its TriggerScript
Usage: thps1_gaps.py <levels/<L> folder>
"""
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from thps4_to_thug import skip, crc  # noqa: E402

FLAGS_AIR = ['CANCEL_GROUND', 'CANCEL_MANUAL', 'CANCEL_WALL', 'CANCEL_RAIL']	# ReTHAWed's own air gaps' flags

LEVELS = {
    # THPS1 Warehouse (skware): exe gap ids 1001-1009, 11000-11001, 21000-21008
    'rt_ware': dict(
        score={'Kicker 2 Ledge': 200},			# 11001: 200 (ReTHAWed 500)
        rename={'Taxi 2 HP Rail': ('Taxi 2 Rail', 1000)},	# 21003 TAXI 2 RAIL 1000 (ReTHAWed 500)
        drop=['Enjoi the Lip'],				# not a THPS1 gap (no exe entry, no trg use)
        # 1009 FACEPLANT 400: starts crossing psx model 40 (trg cmd 160), ends
        # crossing model 22 (cmd 105); quads = the PS1 models through the
        # level's PS1 -> port transform (thps1/levels/rt_ware.json)
        planes=[('TH1_SkWare_Faceplant_Start',
                 [(-540.2, 342.8, -942.3), (-540.2, -470.8, -942.3), (-1260.9, -470.8, -942.3), (-1260.9, 342.8, -942.3)],
                 ('start', 'TH1_SkWare_Faceplant', FLAGS_AIR)),
                ('TH1_SkWare_Faceplant_End',
                 [(-540.2, 195.5, -1738.7), (-540.2, -618.1, -1738.7), (-1260.9, -618.1, -1738.7), (-1260.9, 195.5, -1738.7)],
                 ('end', 'TH1_SkWare_Faceplant', 400, 'Faceplant'))]),
}

N = lambda c: b'\x16' + struct.pack('<I', c)
EQ = b'\x07'
C_ENDGAP, C_TEXT, C_SCORE = crc('EndGap'), crc('text'), crc('score')
C_NODEARRAY = crc('NodeArray')


def endgap_lines(d):
    """[(start, end, text, score offset)] for every EndGap line (end = its
    newline) in the qb's scripts."""
    out, i = [], 0
    while i < len(d) and d[i]:
        if d[i] == 0x16 and struct.unpack_from('<I', d, i + 1)[0] == C_ENDGAP:
            j, txt, so = i, None, None
            while j < len(d) and d[j] not in (1, 2):
                if d[j] == 0x16 and d[j + 5] == 7:
                    c = struct.unpack_from('<I', d, j + 1)[0]
                    if c == C_TEXT and d[j + 6] == 0x1b:
                        n = struct.unpack_from('<I', d, j + 7)[0]
                        txt = (j + 6, d[j + 11:j + 11 + n].split(b'\0')[0].decode('latin1'), n)
                    elif c == C_SCORE and d[j + 6] == 0x17:
                        so = j + 7
                j = skip(d, j, 4)
            out.append((i, j, txt, so))
            i = j
            continue
        i = skip(d, i, 4)
    return out


def script_bytes(name, what):
    b = b'\x23' + N(crc(name)) + b'\x01'
    if what[0] == 'start':
        _, gap, flags = what
        b += N(crc('StartGap')) + N(crc('GapID')) + EQ + N(crc(gap)) + N(crc('flags')) + EQ + b'\x05' + \
            b''.join(N(crc(f)) for f in flags) + b'\x06\x01'
    else:
        _, gap, score, text = what
        t = text.encode('latin1') + b'\0'
        b += N(C_ENDGAP) + N(crc('GapID')) + EQ + N(crc(gap)) + N(C_SCORE) + EQ + b'\x17' + struct.pack('<i', score) + \
            N(C_TEXT) + EQ + b'\x1b' + struct.pack('<I', len(t)) + t + b'\x01'
    return b + b'\x24\x01'


def node_bytes(name, pos, script):
    """A LevelGeometry node like ReTHAWed's gap planes' (Pos, Angles, Name,
    Class, CreatedAtStart, TriggerScript)."""
    v = lambda *f: b'\x1e' + struct.pack('<3f', *f)
    return (b'\x03' + N(crc('Pos')) + EQ + v(*pos) + N(crc('Angles')) + EQ + v(0, 0, 0) +
            N(crc('Name')) + EQ + N(crc(name)) + N(crc('Class')) + EQ + N(crc('LevelGeometry')) +
            N(crc('CreatedAtStart')) + N(crc('TriggerScript')) + EQ + N(crc(name + '_Script')) + b'\x04\x01')


def nodearray_end(d):
    """Offset of the NodeArray's closing bracket."""
    i = d.find(N(C_NODEARRAY) + EQ)
    j, depth = i + 6, 0
    while j < len(d) and d[j] in (1, 2):
        j = skip(d, j, 4)
    while j < len(d):
        t = d[j]
        if t in (3, 5): depth += 1
        elif t in (4, 6):
            depth -= 1
            if depth == 0 and t == 6: return j
        j = skip(d, j, 4)
    raise ValueError('no NodeArray end')


def fix_qb(d, spec):
    d = bytearray(d)
    n = [0, 0, 0]
    for s, e, txt, so in endgap_lines(bytes(d)):
        if not txt: continue
        to, t, ln = txt
        if t in spec.get('drop', ()):
            d[s:e] = b'\x01' * (e - s); n[2] += 1
            continue
        if t in spec.get('rename', {}):
            new, sc = spec['rename'][t]
            nb = new.encode('latin1')
            assert len(nb) < ln, (t, new)
            d[to + 5:to + 5 + ln] = nb + b'\0' * (ln - len(nb)); n[1] += 1
            if so is not None: struct.pack_into('<i', d, so, sc)
        elif t in spec.get('score', {}) and so is not None:
            struct.pack_into('<i', d, so, spec['score'][t]); n[0] += 1
    added = 0
    for name, quad, what in spec.get('planes', ()):
        if N(crc(name)) in d: continue			# already there
        end = nodearray_end(bytes(d))
        d[end:end] = node_bytes(name, np.mean(quad, 0), what)
        z = len(d) - 1					# before the end-of-file token
        assert d[z] == 0
        d[z:z] = script_bytes(name + '_Script', what)
        added += 1
    print('  qb: %d scores, %d renamed, %d EndGaps dropped, %d trigger planes added' % (n[0], n[1], n[2], added))
    return bytes(d)


def fix_col(d, spec):
    """Appends one collision object per new plane: 4 verts, 4 faces (both
    sides), face flags 0x50 (non-collidable trigger), terrain 1, one leaf BSP
    node, like the converter's other objects (thaw_level_to_thug.convert_col)."""
    ver, nobj, tv, nfl, nfs, _, _, _ = struct.unpack_from('<8i', d, 0)
    assert ver == 9 and nfs == 0
    objs = [bytearray(d[32 + 64 * i:96 + 64 * i]) for i in range(nobj)]
    have = {struct.unpack_from('<I', o, 0)[0] for o in objs}
    new = [(n, q) for n, q, _ in spec.get('planes', ()) if crc(n) not in have]
    if not new:
        print('  col: nothing to add')
        return d
    vb = (32 + 64 * nobj + 15) & ~15
    verts = d[vb:vb + tv * 12]
    inten = d[vb + tv * 12:vb + tv * 13]
    fb = (vb + tv * 13 + 3) & ~3
    faces = d[fb:fb + nfl * 10]
    p = fb + nfl * 10 + (2 if nfl & 1 else 0)
    nn = struct.unpack_from('<i', d, p)[0]
    nodes = d[p + 4:p + 4 + nn]
    fidx = d[p + 4 + nn:]
    nidx = len(fidx) // 2
    for name, q in new:
        q = np.array(q, np.float32)
        lo, hi = q.min(0), q.max(0)
        o = struct.pack('<IHHHBBI', crc(name), 0, 4, 4, 0, 0, len(faces)) + struct.pack('<8f', *lo, 0, *hi, 0)
        o += struct.pack('<4I', tv * 12, len(nodes), tv, 0)
        objs.append(bytearray(o))
        verts += q.astype('<f4').tobytes()
        inten += b'\x80' * 4
        for a, b, c in ((0, 1, 2), (0, 2, 3), (1, 0, 2), (2, 0, 3)):
            faces += struct.pack('<HH3H', 0x50, 1, a, b, c)
        nodes += struct.pack('<BBHI', 3, 0, 4, nidx)
        fidx += struct.pack('<4H', 0, 1, 2, 3)
        nidx += 4
        tv += 4; nfl += 4; nobj += 1
    out = bytearray(struct.pack('<8i', 9, nobj, tv, nfl, 0, tv, 0, 0) + b''.join(objs))
    out += bytes(((len(out) + 15) & ~15) - len(out))
    out += verts + inten
    out += bytes(((len(out) + 3) & ~3) - len(out))
    out += faces
    if nfl & 1:
        out += bytes(2)
    out += struct.pack('<i', len(nodes)) + nodes + fidx
    print('  col: %d trigger planes added' % len(new))
    return bytes(out)


def main(folder):
    L = os.path.basename(os.path.normpath(folder))
    spec = LEVELS[L]
    qb = os.path.join(folder, L + '.qb')
    col = os.path.join(folder, L + '.col.xbx')
    q = open(qb, 'rb').read()
    open(qb, 'wb').write(fix_qb(q, spec))
    c = open(col, 'rb').read()
    open(col, 'wb').write(fix_col(c, spec))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
