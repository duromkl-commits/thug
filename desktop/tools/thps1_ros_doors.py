#!/usr/bin/env python3
"""THPS1 Roswell (rt_ros): make the three sliding double doors open.

THPS1 opens each door pair when the skater gets near it and shuts it once he
leaves (PS1 skros_t.trg: per door a box trigger with enter/exit command points
that set both leaves open/closed). ReTHAWed's zone has that as scripts
(rt_ros_scripts.qb: proximity on a trigger object per door, Obj_MoveToPos on
the two leaves), but the converter leaves it dead:

  * the three trigger objects (GameObjects with no model, names 0x40ba99a7,
    0x85eaa204, 0x2569e60f) were made inert (Class th4_unused) like every
    THAW GameObject, so their TriggerScripts never ran;
  * the scripts use THAW names THUG lacks: AnyObjectInRadius and
    ObjectOutOfRadius exceptions (-> SkaterInRadius / SkaterOutOfRadius, what
    THUG's SkaterProximityComponent flags) and GetSingleTag (-> GetTags, which
    puts every tag in the params: a superset).

ReTHAWed's net-game extras (60 s auto-close, the crush kill with its
"Safety first!" texts) are not THPS1's and only run InNetGame; left as is.

Usage: thps1_ros_doors.py <levels/rt_ros folder>   (patches rt_ros.qb and
rt_ros_scripts.qb in place; running it twice changes nothing)
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from thps4_to_thug import skip

C_NAME, C_CLASS, C_CREATED = 0xa1dc81f9, 0x12b4e660, 0x7c2552b9
INERT, GAMEOBJ = 0xf598bc54, 0xef59c100
TRIGGERS = (0x40ba99a7, 0x85eaa204, 0x2569e60f)
SWAPS = {0xf5b2a042: 0xdb7413fb,	# AnyObjectInRadius -> SkaterInRadius
         0x91bcad1d: 0xa41f5336,	# ObjectOutOfRadius -> SkaterOutOfRadius
         0x62c11cb9: 0x3611c136}	# GetSingleTag -> GetTags

name_tok = lambda c: b'\x16' + struct.pack('<I', c)


def node_bounds(d, na, i):
    """(start, end) of the NodeArray struct holding offset i, by tokens
    (a raw 0x03/0x04 byte search hits vector and integer data)."""
    j, depth, start = na + 6, 0, None
    while j < len(d) and d[j]:
        t = d[j]
        if t == 3:
            depth += 1
            if depth == 1: start = j
        elif t == 4:
            if depth == 1 and start <= i < j: return start, j
            depth -= 1
        elif t == 6 and depth == 0:
            break
        j = skip(d, j, 4)
    raise ValueError('offset %d is in no node' % i)


def fix_nodes(d):
    d = bytearray(d)
    na = d.find(name_tok(0xc472ecc5) + b'\x07')	# NodeArray =
    assert na >= 0, 'no NodeArray'
    done = 0
    for t in TRIGGERS:
        i = d.find(name_tok(C_NAME) + b'\x07' + name_tok(t), na)
        assert i >= 0, 'trigger %08x not found' % t
        s, e = node_bounds(d, na, i)
        node = bytes(d[s:e])
        cls = name_tok(C_CLASS) + b'\x07' + name_tok(INERT)
        if cls in node:
            node = node.replace(cls, name_tok(C_CLASS) + b'\x07' + name_tok(GAMEOBJ))
        if name_tok(C_CREATED) not in node:
            node += name_tok(C_CREATED)
        if node != bytes(d[s:e]):
            d[s:e] = node
            done += 1
    return bytes(d), done


# db3a0720 (door open on proximity) starts with
#   if NOT <colObj> : IsSkater  return  endif
# THAW's object-in-radius exception passes the object; THUG's SkaterInRadius
# passes nothing, so the check returned every time. It becomes blank lines.
SKATER_CHECK = bytes.fromhex('25 39 2d 16 ae 90 9c f7 42 16 33 bc 15 70 01 29 01 28')


# THAW's SpawnScript scr = <name>: THUG's takes the script as the unnamed
# checksum, so the door scripts never started. scr = is dropped.
SPAWN_SCR = name_tok(0x9eb6e336) + name_tok(0xa6d2d890) + b'\x07'


def fix_scripts(d):
    n = d.count(SKATER_CHECK)
    d = d.replace(SKATER_CHECK, b'\x01' * len(SKATER_CHECK))
    n += d.count(SPAWN_SCR)
    d = d.replace(SPAWN_SCR, name_tok(0x9eb6e336))
    for a, b in SWAPS.items():
        n += d.count(name_tok(a))
        d = d.replace(name_tok(a), name_tok(b))
    return d, n


def main(folder):
    p = os.path.join(folder, 'rt_ros.qb')
    d, n1 = fix_nodes(open(p, 'rb').read())
    open(p, 'wb').write(d)
    p = os.path.join(folder, 'rt_ros_scripts.qb')
    d, n2 = fix_scripts(open(p, 'rb').read())
    open(p, 'wb').write(d)
    print('rt_ros doors: %d trigger nodes made live, %d script names swapped' % (n1, n2))


if __name__ == '__main__':
    main(sys.argv[1])
