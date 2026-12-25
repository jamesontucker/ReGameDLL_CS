#!/usr/bin/env python3
"""Loner-Strike: the brain's share of a server's public settings (A2S_RULES) stays small.

Every cvar marked FCVAR_SERVER is a public setting: the engine hands each one to Steam's library
(CSteam3Server::NotifyOfLevelChange), which sends them all in one A2S_RULES answer. ReHLDS takes
Steam's answers through a 4096-byte buffer (sv_steam3.cpp, GetNextOutgoingPacket), so an answer
longer than that never goes out: the server answers A2S_INFO and A2S_PLAYER but never A2S_RULES,
and the Loner-Strike server list (which reads ls_list from the rules) can't list it. Loner-Strike
2.0.0 (ls32) had 151 of its own bot_ls_* / mp_ls_* cvars public: 5.6 KB of rules with the engine's
and the plugins' settings, no rules answer on any listed server.

So: none of Loner-Strike's own cvars (bot_ls_*, mp_ls_*) is public (they're tuning, read by
nothing outside the game; FCVAR_SERVER also prints "Server cvar ... changed" to every player when
one is set), and the brain's public settings together stay under BUDGET bytes, which leaves the
engine and the plugins about 1.5 KB of the 4096. Reads the sources, builds nothing.
Exit 0: fine; 1: over (each problem said); a warning (still 0) past WARN_AT of the budget.
"""
import os
import re
import sys

BUDGET = 2600       # bytes of name\0value\0 for every FCVAR_SERVER cvar the brain declares
WARN_AT = 0.95      # a warning past this share of BUDGET
OURS = ("bot_ls_", "mp_ls_")

DECL = re.compile(r'cvar_t\s+\w+\s*=\s*\{\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,\s*([^,}]*?)\s*,')


def public_cvars(root):
    """(name, value, file) of every cvar_t declared with FCVAR_SERVER in its flags."""
    out = {}
    for base, _, files in os.walk(root):
        for f in files:
            if not f.endswith((".cpp", ".h")):
                continue
            path = os.path.join(base, f)
            with open(path, encoding="utf-8", errors="replace") as fh:
                text = fh.read()
            for name, value, flags in DECL.findall(text):
                if "FCVAR_SERVER" in flags:
                    out.setdefault(name, (value, os.path.relpath(path, root)))
    return [(n, v, p) for n, (v, p) in sorted(out.items())]


def check(root):
    cvars = public_cvars(root)
    problems = [f"{p}: {n} is FCVAR_SERVER (a Loner-Strike cvar: flags 0)" for n, _, p in cvars if n.startswith(OURS)]
    size = sum(len(n) + 1 + len(v) + 1 for n, v, _ in cvars)
    if size > BUDGET:
        problems.append(f"the brain's public settings are {size} bytes, over the {BUDGET}-byte budget "
                        f"(A2S_RULES over 4096 bytes goes unanswered on a listed server)")
    return cvars, size, problems


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regamedll")
    cvars, size, problems = check(root)
    print(f"public settings (FCVAR_SERVER): {len(cvars)} cvars, {size} of {BUDGET} bytes")
    if not problems and size > BUDGET * WARN_AT:
        print(f"warning: past {int(WARN_AT * 100)}% of the budget; make a new cvar public only when something reads it from the rules")
    for p in problems:
        print("FAIL:", p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
