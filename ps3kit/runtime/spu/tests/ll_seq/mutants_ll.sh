#!/usr/bin/env bash
# Breaks spu_coherency.c in one place at a time; each must be caught by a mode of test_ll_seq.
#   mutants_ll.sh <ps3kit dir> <work dir>
T="$(cd "$(dirname "$0")" && pwd)"; K="$1"; W="$2"; export SPU_COH_DENSE=1 SPU_LL_STRIPE=1
rm -rf "$W/mut"; mkdir -p "$W/mut"; cp -al "$K" "$W/mut/ps3kit"
F="$W/mut/ps3kit/runtime/spu/spu_coherency.c"
one() {   # name, python replace pairs
  if [ -n "$ONLY" ] && ! [[ "$1" =~ $ONLY ]]; then return; fi
  python3 - "$K/runtime/spu/spu_coherency.c" "$F" "$2" "$3" "$1" <<'PY' || { echo "  $1: not applied"; return; }
import sys,os
s=open(sys.argv[1]).read(); a,b=sys.argv[3],sys.argv[4]
if s.count(a)<1: sys.exit(1)
if os.path.exists(sys.argv[2]): os.unlink(sys.argv[2])
s=s.replace(a,b)
if "version at all" in sys.argv[5]: s=s.replace("if (LL_TAG(*vp) != rv) {","if (0) {")
open(sys.argv[2],'w').write(s)
PY
  "$T/build_ll.sh" "$W/mut/ps3kit" "$W/mut/t" "$T/test_ll_seq.c" 2>/dev/null || { echo "  $1: does not build"; return; }
  local r=""
  timeout 20 "$W/mut/t" diff 100000 1 2 >/dev/null 2>&1 || r="$r diff"
  timeout 20 "$W/mut/t" event 60000 1 >/dev/null 2>&1 || r="$r event"
  timeout 20 "$W/mut/t" dekker 200000 >/dev/null 2>&1 || r="$r dekker"
  timeout 20 "$W/mut/t" stress 2 1 >/dev/null 2>&1 || r="$r stress"
  timeout 20 "$W/mut/t" stress 3 2 switch >/dev/null 2>&1 || r="$r switch"
  echo "  $1: ${r:- NOT CAUGHT}"
}
one "a commit does not count the version"        '    LL_VER_BUMP(l7);' '    ;'
one "a PUT does not count the version"           '    __atomic_store_n(v, was + 1u, __ATOMIC_RELEASE);' '    ;'
one "no second look after the copy"              '__atomic_load_n(&st->both, __ATOMIC_RELAXED) != b0' '0'
one "the second look at the version only"        '__atomic_load_n(&st->both, __ATOMIC_RELAXED) != b0' '__atomic_load_n(vp, __ATOMIC_RELAXED) != ver'
one "the release does not count"                 '(uint64_t)(uint32_t)(s_ll_stripe[i].seq + 1u) << 32' '(uint64_t)(uint32_t)(s_ll_stripe[i].seq) << 32'
one "the lock is not looked at"                  'if (__builtin_expect((uint32_t)b0 != 0, 0))' 'if (0)'
one "the lock's mode is not looked at"           'if (__builtin_expect(g_spu_ll_mode != 1, 0)) return 0;' ';'
one "no fence before the read"                   '(void)__atomic_exchange_n(&ctx->atomic_stat, 4u, __ATOMIC_SEQ_CST);' 'ctx->atomic_stat = 4u;'
one "the own PUT takes the own reservation"      'self->resv_valid = (int)LL_TAG(was + 1u);' ';'
one "a lost reservation raises no event"         '{ ctx->resv_valid = 0; ll_lr_raise(ctx); }
}
/* An SPU' '{ ctx->resv_valid = 0; }
}
/* An SPU'
one "the event is enabled without converting"    'if (!(mask & SPU_EVENT_LR) || !(rv & 2u)) return;' 'return;'
one "PUTLLC does not check the version at all"          'if (LL_TAG(__atomic_load_n(vp, __ATOMIC_ACQUIRE)) != rv) { ll_lr_raise(ctx); goto fail; }' ';'
one "PUTLLC does not compare the line"           'if (!ll_line_eq(mem, ctx->resv_line))' 'if (0)'
