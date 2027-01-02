"""THPS3's own peds for the ReTHAWed THPS3 levels.

ReTHAWed ships THPS3's levels with their peds stubbed out (Foundry's foreman
only ever "talks"). THPS3 itself (Marcus's PC copy: data\\thps3\\data) has
every ped's node, behaviour script and animation. For a converted level this
module gives:

  * the ped nodes made live: ReTHAWed's node (its position, links) with
    THPS3's CreatedAtStart, the THPS3 ped model converted from ReTHAWed's
    newPeds\\thps3 (models\\th3peds\\th3_<type>), THUG's ped skeleton, the
    THPS3 animations (animload_th3_ped, see th3_ped_anims.py) and no THUG
    ped logic: THPS3's scripts drive them;
  * THPS3's scripts those peds run (their TriggerScripts and everything they
    call that THUG doesn't define itself), straight from THPS3's binary qbs,
    which use THUG's script tokens except Random (fix_randoms);
  * the names ReTHAWed's own versions of those scripts have, to drop.
"""
import os
import struct

from thps4_to_thug import fix_randoms, skip, crc

# THUG level -> THPS3 level folder (Levels\<Foun>\foun.qb)
LEVELS = {'rt_found': 'Foun', 'rt_th3can': 'Can', 'rt_rio': 'Rio', 'rt_sub': 'Sub', 'rt_th3ap': 'Ap', 'rt_si': 'SI', 'rt_la': 'LA', 'rt_tok': 'Tok', 'rt_crushp': 'Shp'}

C_NODEARRAY, C_NAME, C_CLASS, C_TYPE = crc('NodeArray'), crc('Name'), crc('Class'), crc('Type')
C_TRIGGER, C_CREATED, C_PED = crc('TriggerScript'), crc('CreatedAtStart'), crc('Pedestrian')
ANIM_SET = 'animload_th3_ped'

# Levels whose goal and event scripts all come from THPS3 (every script of its
# level qb and its designer's <prefix>* scripts), not ReTHAWed's rewrites: those
# lean on THAW helpers (z_<zone>_rethawed.qb) THUG lacks, so the goals never
# fired. Other levels: ped and controller scripts only.
THPS3_SCRIPTS = {'rt_found': ('CJR_Foun_',)}


def top_items(d):
    """THPS3/THUG binary qb -> {checksum: item bytes} for scripts and globals."""
    out, i = {}, 0
    while i < len(d) and d[i]:
        t = d[i]
        if t == 0x23 and d[i + 1] == 0x16:
            j = i
            while j < len(d) and d[j] != 0x24:
                j = skip(d, j, 4)
            out[struct.unpack_from('<I', d, i + 2)[0]] = d[i:j + 1]
            i = j + 1
            continue
        if t == 0x16 and i + 5 < len(d) and d[i + 5] == 7:
            j, depth = i + 6, 0
            while j < len(d) and d[j] in (1, 2):	# 'NodeArray =' then a new line
                j = skip(d, j, 4)
            while j < len(d) and d[j]:
                if d[j] in (3, 5): depth += 1
                elif d[j] in (4, 6): depth -= 1
                elif d[j] in (1, 2) and depth == 0: break
                j = skip(d, j, 4)
            out[struct.unpack_from('<I', d, i + 1)[0]] = d[i:j]
            i = j
            continue
        i = skip(d, i, 4)
    return out


def defined_names(folder):
    """Every top-level name THUG's own qbs define (scripts and globals)."""
    names = set()
    for root, _, files in os.walk(folder):
        for f in files:
            if f.lower().endswith('.qb'):
                names |= set(top_items(open(os.path.join(root, f), 'rb').read()))
    return names


def cfunc_names():
    """THUG's C functions (ftables.cpp): a THPS3 script of the same name (its
    'goto', a JumpToScript wrapper) must not shadow them."""
    import re
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Code', 'Sk', 'Scripting', 'ftables.cpp')
    return {crc(n) for n in re.findall(r'\{\s*"([A-Za-z_0-9]+)"\s*,', open(f).read())}


def desktop_script_names():
    """Scripts the desktop port compiles in (custom_music.cpp): THPS3's
    Got_TrickSpot / Got_ScriptedN there hand the goal to the Pro Skater 3
    career; THPS3's own copies loaded with the level would replace them."""
    import re
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'custom_music.cpp')
    return {crc(n) for n in re.findall(r'"script (\w+)\\n"', open(f).read())}


def ped_nodes(d):
    """THPS3 level qb -> {node name: (type, TriggerScript, CreatedAtStart)}
    for its Pedestrian nodes."""
    i = d.find(b'\x16' + struct.pack('<I', C_NODEARRAY) + b'\x07')
    out = {}
    if i < 0:
        return out
    i += 6
    depth, f = 0, None
    while i < len(d) and d[i]:
        t = d[i]
        if t == 3:
            depth += 1
            if depth == 1: f = {}
        elif t == 4:
            if depth == 1 and f.get(C_CLASS) == C_PED and C_NAME in f:
                out[f[C_NAME]] = (f.get(C_TYPE), f.get(C_TRIGGER), C_CREATED in f)
            depth -= 1
        elif t == 6 and depth == 0:
            break
        elif t == 0x16 and depth == 1:
            c = struct.unpack_from('<I', d, i + 1)[0]
            if d[i + 5] == 7 and d[i + 6] == 0x16:
                f[c] = struct.unpack_from('<I', d, i + 7)[0]
            elif d[i + 5] != 7:
                f[c] = True
        i = skip(d, i, 4)
    return out


def name_strings(d):
    """THPS3's checksum-name entries ({checksum: name}): ReTHAWed's qbs have
    none, so Kill/Create prefix = "TRG_Ped_BucketOp" found no nodes."""
    i, out = 0, {}
    while i < len(d) and d[i]:
        if d[i] == 0x2b:
            e = d.index(b'\0', i + 5)
            out[struct.unpack_from('<I', d, i + 1)[0]] = d[i + 5:e].decode('latin1')
            i = e + 1
            continue
        i = skip(d, i, 4)
    return out


C_GAMEOBJ, C_MODEL = crc('GameObject'), crc('Model')


def controller_nodes(d):
    """THPS3 level qb -> {node name: (TriggerScript, CreatedAtStart)} for its
    model-less GameObjects: script-only controllers (Foundry's valve booth
    lights: Obj_ValveA_Booth_Control keeps Off/Red/Blue to one)."""
    i = d.find(b'\x16' + struct.pack('<I', C_NODEARRAY) + b'\x07')
    out = {}
    if i < 0:
        return out
    i += 6
    depth, f = 0, None
    while i < len(d) and d[i]:
        t = d[i]
        if t == 3:
            depth += 1
            if depth == 1: f = {}
        elif t == 4:
            if depth == 1 and f.get(C_CLASS) == C_GAMEOBJ and C_NAME in f and C_MODEL not in f \
                    and C_TRIGGER in f:
                out[f[C_NAME]] = (f[C_TRIGGER], C_CREATED in f)
            depth -= 1
        elif t == 6 and depth == 0:
            break
        elif t == 0x16 and depth == 1:
            c = struct.unpack_from('<I', d, i + 1)[0]
            if d[i + 5] == 7 and d[i + 6] == 0x16:
                f[c] = struct.unpack_from('<I', d, i + 7)[0]
            elif d[i + 5] == 7:
                f[c] = True
            else:
                f[c] = True
        i = skip(d, i, 4)
    return out


def refs(b):
    i, out = 0, set()
    while i < len(b):
        if b[i] == 0x16:
            out.add(struct.unpack_from('<I', b, i + 1)[0])
        i = skip(b, i, 4)
    return out


class Level:
    """What a converted level takes from THPS3 (see the module notes)."""

    def __init__(self, th3_data, thug_scripts, L):
        lv = LEVELS[L]
        sc = os.path.join(th3_data, 'Scripts')
        pool = {}
        for f in sorted(os.listdir(sc)):
            if f.lower().endswith('.qb'):
                pool.update(top_items(open(os.path.join(sc, f), 'rb').read()))
        lq = open(os.path.join(th3_data, 'Levels', lv, lv.lower() + '.qb'), 'rb').read()
        pool.update(top_items(lq))
        self.peds = ped_nodes(lq)
        self.names = name_strings(lq)
        self.controllers = controller_nodes(lq)
        thug = defined_names(thug_scripts) | cfunc_names() | desktop_script_names()
        todo = [s for _, s, _ in self.peds.values() if s in pool] + \
            [s for s, _ in self.controllers.values() if s in pool]
        if L in THPS3_SCRIPTS:
            todo += [c for c, b in top_items(lq).items() if b[0] == 0x23]
            nm = {}
            for f in sorted(os.listdir(sc)):
                if f.lower().endswith('.qb'):
                    nm.update(name_strings(open(os.path.join(sc, f), 'rb').read()))
            todo += [c for c, n in nm.items() if c in pool and pool[c][0] == 0x23
                     and n.lower().startswith(tuple(p.lower() for p in THPS3_SCRIPTS[L]))]
        self.items = {}
        self.thug_kept = set()
        while todo:
            c = todo.pop()
            if c in self.items:
                continue
            if c in thug:
                self.thug_kept.add(c)
                continue
            b = pool[c]
            if b[0] == 0x23:
                body, _ = fix_randoms(b[6:])
                b = b[:6] + body
            self.items[c] = b
            todo += [r for r in refs(b[6:] if b[0] == 0x23 else b[5:]) if r in pool]

    def rename(self, renames):
        """Calls by checksum, in the imported scripts."""
        for c, b in self.items.items():
            if b[0] != 0x23:
                continue
            b = bytearray(b)
            i = 6
            while i < len(b):
                if b[i] == 0x16 and struct.unpack_from('<I', b, i + 1)[0] in renames:
                    struct.pack_into('<I', b, i + 1, renames[struct.unpack_from('<I', b, i + 1)[0]])
                i = skip(b, i, 4)
            self.items[c] = bytes(b)

    def code(self):
        """The imported items, as top-level qb lines."""
        return b''.join(b'\x01' + b for b in self.items.values())


def anim_set_script(names):
    """script animload_th3_ped: THPS3's ped animations by their THPS3 names,
    under their own reference checksum (the peds' AnimName)."""
    from thps4_to_thug import script_bytes
    return script_bytes(ANIM_SET, ANIM_SET, [('anims\\th3ped\\%s.ska' % n.lower(), crc(n)) for n in names])


def level_anims_script():
    """script load_level_anims (levels.qb runs it while the level loads)."""
    return struct.pack('<BBI', 0x23, 0x16, crc('load_level_anims')) + b'\x01' + \
        struct.pack('<BI', 0x16, crc(ANIM_SET)) + b'\x01\x24\x01'
