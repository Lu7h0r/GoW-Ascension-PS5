#!/usr/bin/env bash
# The job manager's native flows (edge_gowa/pm_native.h) against the lifted module on turns recorded in the game.
#   bash run_pm.sh <recording>...    TIME=1: how long as well     FUZZ=<seconds>: turns made from the recorded ones as well
#       REGEN=1: pm_irq_gen.h and pm_main_gen.h made again and compared
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; KIT="$(cd "$ASC/../ps3kit" && pwd)"; OUT="${OUT:-${TMPDIR:-/tmp}/gowa-pm}"; mkdir -p "$OUT"; CC="${CC:-clang-22}"
if [ -n "${REGEN:-}" ]; then
  : "${IMG:?the module as it is in the executable: 0x3000 bytes at 0x0077CA80}"
  O=(--first 16D0 --window 2350=2360 --window 2DA0=r0 --window 2964=2968 --off 296C --hook 8000 --cases 2F1C=1BE8,1CC0,2340,2200,22A0,2300)
  python3 "$ASC/tools/spu_flow.py" "$IMG" A00 "$OUT/irq.bin" --root irq=2390 --exit A90=0 "${O[@]}"
  python3 "$ASC/tools/spu_flow.py" "$IMG" A00 "$OUT/main.bin" --root loop=2CD0 --root back=3368:1570=2D18 --exit 3360=1 --exit 2DB0=3 "${O[@]}" --quiet 1600 --quiet 15E0
  python3 "$ASC/tools/spu_region.py" "$OUT/irq.bin" 10000 pmi --out 62 --consts 39E0-39F0 --lqa --own 8000 | cmp - "$ASC/host/spu/edge_gowa/pm_irq_gen.h"
  python3 "$ASC/tools/spu_region.py" "$OUT/main.bin" 10000,12890 pmm --out 3,4,5,48 --consts 39E0-39F0 --lqa --own 8000 | cmp - "$ASC/host/spu/edge_gowa/pm_main_gen.h"; echo "the generated headers come out the same"
fi
BASE=(-std=gnu17 -march=x86-64-v3 -msse4.1 -mfma -ffp-contract=off -frounding-math -w -fno-strict-aliasing -g -D_GNU_SOURCE -DPS3RECOMP_NO_SDL -I"$KIT/runtime/spu" -I"$ASC/host/spu" -I"$KIT/include" -I"$KIT/runtime/ppu"
      -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls" -I"$KIT/runtime/platform" -I"$KIT/libs/video" -I"$ASC" -include "$KIT/runtime/platform/ps3_declspec.h")
SPU=(-DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT)
b() { local o="$OUT/$1" s="$2"; shift 2; if [ ! -f "$o" ] || [ "$s" -nt "$o" ] || { [[ "$o" == *pm* ]] && [ -n "$(find "$ASC/host/spu" -maxdepth 2 -name 'pm_*' -newer "$o" | head -1)" ]; }; then "$CC" -c "${BASE[@]}" "$@" "$s" -o "$o"; fi; }
grep -v 'EDGE_NATIVE' "$ASC/src/spu/spu_wws_pm_at_0077CA80/spu_recomp.c" | sed 's/^void spu_wws_pm_at_0077CA80_spu_func_00002DB0(spu_context\* ctx) {/&  { extern void t_out(spu_context*); t_out(ctx); }/; s/{  ctx->int_enable = 1; SPU_XFER_IB(ctx, ctx->srr0);/{ extern void t_iret(spu_context*); t_iret(ctx); ctx->int_enable = 1; SPU_XFER_IB(ctx, ctx->srr0);/; /func_000032A0(spu_context\* ctx) {/,/^}/ s/{ uint32_t _tg = ctx->gpr\[5\]._u32\[0\];/{ extern void t_job(spu_context*); t_job(ctx); } &/' > "$OUT/lifted.new"; cmp -s "$OUT/lifted.new" "$OUT/lifted.c" || cp "$OUT/lifted.new" "$OUT/lifted.c"
b lifted.o "$OUT/lifted.c" -I"$ASC/src/spu/spu_wws_pm_at_0077CA80" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK &
b pmn.o "$ASC/host/spu/pm_native.c" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK -Dgowa_pm_irq=gowa_pm_irq_ '-DRGN_COV(pc)=((void)(pm_cov_irq&&(pm_cov_irq[(pc)>>2&0xFFFF]=1,pm_tr?pm_trf(pc):0)))' -include "$HERE/pm_cov.h" &
for f in spu_channels spu_drain spu_coherency spu_interp spu_dispatch_mt; do b rt_$f.o "$KIT/runtime/spu/$f.c" -O2 -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT & done
b edge_native.o "$ASC/host/spu/edge_native.c" -O1 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK & b win32_compat.o "$KIT/runtime/platform/win32_compat.c" -O1 &
b test_pm.o "$HERE/test_pm.c" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK & wait
"$CC" "$OUT"/{lifted,pmn,edge_native,win32_compat,test_pm}.o "$OUT"/rt_*.o -Wl,--wrap=spu_wrch,--wrap=spu_rdch,--wrap=spu_indirect_branch,--wrap=spu_interp_run_until -o "$OUT/test_pm" -lpthread -lm
for r in "$@"; do timeout "${LIMIT:-60}" "$OUT/test_pm" "$r" ${TIME:+time} ${FUZZ:+fuzz $FUZZ} & done; wait
