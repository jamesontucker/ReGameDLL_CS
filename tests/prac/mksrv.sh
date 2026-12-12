#!/bin/bash
# Bench: my own server at ~/prac/srv, hardlinked from ~/plan120/srv for the big read-only content
# (maps .bsp/.wad, models, sounds, sprites, engine libs); every small file copied so nothing the server
# writes touches the other server's files. No AMXX (no addons): the brain is driven over rcon.
set -e
SRC=${SRC:-$HOME/plan120/srv}; D=$HOME/prac/srv
[ -e $D ] && { echo "exists: $D"; exit 1; }
cp -al $SRC $D
rm -rf $D/cstrike/addons $D/cstrike/logs $D/lstrace.csv $D/sim.log
mkdir -p $D/cstrike/logs
# break the links of everything that isn't bulky read-only content
find $D -type f ! -name "*.bsp" ! -name "*.wad" ! -name "*.mdl" ! -name "*.spr" ! -name "*.wav" ! -name "*.so" ! -name "*.mp3" -links +1 -print0 |
  while IFS= read -r -d '' f; do cp -p "$f" "$f.t$$" && mv -f "$f.t$$" "$f"; done
# the game DLL: a copy we own; liblist straight at it (no metamod)
rm -f $D/cstrike/dlls/cs.so; cp $SRC/cstrike/dlls/cs.so $D/cstrike/dlls/cs.so
sed -i 's#^gamedll_linux .*#gamedll_linux "dlls/cs.so"#' $D/cstrike/liblist.gam
# engine libs stay hardlinked (never written); hlds_linux too
echo ok; du -sh $D
