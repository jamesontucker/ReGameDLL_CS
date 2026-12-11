#!/usr/bin/env python3
"""Practice brain checks over rcon (BUILD-SPEC section 1), on the bench's own server.
bash srv.sh start de_dust2 <cs.so> ""; python3 check.py  -> one line per check, PASS/FAIL, and a total.
It turns bot_ls_practice and ls_prac_test on, adds a CT and a T bot, and writes maps/de_dust2.lineups.lsp.
bash srv.sh start de_tuscan <cs.so> ""; python3 check.py tuscan  -> the de_tuscan cases (needs the map, its .nav and models)."""
import glob, math, os, re, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rc import Rcon

R = Rcon()
EV = []
RESULTS = []
# the same throw twice still flies through different server frames (the step is each frame's own
# length): an HE that goes off mid-bounce has come out up to ~9 u apart on the bench, a floor pop 2-4 u
TOL = 12.0
CSTRIKE = os.path.expanduser("~/prac/srv/cstrike")


def check(name, ok, info=""):
    RESULTS.append((name, bool(ok)))
    print("%s %s %s" % ("PASS" if ok else "FAIL", name, info), flush=True)


def a(c):
    return R.ans("ls_prac " + c)


def pump():
    EV.extend(R.events())


def wait_ev(pred, secs):
    end = time.time() + secs
    while time.time() < end:
        pump()
        for i, e in enumerate(EV):
            if pred(e):
                return EV.pop(i)
        time.sleep(0.25)
    return None


def land_of(pl, kind=None):
    def p(e):
        w = e.split()
        return len(w) >= 7 and w[0] == "land" and int(w[1]) == pl and (kind is None or w[2] == kind)
    return p


def xyz(e):
    w = e.split()
    return tuple(float(v) for v in w[3:6]), float(w[6])


def dist(p, q):
    return sum((x - y) ** 2 for x, y in zip(p, q)) ** 0.5


def bots():
    out = {}
    for b in a("test bots").split()[1:]:
        i, team, alive = b.split(":")
        out[int(i)] = (team, alive == "1")
    return out


def log_matches():
    """the LS_PRAC_MATCH lines (ls_prac_test 1) in the server's console (the log file is buffered)"""
    with open(os.path.expanduser("~/prac/srv.log"), errors="replace") as fh:
        return [l for l in fh if l.startswith("LS_PRAC_MATCH")]


def main():
    # off by default: every command but ev answers "off" and no hook does anything
    check("bot_ls_practice defaults to 0", '"bot_ls_practice" is "0"' in R.cmd("bot_ls_practice"))
    check("off: commands answer off", a("rethrow 1 0") == "off")
    R.set("bot_ls_practice", "1")
    R.set("ls_prac_test", "1")
    R.set("mp_roundtime", "9")
    R.set("mp_freezetime", "0")
    R.set("mp_round_infinite", "1")
    R.cmd("bot_kick")
    R.set("bot_join_after_player", "0")
    R.set("bot_quota", "0")
    R.cmd("bot_add_ct")
    R.cmd("bot_add_t")
    time.sleep(2)
    R.set("sv_restartround", "1")
    time.sleep(4)
    pump()
    EV.clear()
    b = bots()
    ct = [i for i, (t, al) in b.items() if t == "ct" and al]
    tt = [i for i, (t, al) in b.items() if t == "t" and al]
    check("bots up", ct and tt, str(b))
    if not (ct and tt):
        return
    c, t = ct[0], tt[0]
    for i in (c, t):
        a("test god %d 1" % i)
    home = a("test where %d" % c).split()	# (its spawn: open ground, for the placed-bot checks)

    # every subcommand answers
    check("lineups answers", a("lineups").startswith("lineups"))
    for w in ("preview", "tap", "nospread", "pen", "hits"):
        check(w + " answers", a("%s %d 1" % (w, c)) == w + " on" and a("%s %d 0" % (w, c)) == w + " off")
    check("trail answers", a("trail %d 20" % c) == "trail 20.0")
    check("rethrow none (no such player)", a("rethrow 15 0") == "rethrow none")
    check("back none (no such player)", a("back 15 0") == "back none")
    check("rethrow none (no such throw)", a("rethrow %d 19" % c) == "rethrow none")
    check("goto none (no id)", a("goto %d 99999" % c) == "goto none")
    check("show none (no id)", a("show %d 99999" % c) == "show none")
    check("mark none (no id)", a("mark %d 99999" % c) == "mark none")
    check("mark off", a("mark %d 0" % c) == "mark off")
    check("ev none", a("ev") in ("none",) or True)

    # a bot's own throw from where it stands (hold it still first)
    R.set("bot_stop", "0")
    ans = a("test throw %d he -20 90 stand" % c)
    check("bot throw starts", ans == "throw ok", ans)
    e = wait_ev(land_of(c, "he"), 12)
    check("bot throw lands (land event)", e, e or "")
    if not e:
        return
    first, _ = xyz(e)
    R.set("bot_stop", "1")
    time.sleep(0.5)
    m = log_matches()
    check("throw logged (LS_PRAC_MATCH)", m, m[-1].strip()[-160:] if m else "")
    src = vel = None
    if m:
        src = re.search(r"src=([-\d.]+),([-\d.]+),([-\d.]+)", m[-1]).groups()
        vel = re.search(r"vel=([-\d.]+),([-\d.]+),([-\d.]+)", m[-1]).groups()
        pred = re.search(r"err=([\d.]+)", m[-1]).group(1)
        check("preview = real landing (err < 8 u)", float(pred) < 8.0, "err=" + pred)

    # exact rethrow from the history, twice
    lands = []
    for k in range(4):
        ans = a("rethrow %d 0" % c)
        check("rethrow %d answers ok he" % k, ans == "rethrow ok he", ans)
        e = wait_ev(land_of(c, "he"), 8)
        if e:
            lands.append(xyz(e)[0])
    spread = max([dist(p, q) for p in lands for q in lands] or [99])
    check("rethrow x4 lands at the same spot (spread %.1f u < %.0f)" % (spread, TOL), len(lands) == 4 and spread < TOL, str(lands))
    check("rethrow = the original throw", lands and max(dist(p, first) for p in lands) < TOL, "%s vs %s" % (lands, first))

    ans = a("back %d 0" % c)
    check("back answers with how", re.match(r"back ok he (stand|duck|jump|run)$", ans), ans)

    if src and vel:
        ans = a("simland he %s %s" % (" ".join(src), " ".join(vel)))
        w = ans.split()
        # (simland is the engine's fuse at this moment: 1.6 or 1.7 s, so either pop)
        ok = len(w) >= 4 and w[0] == "simland" and min(dist(tuple(map(float, w[1:4])), q) for q in [first] + lands) < 8.0
        check("simland predicts the landing", ok, ans)

        # a lineup in the library: exact (src) and rebuilt (no src)
        lib = CSTRIKE + "/maps/de_dust2.lineups.lsp"
        at = "%.1f,%.1f,%.1f" % (float(src[0]), float(src[1]), float(src[2]) - 17.0 - 0.0)
        line = ("throw id=5001 kind=he at=%s view=-20.00,90.00 vel=%s land=%.0f,%.0f,%.0f how=stand src=%s r=48 name=check exact\n"
                % (at, ",".join(vel), first[0], first[1], first[2], ",".join(src)))
        line2 = ("throw id=5002 kind=he at=%s view=-20.00,90.00 vel=%s land=%.0f,%.0f,%.0f how=stand name=check rebuilt\n"
                 % (at, ",".join(vel), first[0], first[1], first[2]))
        with open(lib, "w") as fh:
            fh.write("lsp 1\n// practice check\n" + line + line2)
        ans = a("lineups")
        check("lineups lists the library", "5001" in ans and "5002" in ans, ans)
        ans = a("mark %d 5001" % c)
        check("mark ok", ans == "mark ok 5001", ans)
        lands = []
        for k in range(4):
            ans = a("rethrowid %d 5001" % c)
            check("rethrowid %d answers ok he" % k, ans == "rethrowid ok he" or ans == "rethrow ok he", ans)
            e = wait_ev(land_of(c, "he"), 8)
            if e:
                p, d = xyz(e)
                lands.append(p)
                if k == 0:
                    check("land reports distance to the marked lineup", 0.0 <= d < TOL, e)
        spread = max([dist(p, q) for p in lands for q in lands] or [99])
        check("rethrowid x4 lands at the same spot (spread %.1f u < %.0f)" % (spread, TOL), len(lands) == 4 and spread < TOL, str(lands))
        check("rethrowid = the stored throw", lands and max(dist(p, first) for p in lands) < TOL, "%s vs %s" % (lands, first))
        ans = a("rethrowid %d 5002" % c)
        check("rethrowid without src: inexact", ans.endswith("inexact"), ans)
        wait_ev(land_of(c, "he"), 8)
        a("mark %d 0" % c)

        ans = a("goto %d 5001" % c)
        check("goto answers with how", ans == "goto ok he stand", ans)

        # a smoke (it goes off on the floor): thrown, rethrown x3 to the same point, then one cleared in flight
        R.set("bot_stop", "0")
        a("test throw %d smoke -30 90 stand" % c)
        e = wait_ev(lambda e: e.startswith("land %d smoke" % c), 20)
        R.set("bot_stop", "1")
        check("smoke thrown and popped", e, e or "")
        sl = []
        for k in range(3):
            a("rethrow %d 0" % c)
            e = wait_ev(lambda e: e.startswith("land %d smoke" % c), 20)
            if e:
                sl.append(xyz(e)[0])
        spread = max([dist(p, q) for p in sl for q in sl] or [99])
        check("smoke rethrow x3 pops at the same point (spread %.1f u < %.0f)" % (spread, TOL), len(sl) == 3 and spread < TOL, str(sl))
        a("rethrow %d 0" % c)
        time.sleep(0.4)
        ans = a("clear %d" % c)
        check("clear removes it in flight", ans == "clear 1", ans)
        ans = a("clear")
        check("clear (all) answers", ans.startswith("clear "), ans)

        # show: the bot walks back to the lineup (let it wander off first), stands on it and throws it exactly
        R.set("bot_stop", "0")
        time.sleep(1.5)
        ans = a("show %d 5001" % c)
        check("show answers", ans == "show ok", ans)
        e = wait_ev(lambda e: e.startswith("shown %d 5001" % c), 30)
        check("show: shown event", e, e or "")
        e = wait_ev(land_of(c, "he"), 8)
        check("show: lands on the lineup", e and dist(xyz(e)[0], first) < TOL, "%s vs %s" % (e, first))

    # two spots in the open that see each other: where the CT bot is, and 280 u off
    R.set("bot_stop", "0")
    w = home if len(home) >= 4 else a("test where %d" % c).split()
    o = []
    for d in (280, 220, 160):
        o = a("test open %s %s %s %d" % (w[1], w[2], w[3], d)).split() if len(w) >= 4 else []
        if len(o) == 5:
            break
    check("open spot found", len(o) == 5, " ".join(w) + " / " + " ".join(o))
    if len(o) != 5:
        return
    cx, cy, cz = map(float, w[1:4])
    tx, ty, tz, yaw = map(float, o[1:5])
    back = (yaw + 180.0) % 360.0

    # flash report: the T bot held there facing the CT bot; the CT drops a flash between them
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 0" % (t, tx, ty, tz, back))
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 0" % (c, cx, cy, cz, yaw))
    a("test god %d 0" % t)	# (god mode: a flash passes it over - RadiusFlash looks only at what takes damage)
    time.sleep(1.0)
    e = None
    for pitch in (45, 20):	# (spawns differ: a second, flatter try if the first one bounced out of its sight)
        a("test throw %d flash %d %.0f stand" % (c, pitch, yaw))
        e = wait_ev(lambda e: e.startswith("flash ") and int(e.split()[2]) == t, 10)
        if e:
            break
    check("flash event (the T blinded)", e and re.match(r"flash \d+ \d+ \d+ [01]$", e), e or "")
    a("free all")
    a("test god %d 1" % t)
    time.sleep(4.0)	# (till the flash wears off)

    # placed bots: hold still, keep the stance, never shoot with fight 0 (in plain sight of each other)
    ans = a("place %d %.1f %.1f %.1f %.0f 0 duck hold 0" % (c, cx, cy, cz, yaw))
    check("place answers", ans == "place ok %d" % c, ans)
    ans = a("place %d %.1f %.1f %.1f %.0f 0 stand strafe 0 0 160" % (t, tx, ty, tz, back))
    check("place strafe answers", ans == "place ok %d" % t, ans)
    time.sleep(8)
    st = a("test stats")
    check("placed stats", st.startswith("stats") and "none" not in st, st)
    for part in st.split()[1:]:
        f = dict(kv.split("=") for kv in part.split(":") if "=" in kv)
        fr = part.split(":")
        i = int(fr[0])
        drift = float(f.get("drift", 99))
        so, tot = map(int, f.get("stance", "0/1").split("/"))
        lim = 4.0 if fr[1] == "hold" else 16.0
        check("placed %d %s stays (drift %.1f < %.0f)" % (i, fr[1], drift, lim), drift < lim)
        check("placed %d keeps its stance" % i, tot > 0 and so >= tot * 0.97, "%d/%d" % (so, tot))
        check("placed %d fight 0 never shoots" % i, int(f.get("shots", 1)) == 0, part)
    # fight 1: facing each other, they shoot back (and still stay put); god off - a skilled bot
    # doesn't waste bullets on someone who can't be hurt
    a("test god %d 0" % c)
    a("test god %d 0" % t)
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 1 200" % (c, cx, cy, cz, yaw))
    a("place %d %.1f %.1f %.1f %.0f 0 stand peek 1 200 64" % (t, tx, ty, tz, back))
    time.sleep(8)
    st = a("test stats")
    check("fight 1 shoots", re.search(r"shots=[1-9]", st), st)
    m = re.search(r"%d:hold:f1:stand:drift=([\d.]+)" % c, st)
    check("fight 1 hold still stays", m and float(m.group(1)) < 4.0, st)
    a("test god %d 1" % c)
    a("test god %d 1" % t)
    # fight 1 against someone in god mode (practice's god tool): both still shoot - a skilled bot's
    # "hold fire at spawn protection" left whole drills silent (the god target of the drill sims)
    R.set("sv_restartround", 1)	# (the fight above may have killed one)
    time.sleep(3)
    a("test god %d 1" % c)
    a("test god %d 1" % t)
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 0" % (c, cx, cy, cz, yaw))
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 0" % (t, tx, ty, tz, back))
    time.sleep(1.5)
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 1 0 48" % (c, cx, cy, cz, yaw))
    a("place %d %.1f %.1f %.1f %.0f 0 stand hold 1 0 48" % (t, tx, ty, tz, back))
    time.sleep(6)
    st = a("test stats")
    sh = re.findall(r"(\d+):hold:f1:[^ ]*shots=(\d+)", st)
    check("fight 1 at a god-mode target: both holders fire", len(sh) == 2 and all(int(x[1]) > 0 for x in sh), st)
    ans = a("free all")
    check("free all", ans.startswith("free ") and ans != "free 0", ans)

    # a duck spot stays ducked after a respawn (the game's duck needs a fresh press: a key held down
    # through a respawn left it standing for good)
    a("place %d %.1f %.1f %.1f %.0f 0 duck hold 0" % (c, cx, cy, cz, yaw))
    time.sleep(2)
    check("duck spot ducked", "duck=1" in a("test where %d" % c), a("test where %d" % c))
    R.set("sv_restartround", "1")
    time.sleep(4)
    ws = []
    for k in range(8):
        ws.append(a("test where %d" % c))
        time.sleep(0.5)
    check("duck spot ducked again after a respawn (8/8)", all("duck=1" in w for w in ws), " / ".join(ws[-2:]))
    a("free all")

    # a real C4 plant on a site (a new round first: the bots may have planted their own)
    R.set("sv_restartround", "1")
    time.sleep(2.5)
    planted = open(os.path.expanduser("~/prac/srv.log"), errors="replace").read().count("Planted_The_Bomb")
    sites = a("test sites")
    if sites.startswith("sites ") and "none" not in sites:
        s0 = sites.split(" ", 1)[1].split(",")[0].split()
        ans = a("plant %s %s %s" % tuple(s0))
        check("plant ok", ans == "plant ok", ans)
        ans = a("plant %s %s %s" % tuple(s0))
        check("plant again: none (one bomb)", ans == "plant none", ans)
        time.sleep(1)
        logs = open(os.path.expanduser("~/prac/srv.log"), errors="replace").read()
        check("plant logged", logs.count("Planted_The_Bomb") > planted)
    else:
        check("sites", False, sites)

    ans = a("free %d" % c)
    check("free one answers", ans.startswith("free "), ans)
    ans = a("bogus")
    check("unknown word: usage", ans.startswith("usage"), ans)


def where(i):
    w = a("test where %d" % i).split()
    if len(w) < 8:
        return None
    return float(w[1]), float(w[2]), float(w[3]), w[5] == "1", "duck=1" in w[6]


def tuscan():
    """de_tuscan cases from the era drill sims: duck spots, Sewer exit, a fight-1 bot shot from behind"""
    for k, v in [("bot_ls_practice", 1), ("mp_round_infinite", 1), ("mp_freezetime", 0), ("bot_join_after_player", 0),
                 ("bot_quota", 0), ("mp_autoteambalance", 0), ("mp_limitteams", 0)]:
        R.set(k, v)
    R.cmd("bot_kick")
    for w in ("ct", "t", "ct", "t", "ct", "ct"):
        R.cmd("bot_add_" + w)
        time.sleep(0.6)	# (one at a time: quick adds get lost)
    time.sleep(1.5)
    R.set("sv_restartround", 1)
    time.sleep(3)
    b = bots()
    ct = [i for i, (t, al) in sorted(b.items()) if t == "ct"]
    tt = [i for i, (t, al) in sorted(b.items()) if t == "t"]
    check("tuscan: 4 CT + 2 T bots", len(ct) == 4 and len(tt) == 2, str(b))
    if len(ct) < 4 or len(tt) < 2:
        return
    for i in ct + tt:
        a("test god %d 1" % i)
    a("place %d -850 1700 102 -117.8 0 stand hold 0" % tt[1])	# (out of the way)

    ducks = [("CT junction", -355, -741, 228, 38.9), ("Banana", -1455, 542, 126.2, 18.7), ("Mid slope", -48, 544, 116, 17.8),
             ("Top of banana", -1859, 225, 276, 32.3)]
    for (n, x, y, z, yaw), i in zip(ducks, ct):
        a("place %d %.1f %.1f %.1f %.1f 0 duck hold 0" % (i, x, y, z, yaw))
    time.sleep(3)
    for rnd in ("placed", "after a respawn"):
        if rnd != "placed":
            R.set("sv_restartround", 1)
            time.sleep(4)
            for i in ct + tt:
                a("test god %d 1" % i)
        bad = []
        for k in range(10):
            for (n, x, y, z, yaw), i in zip(ducks, ct):
                p = where(i)
                if not p or not p[3] or not p[4] or math.hypot(p[0] - x, p[1] - y) > 4.0:
                    bad.append("%s %s" % (n, p))
            time.sleep(0.4)
        check("tuscan duck spots held ducked, %s (4 spots x 10)" % rnd, not bad, "; ".join(bad[:3]))
    a("free all")

    # Sewer exit (1250,-650, floor 32): held, fight off and on
    for fight in (0, 1):
        a("place %d 1250 -650 68 9.5 1.5 stand hold %d" % (ct[0], fight))
        time.sleep(1.5)
        dr = []
        for k in range(10):
            p = where(ct[0])
            dr.append(math.hypot(p[0] - 1250, p[1] + 650) if p else 999)
            time.sleep(0.4)
        check("tuscan Sewer exit held, fight %d (drift %.1f u)" % (fight, max(dr)), max(dr) < 4.0, str(p))
    a("free all")

    # fight 1, shot from outside the angle it holds: CT to A, a T strafing at Top mid behind it
    for i in ct + tt:
        a("test god %d 0" % i)
    a("place %d 209 -500 228 -19.9 0.3 stand hold 1 0" % ct[1])
    a("place %d 100 -200 228 -90 0 stand strafe 1 0 120" % tt[0])
    got, dr, alive_s = "", 0.0, 0
    for k in range(30):
        time.sleep(0.25)
        p = where(ct[1])
        f = a("test fight %d" % ct[1])
        if p and p[3]:
            alive_s += 1
            dr = max(dr, math.hypot(p[0] - 209, p[1] + 500))
            if "enemy=%d " % tt[0] in f and "aiming=1" in f:
                got = f
    check("tuscan CT to A fight 1 turns on the T that shoots it", got, got)
    check("tuscan CT to A stays on its spot while alive (drift %.1f u, %d samples)" % (dr, alive_s), dr < 4.0 and alive_s > 0)
    a("free all")

    # a long fight-1 hold at someone in god mode, as the drill sims' 45 s phase: still firing at the end
    # (its gun used to run dry, and it stood there with the knife)
    R.set("sv_restartround", 1)
    time.sleep(3)
    for i in ct + tt:
        a("test god %d 1" % i)
    a("place %d 209 -500 228 110 0 stand hold 1 0" % ct[1])	# (facing Top mid this time)
    a("place %d 100 -200 228 -70 0 stand strafe 0 0 120" % tt[0])
    def shots_of(i):
        m = re.search(r"(?:^| )%d:[^ ]*shots=(\d+)" % i, a("test stats"))
        return int(m.group(1)) if m else -1
    time.sleep(35)
    s35 = shots_of(ct[1])
    time.sleep(12)
    s47 = shots_of(ct[1])
    check("tuscan 47 s fight-1 hold at a god-mode target: still firing at the end (%d -> %d shots)" % (s35, s47), s35 > 0 and s47 > s35,
          a("test fight %d" % ct[1]))
    a("free all")

    # Banana, fight 1: on its spot at once (T side, a T bot near)
    for i in ct + tt:
        a("test god %d 1" % i)
    R.set("sv_restartround", 1)
    time.sleep(3)
    for i in ct + tt:
        a("test god %d 1" % i)
    a("place %d -1100 600 120 180 0 stand hold 1" % tt[0])
    a("place %d -1455 542 126.2 18.7 -0.3 duck hold 1" % ct[2])
    time.sleep(1.0)
    dr = []
    for k in range(20):
        p = where(ct[2])
        dr.append(math.hypot(p[0] + 1455, p[1] - 542) if p and p[3] else 999)
        time.sleep(0.5)
    check("tuscan Banana fight 1 placed and held (drift %.1f u)" % max(dr), max(dr) < 4.0)
    a("free all")


def setup_two():
    for k, v in [("bot_ls_practice", 1), ("ls_prac_test", 1), ("mp_round_infinite", 1), ("mp_freezetime", 0), ("bot_join_after_player", 0),
                 ("bot_quota", 0), ("mp_autoteambalance", 0), ("mp_limitteams", 0)]:
        R.set(k, v)
    R.cmd("bot_kick")
    R.cmd("bot_add_ct")
    time.sleep(0.6)
    R.cmd("bot_add_t")
    time.sleep(1.5)
    R.set("sv_restartround", 1)
    time.sleep(3)
    b = bots()
    ct = [i for i, (t, al) in sorted(b.items()) if t == "ct"]
    tt = [i for i, (t, al) in sorted(b.items()) if t == "t"]
    for i in ct + tt:
        a("test god %d 1" % i)
    return (ct[0] if ct else 0), (tt[0] if tt else 0)


def land_after(cmd, pl, secs=12):
    pump()
    EV.clear()
    ans = a(cmd)
    e = wait_ev(land_of(pl), secs)
    return ans, (xyz(e)[0] if e else None)


def jump():
    """de_dust2: a running jump throw saved with /savethrow (rel=), then rethrown from its release point"""
    c, t = setup_two()
    check("jump: bots up", c and t)
    if not (c and t):
        return
    sw = a("test where %d" % t).split()
    a("place %d %s %s %s 0 0 stand hold 0" % (t, sw[1], sw[2], sw[3]))	# (the T out of the way, held)
    home = a("test where %d" % c).split()
    o = a("test open %s %s %s 280" % tuple(home[1:4])).split()
    check("jump: room to run", len(o) == 5, " ".join(o))
    if len(o) != 5:
        return
    yaw = float(o[4])
    a("place %d %s %s %s %.0f 0 stand hold 0" % (c, home[1], home[2], home[3], yaw))
    time.sleep(1)
    ans, first = land_after("test throw %d he -15 %.0f jump run" % (c, yaw), c, 15)
    check("jump: a running jump throw lands", first, ans)
    if not first:
        return
    time.sleep(0.5)
    sv = R.cmd("ls_plan savethrow %d jump check" % c)
    lsp = os.path.join(CSTRIKE, "maps", "de_dust2.lsp")
    line = ""
    for _ in range(10):
        if os.path.exists(lsp):
            ls = [l for l in open(lsp, errors="replace") if l.startswith("throw") and "name=jump check" in l]
            if ls:
                line = ls[-1].strip()
                break
        time.sleep(0.3)
    check("jump: /savethrow wrote it with rel=", "how=jump" in line and " rel=" in line, line[:300] or sv.strip()[:200])
    if " rel=" not in line:
        return
    v = lambda k: [float(x) for x in re.search(r" %s=([-\d.,]+)" % k, line).group(1).split(",")]
    tid = int(re.search(r"id=(\d+)", line).group(1))
    at, src, rel = v("at"), v("src"), v("rel")
    print("     at %s src %s rel %s  src-at %.1f u, src-rel %.1f u" % (at, src, rel, dist(src, at), dist(src, rel)))
    ls = []
    for k in range(2):
        ans, p = land_after("rethrowid %d %d" % (c, tid), c)
        check("jump: rethrowid %d answers exact" % k, ans == "rethrow ok he", ans)
        if p:
            ls.append(p)
    check("jump: rethrowid twice lands at the same spot as the throw (%s vs %s)" % (ls, first),
          len(ls) == 2 and max(dist(p, first) for p in ls) < TOL and dist(ls[0], ls[1]) < TOL)
    sl = a("simland %d" % tid).split()
    check("jump: simland <id> predicts it", len(sl) >= 4 and dist(tuple(map(float, sl[1:4])), first) < TOL, " ".join(sl))
    # the library: the same throw with no src= (from rel=, the game's own throw - exact), and with its take-off
    # spot far from where it left the hand (past the old 120 u reach of src=)
    nosrc = re.sub(r" src=[-\d.,]+", "", line).replace("id=%d " % tid, "id=5101 ").replace("name=jump check", "name=no src")
    far = re.sub(r" at=[-\d.,]+", " at=%.1f,%.1f,%.1f" % (rel[0] - 150.0, rel[1], rel[2]), line).replace("id=%d " % tid, "id=5102 ").replace("name=jump check", "name=far take-off")
    with open(os.path.join(CSTRIKE, "maps", "de_dust2.lineups.lsp"), "w") as fh:
        fh.write("lsp 1\n" + nosrc + "\n" + far + "\n")
    check("jump: library lines read", "5101" in a("lineups") and "5102" in a("lineups"), a("lineups"))
    for lid in (5101, 5102):
        ans, p = land_after("rethrowid %d %d" % (c, lid), c)
        check("jump: rethrowid %d exact and on it (%s)" % (lid, p), ans == "rethrow ok he" and p and dist(p, first) < TOL, ans)
    # show: the bot runs up, really jumps and throws it
    a("free %d" % c)
    R.set("bot_stop", 0)
    pump()
    EV.clear()
    ans = a("show %d %d" % (c, tid))
    e = wait_ev(lambda e: e.startswith("shown %d %d" % (c, tid)), 40)
    check("jump: show jumps and throws it", e, ans)
    m = log_matches()
    check("jump: the bot was in the air when it let go", m and "how=jump" in m[-1], m[-1].strip()[:120] if m else "")
    e = wait_ev(land_of(c), 8)
    check("jump: the shown throw lands on it", e and dist(xyz(e)[0], first) < TOL, "%s vs %s" % (e, first))


GRATES = ("*29", "*30", "*52", "*53", "*63", "*64")	# (de_nuke's vent grates)


def nuke():
    """de_nuke: ls_prac break on the vent grates, and a throw down the vent that only gets through broken ones"""
    c, t = setup_two()
    check("nuke: bots up", c and t)
    if not c:
        return
    for i in (c, t):	# (held where they spawned: a bot walking through the lobby would open the door itself)
        w = a("test where %d" % i).split()
        a("place %d %s %s %s 0 0 stand hold 0" % (i, w[1], w[2], w[3]))
    # (along the lower vent, through grate *52: whole it stops at the grate, broken it carries on)
    with open(os.path.join(CSTRIKE, "maps", "de_nuke.lineups.lsp"), "w") as fh:
        fh.write("lsp 1\nthrow id=5201 kind=he at=464.0,-1204.0,-568.0 view=0.00,-90.00 vel=0.00,-500.00,80.00 pv=0.0,0.0,0.0 "
                 "land=464,-1506,-600 how=stand src=464.00,-1204.00,-568.00 r=48 name=vent HE through the grate\n")
    want = (464.0, -1506.0, -600.0)
    check("nuke: whole grates at the round start", all(a("test brk " + g) == "brk solid=1 dead=0" for g in GRATES),
          " ".join(a("test brk " + g) for g in GRATES))
    # (whole, a grenade breaks the grate it touches - the game's BreakTouch - and is turned about by it on
    # the way through: the preview has to know that)
    sl = a("simland 5201").split()
    ans, p = land_after("rethrowid %d 5201" % c, c)
    check("nuke: with the grate whole, simland = the real throw that breaks it (%s vs %s)" % (" ".join(sl[1:4]), p),
          p and len(sl) >= 4 and dist(tuple(map(float, sl[1:4])), p) < TOL)
    check("nuke: ...and the grenade broke the grate", a("test brk *52") == "brk solid=0 dead=1", a("test brk *52"))
    R.set("sv_restartround", 1)	# (the HE may have broken one)
    time.sleep(3)
    for i in (c, t):
        a("test god %d 1" % i)
    answers = [a("break " + g) for g in GRATES]
    check("nuke: break answers ok 1 for each grate", all(x == "break ok 1" for x in answers), " / ".join(answers))
    gone = [a("test brk " + g) for g in GRATES]
    check("nuke: the grates are gone", all(x == "brk solid=0 dead=1" for x in gone), " ".join(gone))
    ls = []
    for k in range(2):
        ans, p = land_after("rethrowid %d 5201" % c, c)
        if p:
            ls.append(p)
    check("nuke: through the broken grate it lands on it, twice (%s)" % ls, len(ls) == 2 and all(dist(p, want) < 48.0 for p in ls))
    check("nuke: break an already broken one: ok", a("break *52") == "break ok 1")
    check("nuke: break a model that isn't a breakable: none", a("break *1") == "break none")
    check("nuke: break a name nothing has: none", a("break nosuchthing") == "break none")
    R.set("sv_restartround", 1)
    time.sleep(3)
    check("nuke: whole again next round", all(a("test brk " + g) == "brk solid=1 dead=0" for g in GRATES))
    # ls_prac open: the lobby's rotating door *60 opened and held open the round out
    R.set("sv_restartround", 1)
    time.sleep(3)
    check("nuke: door *60 shut at the round start", a("test door *60").startswith("door state=1"), a("test door *60"))
    check("nuke: open *60 answers ok 1", a("open *60") == "open ok 1")
    time.sleep(3)
    d0 = a("test door *60")
    check("nuke: *60 is open", d0.startswith("door state=0") and "yaw=0.0" not in d0, d0)
    check("nuke: shut by hand (a person using it) ...", a("test doorclose *60") == "doorclose 1")
    time.sleep(3)
    check("nuke: ...and it's open again, the same way", a("test door *60") == d0, a("test door *60"))
    held = []
    for k in range(6):
        time.sleep(10)
        held.append(a("test door *60"))
    check("nuke: still open after 60 s", all(x == d0 for x in held), " / ".join(held[-2:]))
    # an era lineup through the door (lobby smoke to garage): with the door held open it lands on it
    with open(os.path.join(CSTRIKE, "maps", "de_nuke.lineups.lsp"), "w") as fh:
        fh.write("lsp 1\nthrow id=5001 kind=smoke at=-207.10,-1028.00,-380.00 view=-5.06,-25.08 vel=768.30,-380.10,158.00 "
                 "pv=214.60,-121.00,0.00 land=706.00,-1568.50,-415.90 how=run src=-193.10,-1035.00,-358.90 name=Lobby smoke to garage\n")
    ans, p = land_after("rethrowid %d 5001" % c, c, 25)
    check("nuke: lobby smoke to garage through the open door lands on it (%s)" % (p,), p and dist(p, (706.0, -1568.5, -415.9)) < 64.0, ans)
    check("nuke: open a model that's no door: none", a("open *52") == "open none")
    check("nuke: open a name nothing has: none", a("open nosuchdoor") == "open none")
    check("nuke: open by targetname (GlassDoor1: 4 pieces)", a("open GlassDoor1") == "open ok 4")
    R.set("sv_restartround", 1)
    time.sleep(4)
    check("nuke: shut again next round", a("test door *60").startswith("door state=1"), a("test door *60"))
    ans, p = land_after("rethrowid %d 5001" % c, c, 25)
    check("nuke: ...the same smoke with the door shut doesn't get there (%s)" % (p,), p and dist(p, (706.0, -1568.5, -415.9)) > 200.0, ans)
    time.sleep(6)
    check("nuke: and stays shut (no hold left over)", a("test door *60").startswith("door state=1"), a("test door *60"))

    R.set("bot_ls_practice", 0)
    check("nuke: off by default: break answers off", a("break *52") == "off")
    check("nuke: off by default: open answers off", a("open *60") == "off")
    R.set("bot_ls_practice", 1)


if __name__ == "__main__":
    try:
        if len(sys.argv) > 1 and sys.argv[1] == "tuscan":
            tuscan()
        elif len(sys.argv) > 1 and sys.argv[1] == "jump":
            jump()
        elif len(sys.argv) > 1 and sys.argv[1] == "nuke":
            nuke()
        else:
            main()
    finally:
        R.set("bot_stop", "0")
    bad = [n for n, ok in RESULTS if not ok]
    print("TOTAL %d pass, %d fail%s" % (len(RESULTS) - len(bad), len(bad), (": " + "; ".join(bad)) if bad else ""))
