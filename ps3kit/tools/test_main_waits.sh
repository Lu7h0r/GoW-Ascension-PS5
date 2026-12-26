#!/bin/bash
# The PC tests of v01.01's main-thread changes (Linux, clang 22). In ps3kit:  bash tools/test_main_waits.sh [out folder] [icall|lwm|usleep|poll ...]
#   icall   ppu_icall_inline.h against ps3_indirect_call, with the real ppu_loader.cpp (12 GB of address space), then the bench
#   lwm     LWM_FAST=0 and 1: the lwmutex and lwcond stress of ppu_sysprx.cpp
#   usleep  SYS_USLEEP_SPIN_US: the main thread's short usleep
#   poll    SPURS_POLL_KICK and an earlier kick of a job stream on the real SPURS pool; "changing" runs flip both live
set -e
cd "$(dirname "$0")/.."; K=$PWD; O=${1:-$K/build-tests-main}; shift || true; mkdir -p "$O"; W=${*:-icall lwm usleep poll}
CC=${CC:-clang-22}; CXX=${CXX:-clang++-22}
I="-Iruntime/ppu -I../ascension/src/recomp-wb -Iinclude -Iruntime/memory -Iruntime/spu -Iruntime/syscalls -Iruntime/platform"
D="-w -D_GNU_SOURCE -include runtime/platform/ps3_declspec.h"
for w in $W; do case $w in
icall)
    F="-O3 -std=gnu++20 -fno-strict-aliasing -ffp-contract=off -march=znver2 -femulated-tls -fno-plt -DPPU_TRAMP_CTX=1 -DPPU_DISPATCH_TLS1=1 $D"
    L="-DPPU_VM_FAST=1 -DPPU_VM_BARE=1 -mllvm -unroll-allow-peeling=false -x c++"
    $CXX $F $I -c runtime/ppu/ppu_loader.cpp -o "$O/loader.o"
    $CXX $F $I $L -DPPU_ICALL_INLINE=1 -DSITES=a -c runtime/ppu/tests/icall_sites.inc -o "$O/sa.o"
    $CXX $F $I $L -DSITES=b -c runtime/ppu/tests/icall_sites.inc -o "$O/sb.o"
    $CXX $F $I -c runtime/ppu/tests/test_ppu_icall_inline.cpp -o "$O/t.o"
    $CC -O2 -w -D_GNU_SOURCE $I -c runtime/platform/win32_compat.c -o "$O/w32.o"
    $CC -O2 -w -femulated-tls -c runtime/ppu/tests/icall_stubs.c -o "$O/stubs.o"
    $CXX "$O"/{loader,sa,sb,t,w32,stubs}.o -lpthread -lm -o "$O/ticall"
    "$O/ticall" 200000 8 2>"$O/icall.log"; "$O/ticall" bench ;;
lwm)
    $CXX -std=gnu++20 -O2 -fno-strict-aliasing -march=znver2 $D $I -c runtime/ppu/tests/test_lwmutex_fast.cpp -o "$O/l.o"
    $CC -O2 -w -D_GNU_SOURCE $I -c runtime/platform/win32_compat.c -o "$O/w32.o"
    $CXX "$O/l.o" "$O/w32.o" -lpthread -lm -o "$O/tlwm"
    for v in 0 1; do LWM_FAST=$v "$O/tlwm" 2>"$O/lwm$v.log"; done ;;
usleep)
    $CC -std=gnu17 -O2 $D -ffunction-sections -fdata-sections -Wl,--gc-sections $I runtime/syscalls/tests/test_usleep_main.c \
        runtime/platform/win32_compat.c -lm -pthread -o "$O/tusleep"
    "$O/tusleep" ;;
poll)
    $CC -std=gnu17 -O2 -w -msse4.1 -include runtime/platform/ps3_declspec.h -ffunction-sections -fdata-sections -Wl,--gc-sections -Iinclude -Iruntime/spu -Iruntime/platform \
        tests/test_spurs_poll_kick.c tests/test_spurs_helper_stubs.c \
        runtime/spu/{spu_channels,spu_drain,spu_lockstep,spu_coherency,spu_workload,spurs_policy,spurs_job,spu_tsp_weak,spu_vm_pagemap,spurs_policy_blob_weak,spu_interp,spu_wtrace}.c \
        runtime/platform/win32_compat.c -pthread -lm -o "$O/tpoll"
    for s in 1 2 3 4; do "$O/tpoll" 400 $s 13 10 50 2 2>"$O/poll.log" | grep "kick at" | sed 's/.*; \([0-9]* stream\)/changing, seed '$s': \1/'; done
    for r in 1 2 3; do for c in "13 0" "13 1" "4 0" "4 1"; do set -- $c; "$O/tpoll" 250 $r $1 15 50 $2 2>"$O/poll.log" | grep "kick at"; done; done ;;
esac; done
