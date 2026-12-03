#!/usr/bin/env python3
"""ReTHAWed (THAW PC) skater mods Marcus gathered 2026-11-14 (F:\\Downloads\\ReThawed
Skaters for Conversion): Grind Session, Mat Hoffman's Pro BMX, Whirl Tour, Jet Set
Radio, The Warriors and single mods. Boards and other parts skipped.

    rethawed_mods.py <thug data dir> <out data dir> <unzipped mods dir>

converts each into models/rethawed/mods/<key>/. Voices: voice_banks.py RTMODS."""
import os
import sys

# (skin path under the mods dir without .skin.wpc, key, name, female, scale, voicepack id)
L = [
    ('Andy MacDonald (MTV Skateboarding)/Skaters/9999x_MTVAndyMacDonald/MTVAndyMacDonald', 'rt_andy_macdonald', 'Andy MacDonald', 0, None, ''),
    ('Big Smoke/Big Smoke/sk_bigsmoke', 'rt_big_smoke', 'Big Smoke', 0, None, ''),
    ('Carl Johnson/Carl Johnson/CarlJohnson', 'rt_carl_johnson', 'Carl Johnson', 0, None, ''),
    ('Crash Bandicoot (Updated)/Crash Bandicoot/Crash/Crash', 'rt_crash', 'Crash', 0, 0.75, ''),
    ('Dagoth Ur/dagoth ur/skater_burnquist_thaw', 'rt_dagoth_ur', 'Dagoth Ur', 0, None, ''),
    ('Disneys Extremely Goofy Skateboarding - Goofy  Max/Skaters/DEGS/Goofy/degs_goofy', 'rt_goofy', 'Goofy', 0, None, 'degs_goofy'),
    ('Disneys Extremely Goofy Skateboarding - Goofy  Max/Skaters/DEGS/Max/degs_max', 'rt_max', 'Max', 0, None, 'degs_max'),
    ('Gordon Freeman (Half-Life 1) Custom Skater/Gordon Freeman/sk_gordon', 'rt_gordon_freeman', 'Gordon Freeman', 0, None, ''),
    ('Gordon Freeman (Half-Life 1) Custom Skater/Gordon Freeman/Gordon Freeman Helmet/sk_gordon', 'rt_gordon_freeman_2', 'Gordon Freeman', 0, None, ''),
    ('Gordon Freeman (Half-Life 1) Custom Skater/Gordon Freeman/Gordon Freeman Multiplayer/sk_gordon', 'rt_gordon_freeman_3', 'Gordon Freeman', 0, None, ''),
    ('Gordon Freeman (Half-Life 1) Custom Skater/Gordon Freeman/Gordon Freeman Opposing Force/sk_gordon', 'rt_gordon_freeman_4', 'Gordon Freeman', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Cara-Beth Burnside/CaraBethBurnside_GrindSession', 'rt_cara_beth_burnside', 'Cara-Beth Burnside', 1, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Daewon Song/DaewonSong_GrindSession', 'rt_daewon_song', 'Daewon Song', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Dave Carnie/DaveCarnie_GrindSession', 'rt_dave_carnie', 'Dave Carnie', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Demon/Demon_GrindSession', 'rt_demon', 'Demon', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Ed Templeton/EdTempleton_GrindSession', 'rt_ed_templeton', 'Ed Templeton', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Golgotha/Golgotha_GrindSession', 'rt_golgotha', 'Golgotha', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Hang Man/HangMan_GrindSession', 'rt_hang_man', 'Hang Man', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/John Cardiel/JohnCardiel_GrindSession', 'rt_john_cardiel', 'John Cardiel', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Master Ao/MasterAo_GrindSession', 'rt_master_ao', 'Master Ao', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Pigpen/Pigpen_GrindSession', 'rt_pigpen', 'Pigpen', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Rex/Rex_GrindSession', 'rt_rex', 'Rex', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Skator/Skator_GrindSession', 'rt_skator', 'Skator', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Stanley/Stanley_GrindSession', 'rt_stanley', 'Stanley', 0, None, ''),
    ('Grind Session Characters/Grind Session Characters/Skaters/Grind Session Characters/Willy Santos/WillySantos_GrindSession', 'rt_willy_santos', 'Willy Santos', 0, None, ''),
    ('J.C. Denton/JC Denton/denton', 'rt_j_c_denton', 'J.C. Denton', 0, None, ''),
    ('Jill Valentine (PS1)/Jill Valentine (PS1)/JillSandwich_fixes', 'rt_jill_valentine', 'Jill Valentine', 1, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Cory Nastazio/CoryNastazio_MHPB1", 'rt_cory_nastazio', 'Cory Nastazio', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Dennis McCoy/DennisMcCoy_MHPB1", 'rt_dennis_mccoy', 'Dennis McCoy', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Granny/Granny_MHPB1", 'rt_granny', 'Granny', 1, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Joe Kowalski/JoeKowalski_MHPB1", 'rt_joe_kowalski', 'Joe Kowalski', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Kevin Robinson/KevinRobinson_MHPB1", 'rt_kevin_robinson', 'Kevin Robinson', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Mat Hoffman/MatHoffman_MHPB1", 'rt_mat_hoffman', 'Mat Hoffman', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Mike Escamilla/MikeEscamilla_MHPB1", 'rt_mike_escamilla', 'Mike Escamilla', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Rick Thorne/RickThorne_MHPB1", 'rt_rick_thorne', 'Rick Thorne', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Simon Tabron/SimonTabron_MHPB1", 'rt_simon_tabron', 'Simon Tabron', 0, None, ''),
    ("Mat Hoffmans Pro BMX 1 Characters/Mat Hoffman's Pro BMX Characters/Skaters/MHPB1 Characters/Tony Hawk/TonyHawk_MHPB1", 'rt_tony_hawk', 'Tony Hawk', 0, None, ''),
    ('Max Payne/THARK - Max Payne/Thark_Z_Payne', 'rt_max_payne', 'Max Payne', 0, None, ''),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/sk_ae1', 'rt_pipo_monkey', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE2/sk_ae2', 'rt_pipo_monkey_2', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE3/sk_ae3', 'rt_pipo_monkey_3', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE4/sk_ae4', 'rt_pipo_monkey_4', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE5/sk_ae5', 'rt_pipo_monkey_5', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE6/sk_ae6', 'rt_pipo_monkey_6', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Pipo Monkeys (Ape Escape) COMPILATION/Skaters/AE/AE7/sk_ae7', 'rt_pipo_monkey_7', 'Pipo Monkey', 0, 0.5, 'ape_escape_monkey'),
    ('Rat Fink (Half-Life Deathmatch)/Rat Fink Half Life/rfinkhalflife', 'rt_rat_fink', 'Rat Fink', 0, None, ''),
    ('Rat Fink (Half-Life Deathmatch)/Rat Fink Half Life/Rat Fink Green/rfinkhalflifegreen', 'rt_rat_fink_2', 'Rat Fink', 0, None, ''),
    ('Ryder (GTA San Andreas)/Ryder/sk_lancewilson', 'rt_ryder', 'Ryder', 0, None, ''),
    ('Sweet/Skaters/Sweet/Sweet', 'rt_sweet', 'Sweet', 0, None, 'sweet'),
    ('The Warriors/UserMods/Skaters/cleon', 'rt_cleon', 'Cleon', 0, None, ''),
    ('The Warriors/UserMods/Skaters/ajax/ajax', 'rt_ajax', 'Ajax', 0, None, ''),
    ('The Warriors/UserMods/Skaters/cochise/cochise', 'rt_cochise', 'Cochise', 0, None, ''),
    ('The Warriors/UserMods/Skaters/cowboy/cowboy', 'rt_cowboy', 'Cowboy', 0, None, ''),
    ('The Warriors/UserMods/Skaters/fox/fox', 'rt_fox', 'Fox', 0, None, ''),
    ('The Warriors/UserMods/Skaters/rembrandt/rembrandt', 'rt_rembrandt', 'Rembrandt', 0, None, ''),
    ('The Warriors/UserMods/Skaters/snow/snow', 'rt_snow', 'Snow', 0, None, ''),
    ('The Warriors/UserMods/Skaters/swan/swan', 'rt_swan', 'Swan', 0, None, ''),
    ('The Warriors/UserMods/Skaters/vermin/vermin', 'rt_vermin', 'Vermin', 0, None, ''),
    ('Tiny Hawk (Tony Hawks Project 8)/Tiny Hawk/TinyHawk', 'rt_tiny_hawk', 'Tiny Hawk', 0, 0.6, 'tiny_hawk'),
    ('Tommy Vercetti/Tommy Vercetti/tommyvercetti', 'rt_tommy_vercetti', 'Tommy Vercetti', 0, None, ''),
    ('Too Much Coffee Man (Half-Life Deathmatch)/Too Much Coffee Man Half Life/tmcmhalflife', 'rt_too_much_coffee_man', 'Too Much Coffee Man', 0, None, ''),
]

# Arms stretched past the elbow (and thickened), thaw_to_thug.longer_arms:
# The Warriors' arms came out short and thin (Marcus 2026-11-26)
ARMS = {'rt_fox': 1.2, 'rt_snow': 1.2, 'rt_swan': 1.2, 'rt_vermin': 1.2}

if __name__ == '__main__':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import thaw_to_thug
    data, out, mods = sys.argv[1:4]
    only = set(sys.argv[4:])	# optional: just these keys
    for path, key, *_ in L:
        if only and key not in only:
            continue
        nv, nt, a, b = thaw_to_thug.convert(data, out, os.path.join(mods, path), 'rethawed/mods', key, arms=ARMS.get(key))
        print('%-26s %5d v %5d t  h %.1f' % (key, nv, nt, b[1] - a[1]))
