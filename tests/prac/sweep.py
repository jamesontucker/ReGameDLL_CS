"""sweep.py <map> [spots.json]: every drill spot on the map (spots.py), held and in its stance - placed, then
again after a respawn. 4 CT + 4 T bots, a batch at a time. The server runs that map (srv.sh).
Prints the spots 16 u or more off, not alive, or out of their stance (a spot a little inside a wall is
put on the nearest free place beside it: 4-12 u seen on the era drills)."""
import sys, os, time, math, json
sys.path.insert(0, os.path.expanduser("~/prac"))
from rc import Rcon
R = Rcon()
a = lambda c: R.ans("ls_prac " + c)
spots = json.load(open(sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/prac/spots.json")))[sys.argv[1]]
for k, v in [("bot_ls_practice", 1), ("mp_round_infinite", 1), ("mp_freezetime", 0), ("bot_join_after_player", 0), ("bot_quota", 0),
             ("mp_autoteambalance", 0), ("mp_limitteams", 0)]:
    R.set(k, v)
R.cmd("bot_kick")
for w in ("ct", "t", "ct", "t", "ct", "t", "ct", "t"):
    R.cmd("bot_add_" + w); time.sleep(0.6)
time.sleep(1.5)
R.set("sv_restartround", 1); time.sleep(3)
ids = [int(b.split(":")[0]) for b in a("test bots").split()[1:]]
items = sorted(spots.items())
bad, n = [], 0
for i0 in range(0, len(items), len(ids)):
    batch = list(zip(items[i0:i0 + len(ids)], ids))
    for rnd in (0, 1):
        if rnd:
            R.set("sv_restartround", 1); time.sleep(3)
        for i in ids: a("test god %d 1" % i)
        if rnd == 0:
            for (name, (x, y, z, yaw, st)), i in batch:
                a("place %d %.1f %.1f %.1f %.1f 0 %s hold 0" % (i, x, y, z, yaw, st))
        time.sleep(2.5)
        for k in range(4):
            for (name, (x, y, z, yaw, st)), i in batch:
                w = a("test where %d" % i).split()
                ok = len(w) >= 8 and w[5] == "1" and math.hypot(float(w[1]) - x, float(w[2]) - y) < 16.0 and (("duck=1" in w[6]) == (st == "duck"))
                n += 1
                if not ok:
                    bad.append("%s %s: %s want %s" % (name, "respawned" if rnd else "placed", " ".join(w[1:7]), st))
            time.sleep(0.4)
    a("free all")
print(sys.argv[1], "spots", len(items), "samples", n, "bad", len(bad))
shown = set()
for b in bad:
    key = b.split(":")[0]
    if key not in shown:
        shown.add(key)
        print("  ", b)
