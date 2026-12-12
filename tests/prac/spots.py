#!/usr/bin/env python3
"""spots.py <app builtin drills dir> > spots.json : every prefire drill's bot spots per map, one per place
(the same spot in two drills once). For sweep.py on the bench."""
import glob, json, os, sys

out = {}
for f in sorted(glob.glob(os.path.join(sys.argv[1], "prefire_*_*.json"))):
    d = json.load(open(f))
    seen = {tuple(round(c) for c in v[:3]) for v in out.get(d["map"], {}).values()}
    for b in d["bots"]:
        key = (round(b["x"]), round(b["y"]), round(b["z"]))
        if key in seen:
            continue
        seen.add(key)
        out.setdefault(d["map"], {})["%s@%s" % (b["name"], os.path.basename(f)[8:-5])] = [b["x"], b["y"], b["z"], b["yaw"], b["stance"]]
print(json.dumps(out))
