#!/usr/bin/env python3
"""Pro Skater 1 career data: the level threads' findings -> thps1_career.txt
(read by desktop_th3_glue.cpp th1_data), next to thug.exe.

  th1_career.py <levels dir with <folder>.json> <SLUS_008.60> <out thps1_career.txt>

Unlocks come from the PS1 exe's own level table (file 0x95b98, 9 records of
0x78 bytes: word 15 = tapes, word 16 = medals). Letters, tape and the 5
objects come from each json ("letters" {S:[x,y,z]...}, "tape" [x,y,z],
"objects" [{"pos":[x,y,z], "model", "radius": optional}] or "object_lines",
"start" {"pos":[x,y,z], "heading": degrees}),
already in port coordinates."""
import json, os, struct, sys

FOLDERS = ['rt_ware', 'SC', 'rt_ma', 'rt_ch', 'rt_dn', 'DJ', 'rt_burn', 'rt_th1sf', 'rt_ros']

def main(ldir, exe, out):
    d = open(exe, 'rb').read()
    lines = ['# Pro Skater 1 career data (desktop/tools/th1_career.py)']
    for i, f in enumerate(FOLDERS):
        w = struct.unpack_from('<30I', d, 0x95b98 + i * 0x78)
        lines.append('unlock %s %d %d' % (f, w[15], w[16]))
    for f in FOLDERS:
        p = os.path.join(ldir, f + '.json')
        if not os.path.exists(p):
            continue
        j = json.load(open(p))
        for k, v in (j.get('letters') or {}).items():
            if k in 'SKATE' and isinstance(v, list) and len(v) == 3:
                lines.append('%s %s %.1f %.1f %.1f' % (f, k, *v))
        st = j.get('start')	# THPS1's own run start: {"pos": [x,y,z], "heading": degrees}
        if isinstance(st, dict) and isinstance(st.get('pos'), list) and len(st['pos']) == 3:
            lines.append('%s start %.1f %.1f %.1f %.1f' % (f, *st['pos'], st.get('heading', 0.0)))
        t = j.get('tape')
        if isinstance(t, list) and len(t) == 3:
            lines.append('%s tape %.1f %.1f %.1f' % (f, *t))
        if j.get('object_lines'):	# the level thread's own lines win (models, radii)
            lines += [l for l in j['object_lines'] if l.split()[:2] == [f, 'object']]
            continue
        for o in j.get('objects') or []:
            if isinstance(o, dict) and isinstance(o.get('pos'), list) and len(o['pos']) == 3:
                lines.append('%s object %.1f %.1f %.1f %s%s' % (f, *o['pos'], o.get('model') or '-',
                             (' %g' % o['radius']) if o.get('radius') else ''))
    open(out, 'w').write('\n'.join(lines) + '\n')
    print(len(lines), 'lines ->', out)

if __name__ == '__main__':
    main(*sys.argv[1:4])
