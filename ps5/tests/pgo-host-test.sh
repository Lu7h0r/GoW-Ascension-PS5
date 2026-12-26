#!/usr/bin/env bash
# The PS5 profile runtime (ps5/pgo/gowa_pgo.c + its compiler-rt core) on the PC: an instrumented test program
# (branches, an indirect call, memcpy sizes, four threads) dumps through gowa_pgo_dump(); llvm-profdata-22 must read
# it and show the same functions, counters and value sites as clang's own runtime does for the same program, and
# clang must take the merged profile. WSL; no console needed.
#
#   bash ps5/tests/pgo-host-test.sh [work folder (default ~/gowa-build/pgo-hosttest)]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
R="$HERE/pgo"
T="${1:-$HOME/gowa-build/pgo-hosttest}"
mkdir -p "$T/own" "$T/ref"
find "$T/own" "$T/ref" -name '*.profraw' -delete
cat > "$T/prog.c" <<'C'
#include <pthread.h>
#include <stdio.h>
#include <string.h>
int gowa_pgo_dump(char* msg, size_t size);
typedef int (*fp)(int);
static int sq(int x) { return x * x; }
static int neg(int x) { return -x; }
fp table[2] = {sq, neg};
char buf[64];
static void* work(void* a) {
    long s = 0;
    for (int i = 0; i < 100000; i++) {
        s += table[(i % 7) == 0](i);
        if (i % 3 == 0) memcpy(buf, buf + 16, 8 + (i & 7));
    }
    return (void*)s;
}
int main(void) {
    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], 0, work, 0);
    for (int i = 0; i < 4; i++) pthread_join(t[i], 0);
#ifdef OWN
    char msg[256];
    int r = gowa_pgo_dump(msg, sizeof msg);
    fputs(msg, stdout);
    return r;
#else
    return 0;
#endif
}
C
for f in "$R/gowa_pgo.c" "$R"/compiler-rt/*.c; do
    clang-22 -O2 -std=gnu11 -fno-profile-generate -DPGO_DIR="\"$T/own\"" -I"$R/compiler-rt" -c "$f" \
        -o "$T/rt_$(basename "$f" .c).o"
done
clang-22 -O2 -fprofile-generate -DOWN -c "$T/prog.c" -o "$T/prog_own.o"
# linked by hand with our objects only (the driver would bring clang's libclang_rt.profile)
clang-22 -o "$T/own.bin" "$T/prog_own.o" "$T"/rt_*.o -lpthread
"$T/own.bin"
clang-22 -O2 -fprofile-generate="$T/ref" "$T/prog.c" -o "$T/ref.bin" -lpthread
"$T/ref.bin"
llvm-profdata-22 merge -o "$T/own.profdata" "$T"/own/*.profraw
llvm-profdata-22 merge -o "$T/ref.profdata" "$T"/ref/*.profraw
show() {
    llvm-profdata-22 show --all-functions --counts --ic-targets --memop-sizes "$1" |
        grep -v "^Instrumentation level\|^Total\|^Maximum\|^Functions shown"
}
show "$T/own.profdata" > "$T/own.txt"
show "$T/ref.profdata" > "$T/ref.txt"
cat "$T/own.txt"
# the counts differ a little between runs (four threads race on the counters): compare the shape
if diff <(sed "s/[0-9][0-9]*/N/g" "$T/own.txt") <(sed "s/[0-9][0-9]*/N/g" "$T/ref.txt"); then
    echo "PASS: the same functions, counters and value sites as compiler-rt's own runtime"
else
    echo "FAIL: the profiles differ in shape"
    exit 1
fi
clang-22 -O2 -fprofile-use="$T/own.profdata" -Werror=profile-instr-out-of-date -Werror=profile-instr-unprofiled \
    -DOWN -c "$T/prog.c" -o "$T/use.o"
echo "PASS: -fprofile-use takes it"
