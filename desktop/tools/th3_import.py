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

# Levels that take THPS3's whole level script set, not only its peds': every
# node's TriggerScript and what it calls replaces ReTHAWed's version, and the
# level's objects start as THPS3 starts them (node_created). ReTHAWed left
# their goal objects (Suburbia's axe, boards, branches) to its own goal
# scripts, which never run in the Pro Skater 3 career.
def level_options(L):
    """th3_levels/<L>.txt '+option' lines (+all_triggers, +thps3_created,
    +keep_startup: with +all_triggers, restarts and goal pickups keep
    ReTHAWed's scripts, see startup_node)."""
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'th3_levels', L + '.txt')
    return {l.split('#')[0].strip()[1:] for l in open(f) if l.startswith('+')} if os.path.exists(f) else set()


# Levels that run THPS3's whole script set and its CreatedAtStart (Suburbia)
FULL = {L for L in ('rt_sub', 'rt_found', 'rt_la', 'rt_si', 'rt_th3can', 'rt_rio', 'rt_tok', 'rt_th3ap', 'rt_crushp')
        if 'all_triggers' in level_options(L)}

C_NODEARRAY, C_NAME, C_CLASS, C_TYPE = crc('NodeArray'), crc('Name'), crc('Class'), crc('Type')
C_TRIGGER, C_CREATED, C_PED = crc('TriggerScript'), crc('CreatedAtStart'), crc('Pedestrian')
ANIM_SET = 'animload_th3_ped'
# The Pro Skater 3 career's own (custom_music.cpp: DesktopTH3Got): THPS3's
# call SetGoal with THPS3's goal numbers, which THUG's career doesn't know.
DESKTOP_OWN = {crc(n) for n in ('Got_TrickSpot', 'Got_Scripted1', 'Got_Scripted2', 'Got_Scripted3')}

# THPS3 scripts a level's goals need beyond its peds and controllers: they
# replace ReTHAWed's guesses of the same name (ReTHAWed's run goals through
# THAW goal flags THPS3's peds never see). Airport: the restart nodes' loading
# script (creates the ticket controller, pickpockets, start peds, choppers),
# the ticket pickup and the country flags (flags sent to THPS3's counters).
# A name ending in * takes every THPS3 level script it begins.
LEVEL_SCRIPTS = {
    'rt_th3ap': ['CPF_AP_LoadingScript', 'CPF_AP_GotTicket', 'CPF_AP_FLAG_COUNTER',
                 'APTRGP_EndArea_Flag_*',	# (ReTHAWed calls it with country = X)
                 # trigger planes ReTHAWed emptied: they create and kill the
                 # terminal's peds, pickpockets, family and security guards
                 'APTRGP_Create*', 'APTRGP_Kill*', 'APTRGP_Security*'],
}

# THPS3 goal-object scripts the Pro Skater 3 career does itself
# (desktop_th3_glue.cpp: S-K-A-T-E, the secret tape; decks and stat points
# are skipped): never imported, so THPS3's loading scripts skip them.
GLUE_OWNED = {crc(n) for n in ('SetUpSkaterDefaults', 'CreateSkateLines', 'CreateDeckIcon',
                               'CreateSecretTape', 'CreateTrickPoints')}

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


def runtime_names():
    """Scripts the desktop build compiles at boot (desktop/src/*.cpp,
    "script <name>" lines): a level qb's script of the same name would
    replace them (ParseQB), so THPS3's own versions are not imported. THPS3's
    Got_TrickSpot / Got_ScriptedN are such bridges to the Pro Skater 3 career
    (DesktopTH3Got): THPS3's copies call THUG's SetGoal, which never counts."""
    import re
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src')
    out = set()
    for f in os.listdir(d):
        if f.endswith('.cpp'):
            out |= {crc(n) for n in re.findall(r'"script ([A-Za-z_0-9]+)\\n"', open(os.path.join(d, f), errors='replace').read())}
    return out


def member_names():
    """THUG's object member functions (ftables.cpp's name list: Obj_*,
    TriggerType, Vibrate...), which scripts call like C functions."""
    import re
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Code', 'Sk', 'Scripting', 'ftables.cpp')
    return {crc(n) for n in re.findall(r'^\s*"([A-Za-z_0-9]+)",', open(f).read(), re.M)}


def ped_nodes(d, cls=C_PED):
    """THPS3 level qb -> {node name: (type, TriggerScript, CreatedAtStart)}
    for its Pedestrian nodes (or its nodes of class cls)."""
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
            if depth == 1 and f.get(C_CLASS) == cls and C_NAME in f:
                out[f[C_NAME]] = (f.get(C_TYPE) or f.get(C_MODEL), f.get(C_TRIGGER), C_CREATED in f)
            depth -= 1
        elif t == 6 and depth == 0:
            break
        elif t == 0x16 and depth == 1:
            c = struct.unpack_from('<I', d, i + 1)[0]
            if d[i + 5] == 7 and d[i + 6] == 0x16:
                f[c] = struct.unpack_from('<I', d, i + 7)[0]
            elif c == C_MODEL and d[i + 5] == 7 and d[i + 6] == 0x1b:
                n = struct.unpack_from('<I', d, i + 7)[0]
                f[c] = crc(d[i + 11:i + 10 + n].decode('latin1'))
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


def node_fields(d):
    """THPS3 level qb -> [{field: value}] for every node (names as checksums,
    bare flags True)."""
    i = d.find(b'\x16' + struct.pack('<I', C_NODEARRAY) + b'\x07')
    out = []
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
            if depth == 1: out.append(f)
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


def node_triggers(d):
    """THPS3 level qb -> {node name: (class, TriggerScript)} for every node with one."""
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
            if depth == 1 and C_NAME in f and C_TRIGGER in f:
                out[f[C_NAME]] = (f.get(C_CLASS), f[C_TRIGGER])
            depth -= 1
        elif t == 6 and depth == 0:
            break
        elif t == 0x16 and depth == 1 and d[i + 5] == 7 and d[i + 6] == 0x16:
            f[struct.unpack_from('<I', d, i + 1)[0]] = struct.unpack_from('<I', d, i + 7)[0]
        i = skip(d, i, 4)
    return out


# THPS3 globals a converted level must not take: stat points and deck icons
# are left out of the Pro Skater 3 career; the competition's run-in is the
# competition system's.
NOT_TAKEN = {crc(n) for n in ('Goal_Stat_Point', 'Goal_Deck_Icon', 'SkaterWaitForRunIn')}


# Levels whose THPS3 scripts hide and show whole areas by prefix as the
# skater moves (Airport: Invisible prefix = "StartMidArea"...). That was
# THPS3's draw-distance culling for the PS2; the converted level draws all of
# it, and one missed trigger would leave an area invisible. Those lines go.
NO_CULL = {'rt_th3ap'}
C_VISIBLE, C_INVISIBLE, C_PREFIX = crc('Visible'), crc('Invisible'), crc('prefix')


def drop_culling(b):
    """Script body with its 'Visible/Invisible prefix = ...' lines blanked
    (same length, end-of-line tokens, so every jump offset still holds)."""
    # (runs on take()'s scripts: their Randoms are THUG's 6-byte items)
    b = bytearray(b)
    i, start = 0, 0
    while i < len(b) and b[i] != 0x24:
        if b[i] in (1, 2):
            start = skip(b, i, 6)
        elif b[i] == 0x16 and i == start and struct.unpack_from('<I', b, i + 1)[0] in (C_VISIBLE, C_INVISIBLE):
            j, pre = i, False
            while j < len(b) and b[j] not in (1, 2):
                pre |= b[j] == 0x16 and struct.unpack_from('<I', b, j + 1)[0] == C_PREFIX
                j = skip(b, j, 6)
            if pre:
                b[i:j] = b'\x01' * (j - i)
            i = j
            continue
        i = skip(b, i, 6)
    return bytes(b)


C_VEHICLE, C_ANIMATING = crc('Vehicle'), crc('AnimatingObject')


def vehicle_nodes(d):
    """THPS3 level qb -> {node name: (model, TriggerScript or None, CreatedAtStart)}
    for its vehicles (Tokyo's cars, bullet trains and jets: Model = "buick_blue")
    and its animating objects (Tokyo's crowd, Model = "crowd_a"). Those have
    no trigger script here: THPS3 animated them with crowd animations
    (JS_Crowd: Obj_CycleAnim CrowdIdle...) that ReTHAWed's model can't play."""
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
            if depth == 1 and f.get(C_CLASS) in (C_VEHICLE, C_ANIMATING) and C_NAME in f and \
                    isinstance(f.get(C_MODEL), str):
                out[f[C_NAME]] = (f[C_MODEL], f.get(C_TRIGGER) if f[C_CLASS] == C_VEHICLE else None,
                                  C_CREATED in f)
            depth -= 1
        elif t == 6 and depth == 0:
            break
        elif t == 0x16 and depth == 1:
            c = struct.unpack_from('<I', d, i + 1)[0]
            if d[i + 5] == 7 and d[i + 6] == 0x16:
                f[c] = struct.unpack_from('<I', d, i + 7)[0]
            elif d[i + 5] == 7 and d[i + 6] == 0x1b:
                n = struct.unpack_from('<I', d, i + 7)[0]
                f[c] = d[i + 11:i + 10 + n].decode('latin1')
            else:
                f[c] = True
        i = skip(d, i, 4)
    return out


# THPS3's skater kills: a node whose trigger script reaches one of these
# is a kill zone (Tokyo's canals: SK3_KillSkater_Water)
KILLS = {crc(n) for n in ('Killskater', 'Killskater_Bail', 'SK3_KillSkater', 'SK3_KillSkater_Water',
                          'SK3_KillSkater_Pungee', 'SK3_Killskater_Finish')}


def kill_nodes(triggers, pool):
    """Node names (of node_triggers) whose trigger script calls a THPS3
    kill, directly or through other THPS3 scripts of the pool."""
    k = set(KILLS)
    for _ in range(4):
        k |= {c for c, b in pool.items() if any(b'\x16' + struct.pack('<I', x) in b for x in k)}
    return {n for n, (_, s) in triggers.items() if s in k}


C_RESTART = crc('Restart')


def startup_node(f, names):
    """A restart, goal pickup (TRG_Goal_*: letters, tape, decks) or stat
    point node (its fields): THPS3's scripts there are its career's own
    startup (Canada's restarts run AJC_Script_Can_Loading_Script:
    SetUpSkaterDefaults, letters, tape, MakeSkaterGoto StartSkating1), which
    the Pro Skater 3 career does itself. Option +keep_startup."""
    return f.get(C_CLASS) == C_RESTART or \
        names.get(f.get(C_NAME), '').startswith(('TRG_Goal_', 'TRG_Stat_Point'))


def refs(b, rnd=4):
    """Names a script body or global uses. rnd: bytes per Random item (4 as
    THPS3 writes them, 6 once fix_randoms made them THUG's: read as 4, a
    script was misread past its first Random, so Canada's
    AJC_Can_Script_Goal_Finished kept THPS3's IsCareerMode unrenamed)."""
    i, out = 0, set()
    while i < len(b):
        if b[i] == 0x16:
            out.add(struct.unpack_from('<I', b, i + 1)[0])
        i = skip(b, i, rnd)
    return out


def level_take(L):
    """th3_levels/<L>.txt: THPS3 scripts a level takes over from ReTHAWed's
    (one name a line, # comments): its level events ReTHAWed stubbed out,
    changed or left undefined. What they call comes along, as for the peds."""
    f = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'th3_levels', L + '.txt')
    if not os.path.exists(f):
        return []
    names = [l.split('#')[0].strip() for l in open(f)]
    return [crc(n) for n in names if n and not n.startswith('+')]  # +option lines: level_options


C_LOADSOUND = crc('LoadSound')


def startup_sounds(b):
    """THPS3's <Lv>_Startup LoadSound lines (the level's own sounds, with their
    volume, dropoff and pitch) -> the same lines for THPS3's loose files,
    "@thps3\\data\\Sounds\\Tok\\Tok_jet.wav" (THUG's own sound wins when it
    has one of that name: LoadSound skips a loaded name)."""
    if not b or b[0] != 0x23:
        return b''
    out, i, n = bytearray(), 6, len(b)
    while i < n and b[i] != 0x24:
        if b[i] == 0x16 and struct.unpack_from('<I', b, i + 1)[0] == C_LOADSOUND and b[i + 5] == 0x1b:
            j = i
            while j < n and b[j] not in (1, 2, 0x24):
                j = skip(b, j, 4)
            ln = struct.unpack_from('<I', b, i + 6)[0]
            path = b[i + 10:i + 9 + ln].decode('latin1')
            np_ = ('@thps3\\data\\Sounds\\%s.wav' % path).encode() + b'\0'
            out += b'\x01' + b[i:i + 5] + b'\x1b' + struct.pack('<I', len(np_)) + np_ + b[i + 10 + ln:j]
            i = j
            continue
        i = skip(b, i, 4)
    return bytes(out + b'\x01') if out else b''


class Level:
    """What a converted level takes from THPS3 (see the module notes)."""

    def __init__(self, th3_data, thug_scripts, L):
        lv = LEVELS[L]
        self.L = L
        sc = os.path.join(th3_data, 'Scripts')
        pool = {}
        for f in sorted(os.listdir(sc)):
            if f.lower().endswith('.qb'):
                pool.update(top_items(open(os.path.join(sc, f), 'rb').read()))
        lq = open(os.path.join(th3_data, 'Levels', lv, lv.lower() + '.qb'), 'rb').read()
        pool.update(top_items(lq))
        self.peds = ped_nodes(lq)
        # THPS3's animals and crowd stands (Skater Island's sharks, birds,
        # crowds): static models from th3_animals.py
        self.animals = ped_nodes(lq, crc('AnimatingObject'))
        self.names = name_strings(lq)
        self.controllers = controller_nodes(lq)
        self.vehicles = vehicle_nodes(lq)
        self.triggers = node_triggers(lq)
        self.kills = kill_nodes(self.triggers, pool)
        self.pool = pool
        self.thug = thug = defined_names(thug_scripts) | cfunc_names() | runtime_names() | DESKTOP_OWN
        todo = [s for _, s, _ in self.peds.values() if s in pool] + \
            [s for s, _ in self.controllers.values() if s in pool] + \
            [s for s in level_take(L) if s in pool] + \
            [crc(n) for n in LEVEL_SCRIPTS.get(L, ()) if crc(n) in pool] + \
            [c for n in LEVEL_SCRIPTS.get(L, ()) if n.endswith('*') for c, m in self.names.items()
             if c in pool and m.lower().startswith(n[:-1].lower())] + \
            [s for _, s, _ in self.vehicles.values() if s in pool] + \
            [s for _, s, _ in self.animals.values() if s in pool]
        thug |= GLUE_OWNED
        self.sounds = startup_sounds(pool.get(crc(lv + '_Startup')))
        if L in THPS3_SCRIPTS:
            todo += [c for c, b in top_items(lq).items() if b[0] == 0x23]
            nm = {}
            for f in sorted(os.listdir(sc)):
                if f.lower().endswith('.qb'):
                    nm.update(name_strings(open(os.path.join(sc, f), 'rb').read()))
            todo += [c for c, n in nm.items() if c in pool and pool[c][0] == 0x23
                     and n.lower().startswith(tuple(p.lower() for p in THPS3_SCRIPTS[L]))]
        # {node name: CreatedAtStart} in THPS3, for FULL levels
        self.created = {}
        opts = level_options(L)
        if L in FULL:
            for f in node_fields(lq):
                if C_NAME in f:
                    self.created[f[C_NAME]] = C_CREATED in f
                if f.get(C_TRIGGER) in pool and not ('keep_startup' in opts and startup_node(f, self.names)):
                    todo.append(f[C_TRIGGER])
        # Every level: ReTHAWed dropped CreatedAtStart from proximity nodes
        # THPS3 has it on (Skater Island's 20 perched birds were never made)
        for n, (_, _, c) in ped_nodes(lq, crc('ProximNode')).items():
            self.created.setdefault(n, c)
        self.items = {}
        self.thug_kept = set()
        self.take(todo)

    def replace_stubs(self, rt_scripts, rt_defined, rt_refs, is_stub, rt_calls=None):
        """THPS3's own scripts where ReTHAWed's are stubs or missing.

        ReTHAWed made every proximity trigger 'return' first (Skater
        Island's sharks, crowds, judges, fish and ocean sounds were never
        created), emptied or Die'd some node scripts (crowds, trash cans) and
        left out scripts its own ones still call (Skater Island's sprinklers,
        crowds, reverb zones, career door/cannon flags). rt_scripts: the zone's
        scripts {checksum: THAW code}; rt_defined: every name the zone
        defines; rt_refs: every name its scripts use; rt_calls: {script:
        names it calls}. A ReTHAWed script that calls what neither THUG nor
        the zone nor THPS3 has (THAW's particle functions in Skater
        Island's cannon scripts: THUG ends a script there), or calls such a
        script of the zone, is THPS3's own too."""
        todo = []
        known = self.thug | member_names() | rt_defined | set(self.pool)
        bad = {c for c, calls in (rt_calls or {}).items() if calls - known}
        grew = True
        while grew:
            grew = False
            for c, calls in (rt_calls or {}).items():
                if c not in bad and calls & bad:
                    bad.add(c); grew = True
        self.broken = bad
        todo += [c for c in bad if c in self.pool and c not in self.thug and len(self.pool[c]) > 8]
        for cls, c in self.triggers.values():
            if c not in self.pool or c in self.thug:
                continue
            # (THPS3's own empty ones are left as they are)
            if c in rt_scripts and is_stub(rt_scripts[c]) and len(self.pool[c]) > 8:
                todo.append(c)
        for c in rt_refs:
            if c in self.pool and c not in rt_defined and c not in self.thug and c not in NOT_TAKEN:
                todo.append(c)
        n = len(self.items)
        self.take(todo)
        return len(self.items) - n

    def take(self, todo):
        pool, thug = self.pool, self.thug
        while todo:
            c = todo.pop()
            if c in self.items or c in NOT_TAKEN:
                continue
            if c in thug:
                self.thug_kept.add(c)
                continue
            b = pool[c]
            if b[0] == 0x23:
                body, _ = fix_randoms(b[6:])
                b = b[:6] + body
            self.items[c] = b
            todo += [r for r in (refs(b[6:], 6) if b[0] == 0x23 else refs(b[5:])) if r in pool]

        if self.L in NO_CULL:
            for c, b in list(self.items.items()):
                if b[0] == 0x23:
                    self.items[c] = b[:6] + drop_culling(b[6:])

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
                i = skip(b, i, 6)		# take() made its Randoms THUG's
            self.items[c] = bytes(b)

    def code(self):
        """The imported items, as top-level qb lines."""
        return b''.join(b'\x01' + b for b in self.items.values())


def anim_set_script(names):
    """script animload_th3_ped: THPS3's ped animations by their THPS3 names,
    under their own reference checksum (the peds' AnimName)."""
    from thps4_to_thug import script_bytes
    have = {n.lower() for n in names}
    alias = [('anims\\th3ped\\%s.ska' % m, crc(f)) for f, m in FEM_FALLBACK.items()
             if f.lower() not in have and m in have]
    return script_bytes(ANIM_SET, ANIM_SET, [('anims\\th3ped\\%s.ska' % n.lower(), crc(n)) for n in names] + alias)


# THPS3's women (PedFem_A..: Airport's families and ticket agent, Cruise Ship)
# play their own set, Anims\pedfem_a\pedfem_a_<Name>.ska, which the THPS3 data
# the converter has doesn't carry yet: until it does, the men's take of each
# move stands in, so they idle, turn and walk instead of holding a T-pose.
FEM_FALLBACK = {'Idle1': 'idle', 'Idle2': 'idle2', 'Idle1ToIdle2': 'idletoidle2', 'Idle2ToIdle1': 'idle2toidle',
                'Idle1Rotate': 'rotateleft', 'Idle1ToWalk': 'idletowalk', 'Idle1ToRun': 'idletorun',
                'RunToIdle1': 'runtoidle'}


def level_anims_script():
    """script load_level_anims (levels.qb runs it while the level loads)."""
    return struct.pack('<BBI', 0x23, 0x16, crc('load_level_anims')) + b'\x01' + \
        struct.pack('<BI', 0x16, crc(ANIM_SET)) + b'\x01\x24\x01'
