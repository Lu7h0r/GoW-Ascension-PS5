#!/usr/bin/env bash
# The wave loop of module e2b4f0813802 (../waves_e2b4f0813802.h) against the lifted code.  bash run_waves.sh [trials] ; TIME=1 bash run_waves.sh 200
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${TMPDIR:-/tmp}/gowa-waves"; mkdir -p "$OUT"
python3 - "$ASC/src/spu/jobmod_e2b4f0813802_e77C8/spu_recomp.c" "$OUT/ref_waves.inc" <<'P'
import re, sys
s = open(sys.argv[1]).read(); s = "\n".join(l for l in s.split("\n") if "/* EDGE_NATIVE */" not in l); P = "jobmod_e2b4f0813802_e77C8_spu_func_"
o = ["static void REF_AE38(spu_context* c) { (void)c; }", "static void REF_A7F8(spu_context* ctx);"]
for a in ("A7D8", "A7F8"):
    i = s.index("void %s0000%s(spu_context* ctx) {" % (P, a)); o.append("static " + s[i:s.index("\n}\n", i) + 3])
t = "\n".join(o); t = re.sub(P + r"0000(A7D8|A7F8|AE38)", r"REF_\1", t); assert P not in t; open(sys.argv[2], "w").write("static void REF_A7D8(spu_context* ctx);\n" + t)
P
F=(-std=gnu17 -O2 -march=znver2 -msse4.1 -mfma -ffp-contract=off -frounding-math -w -DSPU_ASSUME_SPU_FP -DSPU_XFLOAT_RESULT_CHECK -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
   -I"$OUT" -I"$KIT/runtime/spu" -I"$KIT/include" -I"$KIT/runtime/platform" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$ASC/host/spu" -include "$KIT/runtime/platform/ps3_declspec.h")
"${CC:-clang-22}" "${F[@]}" "$HERE/test_waves.c" -o "$OUT/test_waves" -lm -Wl,--unresolved-symbols=ignore-all
if [ -n "${TIME:-}" ]; then exec "$OUT/test_waves" "${1:-200}"; fi
J="${JOBS:-8}"; N="${1:-16000}"; seq 1 "$J" | xargs -P "$J" -I{} "$OUT/test_waves" $(( N / J )) {}
