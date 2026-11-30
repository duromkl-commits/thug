#!/usr/bin/env python3
"""Marcus's THUGSTUFF\\Skaters folder (2026-11-30) -> THUG skaters under
models/thugstuff/.

    thugstuff_skaters.py <skaters dir> <thug data dir> <out data dir> [gta ref .dae list]

Converters per source: T-pose OBJ rips (Family Guy PSP, CommanderVideo) go
through tpose_to_thug; A-pose OBJs (50 Cent) borrow the GTA SA rig via
gtaobj_to_thug (needs the GTA reference .dae list); rigged DAEs (3DS Mario
Party Star Rush, Phineas and Ferb, Toy Story 3) through rigdae_to_thug.

Left out on purpose: Fairy Tail set (Marcus: drop them), Cameraman (legs
modelled bent), Greased Up Deaf Guy (A-pose; arms split on every GTA rig),
Lois (Prison) (one Lois only), Bullseye (horse).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

SUB = 'thugstuff'

# key, display name, female, scale, kind, path (relative to the Skaters dir), extra
CAST = [
    # Family Guy (PSP), T-pose OBJ
    ('ts_adam_west', 'Adam West', 0, 1.0, 'tpose', 'Adam West/adam west/adam west.obj', ''),
    ('ts_auctioneer', 'Auctioneer', 0, 1.0, 'tpose', 'Auctioneer/auctioneer/auctioneer.obj', ''),
    ('ts_bertram', 'Bertram', 0, 0.5, 'tpose', 'Bertram/bertram/bertram.obj', ''),
    ('ts_carter', 'Carter Pewterschmidt', 0, 1.0, 'tpose', 'Carter Pewterschmidt/carter/carter.obj', ''),
    ('ts_cindi', 'Cindi', 1, 0.95, 'tpose', 'Cheerleaders/cindi/cindi.obj', ''),
    ('ts_diane', 'Diane Simmons', 1, 1.0, 'tpose', 'Diane Simmons/diane simmons/diane simmons.obj', ''),
    ('ts_evil_monkey', 'Evil Monkey', 0, 0.6, 'tpose', 'Evil Monkey/evil monkey/evil monkey.obj', ''),
    ('ts_jim_kaplan', 'Jim Kaplan', 0, 1.0, 'tpose', 'Jim Kaplan/jim kaplan/jim kaplan.obj', ''),
    ('ts_johnny', 'Johnny', 0, 1.0, 'tpose', 'Johnny/johnny/johnny.obj', ''),
    ('ts_lois', 'Lois Griffin', 1, 1.0, 'tpose', 'Lois (Taejitsu)/lois taejitsu/lois taejitsu.obj', ''),
    ('ts_gandhi', 'Mahatma Gandhi', 0, 1.0, 'tpose', 'Mahatma Gandhi/gandi/gandi.obj', ''),
    ('ts_chicken', 'Man in Chicken Costume', 0, 1.0, 'tpose', 'Man in Chicken Costume/man in chicken costume/man in chicken costume.obj', ''),
    ('ts_midget', 'Midget', 0, 0.7, 'tpose', 'Midget/midget/midget.obj', ''),
    ('ts_lockhart', 'Mrs. Lockhart', 1, 1.0, 'tpose', 'Mrs. Lockhart/mrs lockhart/mrs lockhart.obj', ''),
    ('ts_opie', 'Opie', 0, 1.0, 'tpose', 'Opie/opie/opie.obj', ''),
    ('ts_man_in_white', 'The Man in White', 0, 1.0, 'tpose', 'The Man in White/man in white/man in white.obj', ''),
    ('ts_tom_tucker', 'Tom Tucker', 0, 1.0, 'tpose', 'Tom Tucker/tom tucker/tom tucker.obj', ''),
    ('ts_tricia', 'Tricia Takanawa', 1, 1.0, 'tpose', 'Tricia Takanawa/tricia takanawa/tricia takanawa.obj', ''),
    # others, OBJ
    ('ts_commandervideo', 'CommanderVideo', 0, 1.0, 'tpose', 'CommanderVideo (Classic)/classic commander video - Copy/commander video.obj', ''),
    ('ts_50_cent', '50 Cent', 0, 1.0, 'apose', '50 Cent/50 Cent/50Cent.obj', ''),
    # Mario Party Star Rush (3DS), rigged DAE
    ('ts_mario', 'Mario', 0, 0.7, 'rig', 'Mario/pc01_m4.dae', ''),
    ('ts_luigi', 'Luigi', 0, 0.75, 'rig', 'Luigi/pc02_m4.dae', ''),
    ('ts_peach', 'Princess Peach', 1, 0.8, 'rig', 'Peach/pc03_m4.dae', ''),
    ('ts_daisy', 'Princess Daisy', 1, 0.8, 'rig', 'Daisy/pc04_m4.dae', ''),
    ('ts_wario', 'Wario', 0, 0.7, 'rig', 'Wario/Wario/pc05_m4.dae', ''),
    ('ts_waluigi', 'Waluigi', 0, 0.9, 'rig', 'Waluigi/Waluigi/pc06_m4.dae', ''),
    ('ts_yoshi', 'Yoshi', 0, 0.75, 'rig', 'Yoshi/pc07_m4.dae', ''),
    ('ts_toadette', 'Toadette', 1, 0.55, 'rig', 'Toadette/Toadette/pc08_m4.dae', ''),
    ('ts_toad', 'Toad', 0, 0.55, 'rig', 'Toad/Toad/pc09_m4.dae', ''),
    ('ts_diddy_kong', 'Diddy Kong', 0, 0.6, 'rig', 'Diddy Kong/Diddy Kong/pc10_m4.dae', ''),
    ('ts_rosalina', 'Rosalina', 1, 0.9, 'rig', 'Rosalina/Rosalina/pc11_m4.dae', ''),
    ('ts_donkey_kong', 'Donkey Kong', 0, 1.0, 'rig', 'Donkey Kong/Donkey Kong/pc12_m4.dae', ''),
    # Phineas and Ferb
    ('ts_phineas', 'Phineas Flynn', 0, 0.7, 'rig', 'Phineas/Phineas.dae', ''),
    ('ts_ferb', 'Ferb Fletcher', 0, 0.75, 'rig', 'Ferb/Ferb.dae', ''),
    ('ts_doofenshmirtz', 'Dr. Doofenshmirtz', 0, 1.0, 'rig', 'Dr. Doofenshmirtz/Doof.dae', ''),
    ('ts_agent_p', 'Agent P', 0, 0.6, 'rig', 'Agent P/Agent_P.dae', ''),
    # Toy Story 3 (the game); Woody's bandit mask + bandana add-on meshes dropped
    ('ts_woody', 'Woody', 0, 1.0, 'rig', 'Woody/Woody.dae', '096f318,09d29c0'),
    ('ts_early_woody', 'Early Woody', 0, 1.0, 'rig', 'Early Woody & Bullseye/Early Woody & Bullseye.dae', ''),
    ('ts_dolly', 'Dolly', 1, 0.8, 'rig', 'Dolly/Dolly.dae', ''),
]


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    src, data, out = sys.argv[1:4]
    refs = None
    only = set(os.environ.get('ONLY', '').split(',')) - {''}
    for key, disp, fem, sc, kind, rel, extra in CAST:
        if only and key not in only:
            continue
        fn = os.path.join(src, rel)
        try:
            if kind == 'tpose':
                import tpose_to_thug as TP
                TP.convert(data, out, key, fn, flip=extra == 'flip', sub=SUB)
            elif kind == 'apose':
                import gtaobj_to_thug as O
                if refs is None:
                    refs = [O.ref_entry(l.strip()) for l in open(sys.argv[4]) if l.strip()]
                O.convert(data, out, key, fn, refs, sub=SUB)
            else:
                import rigdae_to_thug as RD
                from gtadae_to_thug import build
                B, pos, N, uvs, tris, VW, td, mir = RD.load(fn, [d for d in extra.split(',') if d])
                build(data, out, key, B, pos, N, uvs, tris, VW, td, SUB)
            print('%s: ok' % key, flush=True)
        except Exception as e:
            print('%s: FAILED %s' % (key, e), flush=True)


if __name__ == '__main__':
    main()
