# Headless level test rig

Runs the Linux 32-bit build under Xvfb, loads one level as the Pro Skater 3
career, walks the skater to every SkaterProximity object and reports
PASS / CRASH / HANG / NOLOAD. A level must PASS here before it goes to the PC.

## Set up a fresh cloud machine (no PC access needed)

`desktop/tools/rig/setup.sh` does everything from `/mnt/project-files/rig-data/`:
installs the i386 packages, unpacks thug-data.tgz (staged game files + THPS3 data),
levels.tgz (the nine installed rt_ THPS3 level folders), converter-aux.tgz (THUG
scripts from qb.prx, THPS3_DATA mirror, sound stubs) and thaw-zones.tgz (the nine
ReTHAWed zone paks + newPeds) into /tmp/claude-0/src, makes the run dir and builds.
Converter env after setup: THUG_SCRIPTS=/tmp/claude-0/thugscripts,
THPS3_DATA=/tmp/claude-0/th3data, THUG_SOUNDS=/tmp/claude-0/fakesounds, zone paks in
/tmp/claude-0/src/THAW-Portable--Game/data/mod/Zones/z_<zone>/.

## Manual setup (how the share was made)

1. Packages (i386 multiarch):
   `dpkg --add-architecture i386 && apt-get update && apt-get install -y gcc-multilib g++-multilib libsdl2-dev:i386 libgl1:i386 libgl-dev:i386 xvfb imagemagick gdb ninja-build cmake`
   If `/usr/lib/i386-linux-gnu/libSDL2.so` is missing: `ln -s libSDL2-2.0.so /usr/lib/i386-linux-gnu/libSDL2.so`.
2. Build: `sh desktop/tools/build_linux32.sh /tmp/claude-0/bl32` (copies Code/ into the build tree each time).
3. Game data (never committed). Stage from the PC's game folder
   `C:\Games\Tony Hawk's Underground Remastered\data` with device_stage_files, into
   `/mnt/user-data/uploads/Tony Hawk's Underground Remastered/data/`:
   - `scripts\qdir.txt` (marker file, required)
   - `images\loadscrn.img.xbx`, `images\loadscrn_generic.img.xbx`
   - `pre\*.prx` the game boots with: anims, Bits, casfiles, chapters, fonts, Levelselect,
     mainmenu*, netanims, panelsprites, parked_sounds, PermTex, qb, skater_sounds,
     skaterparts, skeletons, Themes, unloadableanims, skateshop*, NJ* 
   - THPS3 peds: `anims\th3ped\*.ska.xbx` (176) and `models\th3peds\<m>\<m>.{cas,skin,tex}.xbx`
   - THPS3 data for the importer: `thps3\data\{Levels,Scripts,Sounds}`
   - the level folders `levels\rt_<zone>\` (or convert them locally with thaw_level_to_thug.py)
4. Run dir: `/tmp/claude-0/run/data/<folder>` symlinks to the staged folders; converted
   levels go in `/tmp/claude-0/run/data/levels/`. First run writes `run/thug_desktop.ini`;
   set `full_log=1` in it.

## Run

`desktop/tools/rig/runlvl.sh rt_found 90` (`GDB=1` runs it under gdb and prints a backtrace on a crash) (seconds in the level after load).
Env: `TEST=1` runs `desktop_th3_selftest` (Foundry goal checks), `WALK=0` turns the
walk off, `PS3=0` loads as free skate, `SHOTS="10 30"` screenshots (often black
under llvmpipe), `DELAY` seconds before the level is requested (default 40; the
main menu must be up first). Results in `run/out/<level>/`: stdout.txt (full log),
bt.txt (gdb backtrace on a hang).

Check in the log: `[PS3] <Level> loaded`, `run started`, `goal N won`, no
`[CRASH]`. Symbolize Windows crash addresses with
`i686-w64-mingw32-addr2line -e /tmp/claude-0/bw32c/cmake/thug.exe 0x<0x400000+off-1>`.
