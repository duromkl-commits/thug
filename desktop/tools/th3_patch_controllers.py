"""Make THPS3 script-only controllers live in an already converted rt_found.qb
(same result as thaw_level_to_thug's th3_controller, without a full reconvert)."""
import sys, struct
sys.path.insert(0, '/home/claude/thug/desktop/tools')
import th3_import as T
import thaw_level_to_thug as TL
from thaw_qb import crc
from thps4_to_thug import skip
qb_in, th3_lq, pak, qb_out = sys.argv[1:5]
q = bytearray(open(qb_in, 'rb').read())
lq = open(th3_lq, 'rb').read()
files = TL.read_pak(pak)
_, secs = TL.convert_scn(next(b for t, n, b in files if t == TL.T_SCN), {})
ctl = {n: v for n, v in T.controller_nodes(lq).items() if n not in set(secs)}
names = T.name_strings(lq)
CLASS, NAME, INERT, GO, CAS = crc('Class'), crc('Name'), crc('th4_unused'), crc('GameObject'), crc('CreatedAtStart')
i = q.find(b'\x16' + struct.pack('<I', crc('NodeArray')) + b'\x07') + 6
depth, start, f = 0, 0, {}
edits = []
while i < len(q) and q[i]:
    t = q[i]
    if t == 3:
        depth += 1
        if depth == 1: start, f = i, {}
    elif t == 4:
        if depth == 1 and f.get(NAME) in ctl and f.get(CLASS) == INERT:
            edits.append((start, i, f[NAME], f['class_at']))
        depth -= 1
    elif t == 6 and depth == 0:
        break
    elif t == 0x16 and depth == 1 and q[i + 5] == 7 and q[i + 6] == 0x16:
        k = struct.unpack_from('<I', q, i + 1)[0]
        f[k] = struct.unpack_from('<I', q, i + 7)[0]
        if k == CLASS: f['class_at'] = i + 7
    i = skip(q, i, 4)
for start, end, nm, cat in reversed(edits):
    struct.pack_into('<I', q, cat, GO)
    if ctl[nm][1]:
        q[end:end] = b'\x16' + struct.pack('<I', CAS)
    print('live:', names.get(nm), 'CreatedAtStart' if ctl[nm][1] else '')
open(qb_out, 'wb').write(q)
