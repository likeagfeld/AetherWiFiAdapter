"""Which jobs a push needs. All of them, unless the commit's message has a line "Green: COMMIT" (one whose full run was green or
whose red jobs are all touched here) and every file changed since then is the driver or the judge of named jobs only.
Prints NAME=JSON lines for the workflow. Anything unknown, shared or of the firmware: all jobs."""
import json, re, subprocess, sys
ALL = {"solo": ["image", "burst"], "host": ["tests", "self", "help", "core", "layer"],
       "emu": ["names", "up", "self", "offer a", "offer b", "offer c"], "game": ["image", "home"]}
ONLY = {"fit/emu/offer/drive.py": [("emu", "offer a"), ("emu", "offer b"), ("emu", "offer c")], "fit/emu/self/drive.py": [("emu", "self")],
        "fit/emu/up/drive.py": [("emu", "up")], "fit/emu/names/drive.py": [("emu", "names")], "fit/emu/judge_names.py": [("emu", "names")],
        "fit/host/in.sh": [("host", p) for p in ALL["host"]], "fit/game/look.py": [("game", "image")], "fit/game/emu/drive.py": [("game", "home")]}
def git(*a): return subprocess.run(("git",) + a, capture_output=True, text=True)
def pick(message):
    m = re.findall(r"^Green: ([0-9a-f]{40})$", message, re.M)
    if len(m) != 1: return ALL, "no single Green line"
    if git("merge-base", "--is-ancestor", m[0], "HEAD").returncode: return ALL, "the Green commit is not before this one"
    d = git("diff", "--name-status", "--no-renames", m[0], "HEAD"); names = [x.split("\t") for x in d.stdout.splitlines()]
    if d.returncode or not names: return ALL, "no difference to read"
    for kind, f in names:
        if kind != "M" or f not in ONLY: return ALL, "changed: " + f
    want = {j for _, f in names for j in ONLY[f]}
    return {k: [p for p in v if (k, p) in want] for k, v in ALL.items()}, "since %s only test drivers changed" % m[0][:8]
if __name__ == "__main__":
    jobs, why = pick(git("log", "-1", "--format=%B").stdout)
    print("%d of 15 jobs: %s" % (sum(map(len, jobs.values())), why), file=sys.stderr)
    for k, v in jobs.items(): print("%s=%s" % (k, json.dumps(v)))
