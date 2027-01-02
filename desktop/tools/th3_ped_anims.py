"""THPS3 PC ped animations -> THUG.

THPS3 animates its peds on a 14-bone skeleton (pedestrian_a: root, pelvis,
legs, spine, head, upper and lower arms), in RenderWare .ska files
(data\\Anims\\pedestrian_a\\pedestrian_a_<Name>.ska). THUG's ped skeleton
(thps5_human) comes from the same Neversoft Max rig: same zero pose (Z up,
arms down, facing -Y) and the same quaternion convention, so each THPS3
bone's local rotation is copied onto its THUG bone. The spine's bend is
spread over THUG's three spine bones and the head's over neck and head;
bones THPS3 lacks (collars, hands, fingers, cloth) hold THUG's Ped_M_Idle1
first frame. Output: THUG .ska.xbx (uncompressed keys at 60 fps).

    python3 th3_ped_anims.py <thps3 data> <thug Data>   ->  <thug Data>/anims/th3ped/<Name>.ska.xbx

and the anim set script the converted levels load (animload_th3_ped).
"""
import os
import struct
import sys

import numpy as np

# Ped_M_Idle1, first frame: the pose of the bones THPS3 lacks
IDLE_Q = [
    (0.70709, 0.00000, 0.00000, 0.70712), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.05664, 0.99839),
    (-0.05652, 0.09412, 0.21167, 0.97116), (0.11774, 0.00000, 0.00000, 0.99304),
    (-0.01849, 0.09076, -0.10535, 0.99011), (0.00000, -0.20789, 0.00000, 0.97815),
    (0.00000, -0.19507, 0.00000, 0.98079), (0.00000, -0.20789, 0.00000, 0.97815),
    (0.00000, -0.19507, 0.00000, 0.98079), (0.11896, -0.21637, -0.00372, 0.96903),
    (0.00000, 0.00000, -0.05359, 0.99856), (-0.00006, 0.00000, 0.00000, 1.00000),
    (-0.07782, -0.33490, 0.11359, 0.93214), (0.00000, 0.00000, -0.05664, 0.99839),
    (-0.01910, -0.09875, -0.20758, 0.97303), (0.11780, 0.00000, 0.00000, 0.99304),
    (-0.01331, -0.08258, 0.15906, 0.98372), (0.00000, 0.20789, 0.00000, 0.97815),
    (0.00000, 0.19507, 0.00000, 0.98079), (0.00000, 0.20789, 0.00000, 0.97815),
    (0.00000, 0.19507, 0.00000, 0.98079), (0.11920, 0.21619, 0.00378, 0.96904),
    (0.00000, 0.00000, 0.09943, 0.99504), (0.00000, 0.00000, 0.00000, 1.00000),
    (-0.05963, 0.33295, -0.11890, 0.93352), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.09192, 0.00000, 0.00000, 0.99577),
    (0.65039, 0.00000, 0.00000, 0.75960), (-0.01874, 0.00000, 0.00000, 0.99982),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (-0.00110, -0.04431, 0.10889, 0.99307), (0.02032, 0.00000, 0.00000, 0.99979),
    (-0.03076, 0.04407, 0.00061, 0.99855), (0.00104, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, -0.00012, 1.00000), (-0.00128, 0.04388, -0.10455, 0.99355),
    (0.02032, 0.00000, 0.00000, 0.99979), (0.00000, 0.00000, 0.00000, 1.00000),
    (-0.03027, -0.04352, -0.00085, 0.99859), (0.00092, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000), (0.00000, 0.00000, 0.00000, 1.00000),
    (0.00000, 0.00000, 0.00000, 1.00000),
]
IDLE_T = [
    (0.0000, 0.0000, 0.0000), (0.0000, 0.0000, 39.3125), (0.0000, 0.6562, 4.9375),
    (0.0000, 0.2812, 4.4688), (0.0000, 0.5625, 4.3750), (0.8438, 0.2500, 6.6250),
    (6.1250, 0.9062, -1.3438), (0.0000, 0.0000, -12.1562), (0.0312, -0.6875, -11.5312),
    (-0.0938, 0.3125, -3.3125), (0.0000, 0.0000, -1.3750), (0.0000, -1.3125, -3.5625),
    (0.0000, 0.0000, -1.3125), (-0.6875, -1.7500, -1.9688), (0.0312, -0.6875, -8.3125),
    (-0.0312, -0.5625, -5.3438), (6.1250, 0.9375, -1.1250), (-0.8438, 0.2500, 6.6250),
    (-6.1250, 0.9062, -1.3438), (0.0000, 0.0000, -12.1562), (-0.0312, -0.6875, -11.5312),
    (0.0625, -1.2812, -3.5625), (0.0000, 0.0000, -1.3125), (0.0625, 0.3125, -3.3125),
    (0.0000, 0.0000, -1.3750), (0.7812, -1.6875, -2.0000), (-0.0312, -0.6875, -8.4062),
    (0.0312, -0.5625, -5.3438), (-6.1250, 0.9375, -1.1250), (0.0000, 0.7500, 7.1562),
    (0.0000, -1.0938, 3.6875), (0.0000, -1.7500, 0.5938), (0.0000, -0.6875, 5.8438),
    (0.0000, -4.3125, 3.6250), (0.0000, 3.4062, 2.7500), (0.0000, 4.0000, 0.0938),
    (0.0000, -4.0000, 2.4062), (4.9688, -0.4688, 5.9375), (0.0000, -0.4375, 5.9375),
    (-5.0000, -0.4688, 5.9375), (-4.2188, -0.5938, -2.1250), (-0.3750, 0.0000, -16.9375),
    (0.3438, 0.6250, -16.5625), (0.0000, -6.2812, -3.6250), (0.1875, 1.7188, -8.8750),
    (4.2188, -0.5938, -2.1250), (0.3750, 0.0000, -16.9375), (-0.1875, 1.7188, -8.8750),
    (-0.3438, 0.6250, -16.5625), (0.0000, -6.2812, -3.6250), (0.0000, 0.0000, 3.7500),
    (0.0000, -10.9688, 0.0000), (0.0000, 0.9375, 0.0000), (0.0000, 10.9688, 0.0000),
    (0.0000, -0.7500, 0.0000),
]



def read_ska(b):
    """THPS3 .ska: header, then quaternion keys (x y z w, time, previous
    key's offset) and translation keys (x y z, time, previous key's offset)."""
    _, _, dur, nq, nt = struct.unpack_from('<IIfII', b, 0)
    q0, t0 = 20, 20 + 24 * nq
    Q = [(v[:4], v[4], v[5]) for v in (struct.unpack_from('<5fI', b, q0 + 24 * i) for i in range(nq))]
    T = [(v[:3], v[3], v[4]) for v in (struct.unpack_from('<4fI', b, t0 + 20 * i) for i in range(nt))]
    return dur, Q, T


def tracks(dur, Q, T):
    """Per THPS3 bone: (time, value) keys. Keys 0-13 start each bone's
    track; each later key names the key it follows (byte offset)."""
    qt = [[] for _ in range(14)]; tt = [[] for _ in range(14)]
    qb = []; tb = []
    for i, (q, t, p) in enumerate(Q):
        qb.append(i if i < 14 else qb[p // 24]); qt[qb[i]].append((t, np.array(q)))
    for i, (v, t, p) in enumerate(T):
        tb.append(i if i < 14 else tb[p // 20]); tt[tb[i]].append((t, np.array(v)))
    for l in qt + tt:
        l.sort(key=lambda a: a[0])
    return qt, tt

def qslerp(a, b, f):
    d = np.dot(a, b)
    if d < 0: b = -b; d = -d
    if d > 0.9995: r = a + f * (b - a); return r / np.linalg.norm(r)
    th = np.arccos(d); return (np.sin((1 - f) * th) * a + np.sin(f * th) * b) / np.sin(th)

def sample(track, t, slerp=True):
    if t <= track[0][0]: return track[0][1]
    for (t0, a), (t1, b) in zip(track, track[1:]):
        if t0 <= t <= t1:
            f = (t - t0) / max(1e-6, t1 - t0)
            return qslerp(a, b, f) if slerp else a + f * (b - a)
    return track[-1][1]

def mat(q):
    x, y, z, w = q
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])

def quat(M):
    t = np.trace(M)
    if t > 0:
        s = np.sqrt(t + 1) * 2; w = s / 4; x = (M[2,1]-M[1,2])/s; y = (M[0,2]-M[2,0])/s; z = (M[1,0]-M[0,1])/s
    else:
        i = int(np.argmax(np.diag(M)))
        if i == 0:
            s = np.sqrt(1+M[0,0]-M[1,1]-M[2,2])*2; w=(M[2,1]-M[1,2])/s; x=s/4; y=(M[0,1]+M[1,0])/s; z=(M[0,2]+M[2,0])/s
        elif i == 1:
            s = np.sqrt(1+M[1,1]-M[0,0]-M[2,2])*2; w=(M[0,2]-M[2,0])/s; x=(M[0,1]+M[1,0])/s; y=s/4; z=(M[1,2]+M[2,1])/s
        else:
            s = np.sqrt(1+M[2,2]-M[0,0]-M[1,1])*2; w=(M[1,0]-M[0,1])/s; x=(M[0,2]+M[2,0])/s; y=(M[1,2]+M[2,1])/s; z=s/4
    q = np.array([x, y, z, w]); return q / np.linalg.norm(q)

# column matrix of a quat in both games = mat(q).T
def col(q): return mat(q).T
def from_col(M): return quat(M.T)

IDENT = np.array([0., 0, 0, 1])
GROUND = 38.58		# THPS3 pelvis height above the toes (bind pose)
# THUG bone -> THPS3 bone whose local rotation it takes
DIRECT = {6: 12, 16: 12, 7: 13, 18: 10, 28: 10, 19: 11,
          40: 2, 41: 3, 42: 4, 45: 5, 46: 6, 48: 7}
def convert(b):
    dur, Q, T = read_ska(b)
    qt, tt = tracks(dur, Q, T)
    nf = max(1, int(round(dur * 60)))
    nb = len(IDLE_Q)
    qk = [[] for _ in range(nb)]; tk = [[] for _ in range(nb)]
    for f in range(nf + 1):
        t = min(dur, f / 60.0)
        q3 = [sample(qt[b], t) for b in range(14)]
        t3 = [sample(tt[b], t, False) for b in range(14)]
        R0, R1 = col(q3[0]), col(q3[1])
        pel_q = from_col(R0 @ R1)
        pel_t = R0 @ t3[1] + t3[0] + np.array([0, 0, GROUND])
        sp = qslerp(IDENT, q3[8] / np.linalg.norm(q3[8]), 1/3.)
        hd = qslerp(IDENT, q3[9] / np.linalg.norm(q3[9]), 0.5)
        for b in range(nb):
            if b == 0: q = np.array(IDLE_Q[0])
            elif b == 1: q = pel_q
            elif b in (2, 3, 4): q = sp
            elif b in (29, 30): q = hd
            elif b in DIRECT: q = q3[DIRECT[b]] / np.linalg.norm(q3[DIRECT[b]])
            else:
                if f: continue
                q = np.array(IDLE_Q[b])
            qk[b].append((f, q))
        tk[1].append((f, pel_t))
    for b in range(nb):
        if b != 1: tk[b] = [(0, np.array(IDLE_T[b]))]
    # drop keys equal to their neighbours (static tracks -> 1 key)
    for b in range(nb):
        L = qk[b]
        if all(np.allclose(k[1], L[0][1], atol=2e-4) for k in L): qk[b] = [L[0]]
    return write(dur, qk, tk)

def write(dur, qk, tk):
    nb = len(qk)
    qout = bytearray(); tout = bytearray(); qs = []; ts = []
    for b in range(nb):
        s = len(qout)
        for f, q in qk[b]:
            sign = 0x8000 if q[3] < 0 else 0
            v = [int(round(max(-1, min(1, c)) * 16384)) & 0xFFFF for c in q[:3]]
            qout += struct.pack('<H3H', (f & 0x3FFF) | sign, *v)
        qs.append(len(qout) - s)
        s = len(tout)
        for f, t in tk[b]:
            v = [int(round(max(-1023, min(1023, c)) * 32)) & 0xFFFF for c in t]
            tout += struct.pack('<BH3H', 0, f, *v)
        ts.append(len(tout) - s)
    nq = sum(len(k) for k in qk); nt = sum(len(k) for k in tk)
    out = bytearray(struct.pack('<IIf6I', 1, 0x06800000, dur, nb, nq, nt, 0, len(qout), len(tout)))
    out += struct.pack(f'<{nb}H', *qs) + struct.pack(f'<{nb}H', *ts)
    out += bytes(-len(out) % 4) + qout + tout
    out += bytes(-len(out) % 4)
    return bytes(out)


PREFIX = 'pedestrian_a_'


def convert_all(th3_data, thug_data):
    """All of THPS3's ped animations -> <thug Data>/anims/th3ped; returns their names."""
    src = os.path.join(th3_data, 'Anims', 'pedestrian_a')
    dst = os.path.join(thug_data, 'anims', 'th3ped')
    os.makedirs(dst, exist_ok=True)
    names = []
    for f in sorted(os.listdir(src)):
        if not (f.lower().startswith(PREFIX) and f.lower().endswith('.ska')):
            continue
        n = f[len(PREFIX):-4]
        out = os.path.join(dst, n.lower() + '.ska.xbx')
        if not os.path.exists(out):
            open(out, 'wb').write(convert(open(os.path.join(src, f), 'rb').read()))
        names.append(n)
    return names


if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    print(len(convert_all(sys.argv[1], sys.argv[2])), 'animations')
