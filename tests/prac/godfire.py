#!/usr/bin/env python3
"""godfire.py [rounds]: placed fight-1 bots and a target they can see that can't be hurt (god mode - a
person using practice's god tool, or the drill sims' target). Each round: fresh bots (new profiles),
each CT held with fight 0, then placed again with fight 1 (a drill reload), the target 220 u in front.
Prints how many holders fired. The server runs any map with open ground at the CT spawns (srv.sh)."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.expanduser("~/prac"))
from rc import Rcon

R = Rcon()
a = lambda c: R.ans("ls_prac " + c)
rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 3
for k, v in [("bot_ls_practice", 1), ("mp_round_infinite", 1), ("mp_freezetime", 0), ("bot_join_after_player", 0), ("bot_quota", 0),
             ("mp_autoteambalance", 0), ("mp_limitteams", 0)]:
    R.set(k, v)
fired = tried = moved = 0
silent_rounds = 0
for r in range(rounds):
    R.cmd("bot_kick")
    time.sleep(1)
    for w in ("ct", "t", "ct", "t", "ct", "ct"):
        R.cmd("bot_add_" + w)
        time.sleep(0.6)
    time.sleep(1)
    R.set("sv_restartround", 1)
    time.sleep(3)
    b = [x.split(":") for x in a("test bots").split()[1:]]
    ct = [int(x[0]) for x in b if x[1] == "ct"]
    tt = [int(x[0]) for x in b if x[1] == "t"]
    if len(ct) < 2 or len(tt) < 2:
        print("round", r, "bots?", b)
        continue
    tgt, spare = tt
    for i in ct + tt:
        a("test god %d 1" % i)
    sw = a("test where %d" % spare).split()
    a("place %d %s %s %s 0 0 stand hold 0" % (spare, sw[1], sw[2], sw[3]))	# (the other T: held where it spawned)
    got = 0
    home = {}
    for c in ct:	# (every CT held where it spawned, fight off, till its turn: a free bot would fight on its own)
        home[c] = a("test where %d" % c).split()
        a("place %d %s %s %s 0 0 stand hold 0" % (c, home[c][1], home[c][2], home[c][3]))
    for c in ct:
        w = home[c]
        o = a("test open %s %s %s 220" % tuple(w[1:4])).split() if len(w) > 4 else []
        if len(o) != 5:
            continue
        yaw = float(o[4])
        a("place %d %s %s %s %.0f 0 stand hold 0" % (c, w[1], w[2], w[3], yaw))	# fight off
        a("place %d %s %s %s %.0f 0 stand hold 0" % (tgt, o[1], o[2], o[3], (yaw + 180) % 360))
        time.sleep(1.5)
        a("place %d %s %s %s %.0f 0 stand hold 1 0 48" % (c, w[1], w[2], w[3], yaw))	# the reload: fight on
        time.sleep(4)
        st = a("test stats")
        shots, drift = 0, 99.0
        for part in st.split()[1:]:
            f = part.split(":")
            if int(f[0]) == c:
                shots = int([x for x in f if x.startswith("shots=")][0][6:])
                drift = float([x for x in f if x.startswith("drift=")][0][6:])
        tried += 1
        got += shots > 0
        moved += drift >= 4.0
        print("round %d holder %d shots %d drift %.1f %s" % (r, c, shots, drift, a("test fight %d" % c) if shots == 0 else ""), flush=True)
        a("place %d %s %s %s 0 0 stand hold 0" % (c, w[1], w[2], w[3]))
    fired += got
    silent_rounds += got == 0
print("TOTAL holders fired %d/%d, rounds with no shot at all %d/%d, holders off their spot %d" % (fired, tried, silent_rounds, rounds, moved))
