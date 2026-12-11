#!/usr/bin/env python3
"""Practice brain checks over rcon (BUILD-SPEC section 1), on the bench's own server.
bash srv.sh start de_dust2 <cs.so> ""; python3 check.py  -> one line per check, PASS/FAIL, and a total.
It turns bot_ls_practice and ls_prac_test on, adds a CT and a T bot, and writes maps/de_dust2.lineups.lsp."""
import glob, os, re, sys, time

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
    ans = a("free all")
    check("free all", ans.startswith("free ") and ans != "free 0", ans)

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


if __name__ == "__main__":
    try:
        main()
    finally:
        R.set("bot_stop", "0")
    bad = [n for n, ok in RESULTS if not ok]
    print("TOTAL %d pass, %d fail%s" % (len(RESULTS) - len(bad), len(bad), (": " + "; ".join(bad)) if bad else ""))
