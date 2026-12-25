#!/usr/bin/env python3
"""Turns docs/vectors.json (owned by the Saturn side) into a C header for test_link.c."""
import json, sys

src, dst = sys.argv[1], sys.argv[2]
v = json.load(open(src))

def cs(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

out = ["/* generated from docs/vectors.json by gen_vectors.py: do not edit */",
       "#define VEC_WIRE_VERSION %d" % v["wire_version"]]
nframes = 0
for i, x in enumerate(v["vectors"]):
    out.append("static const vframe_t vf_%d[] = {" % i)
    for f in x["frames"]:
        fault = f.get("fault", "")
        deaf = "takes the console's frame as damaged" in fault
        out.append("    {%s, %s, %d, %d, %d, %d, %d}," % (
            cs(f["up"]), cs(f["down"]), 1 if f.get("knock") else 0, 1 if fault else 0, 1 if deaf else 0,
            len(f.get("adapter_took", "")) // 2, len(f.get("console_took", "")) // 2))
        nframes += 1
    out.append("};")
out.append("static const vec_t vecs[] = {")
for i, x in enumerate(v["vectors"]):
    out.append("    {%s, %d, %d, vf_%d, %d}," % (cs(x["name"]), x.get("mode", 1), x.get("adapter_version", -1), i, len(x["frames"])))
out.append("};")
out.append("#define VEC_FRAMES %d" % nframes)
open(dst, "w").write("\n".join(out) + "\n")
