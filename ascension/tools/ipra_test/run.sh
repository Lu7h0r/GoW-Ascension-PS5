#!/bin/bash
# The tests of tools/ipra_patch.py on the PC. W (a work folder) gets everything; J=2 compilers at a time (about 1.5 GB each).
#   GOWA=<source tree> ELF=<EBOOT.ELF> W=<folder> bash run.sh gen                        recomp-ipra's contracts and the harness sources
#   ... bash run.sh build                                                                 the function harness (once per change)
#   ... bash run.sh exact                                                               no leftover of a direct call is certainly read; what is left
#   ... bash run.sh run --shard 0/16 --trials 12                                          run it (see ipra_harness.cpp for the options)
#   OLDO=<objects of recomp-wb> NEWO=<objects of recomp-ipra> ... bash run.sh treebuild   the tree harness from the title's own objects
#   ... bash run.sh tree --shard 0/16 --trials 4                                          (every guest store goes out of line in it)
#   B=<build folder of recomp-wb (ninja)> ... bash run.sh markbuild                       old and new with the same marks in every register nobody set
#   ... bash run.sh mark --shard 0/16 --trials 4                                          (ipra_mark.py: every store has to be equal)
set -e
H=$(cd "$(dirname "$0")" && pwd); A="$GOWA/ascension"; K="$GOWA/ps3kit"; : "${W:?}" "${GOWA:?}"; mkdir -p "$W/o" "$W/t/O" "$W/t/N"; CXX=${CXX:-clang++-22}
F=(-std=gnu++20 -w -fno-strict-aliasing -ffp-contract=off -fno-stack-protector -DPPU_TRAMP_CTX=1 -include "$K/runtime/platform/ps3_declspec.h" -I"$H/.." -I"$H/../tools"
   -I"$A/src/recomp-wb" -I"$K/runtime/ppu" -I"$K/runtime" -I"$K/include" -I"$K" -march=znver2)
case $1 in
gen) [ -d "$H/../tools" ] && T="$H/../tools" || T="$H/.."
     python3 "$T/ipra_patch.py" --src "$A/src/recomp-wb" --out "${IPRA:-$W/recomp-ipra}" --elf "$ELF" --contracts "$W/q.pickle"
     python3 "$H/ipra_test.py" --contracts "$W/q.pickle" --old "$A/src/recomp-wb" --new "${IPRA:-$W/recomp-ipra}" --out "$W";;
build) cd "$W"; export CXX; for f in O_*.cpp N_*.cpp contracts.cpp; do [ o/$f.o -nt $f ] || printf '%s\0' $f; done | xargs -0 -r -P${J:-2} -I{} "$CXX" "${F[@]}" -O1 -c {} -o o/{}.o
     $CXX "${F[@]}" -O2 -c "$H/ipra_harness.cpp" -o o/harness.o; $CXX -no-pie -Wl,--allow-multiple-definition -o ipra_harness o/*.o;;
exact) for x in "" --mutate; do python3 "$H/ipra_exact.py" --contracts "$W/q.pickle" $x; done; python3 "$H/ipra_left.py" --contracts "$W/q.pickle";;
run) shift; "$W/ipra_harness" "$@";;
treebuild) cd "$W/t"; llvm-nm-22 "$OLDO"/ppu_*.o "$NEWO"/ppu_*.o | awk 'NF>1&&$(NF-1)=="T"||NF>1&&$(NF-1)=="U"{print $NF}' | grep '^_Z1[0-9]\(func\|ppn\)_[0-9A-F]*P11ppu_context$' | sort -u > syms
     for p in O N; do sed -E 's/^_Z([0-9]+)(func|ppn)(_[0-9A-F]+)P11ppu_context$/\0 _Z@\1@'$p'_\2\3P11ppu_context/' syms | awk '{n=split($2,a,"@"); print $1" "a[1](a[2]+2)a[3]}' > $p.map
       d="$OLDO"; [ $p = N ] && d="$NEWO"; rm -f $p/*.o; for f in "$d"/ppu_*.o; do llvm-objcopy-22 --redefine-syms=$p.map "$f" $p/$(basename "$f"); done; done
     $CXX "${F[@]}" -O2 -c ../contracts.cpp -o contracts.o; $CXX "${F[@]}" -O2 -c "$H/ipra_harness.cpp" -o harness.o
     $CXX -no-pie -Wl,--allow-multiple-definition -o ../ipra_tree contracts.o harness.o O/*.o N/*.o;;
tree) shift; "$W/ipra_tree" --tree --elf "$ELF" "$@";;
markbuild) python3 "$H/ipra_mark.py" --contracts "$W/q.pickle" --old "$A/src/recomp-wb" --out "$W/marked"; export B W
     for d in old new; do for f in "$W"/marked/$d/ppu_*.cpp; do printf '%s\0' "$d/$(basename "$f" .cpp)"; done; done | xargs -0 -P${J:-2} -I{} bash -c '
         n={}; d=${n%/*}; f=${n#*/}; mkdir -p "$W/marked/o-$d"; c=$(cd "$B" && ninja -t commands | grep -m1 -- "/$f.cpp")
         c=$(echo "$c" | sed -E "s#[^ ]*/ascension/src/recomp-wb#$W/marked/$d#g; s# -o [^ ]+# -o $W/marked/o-$d/$f.o#; s# -M[FT] [^ ]+##g; s# -MD##g; s# -fprofile[^ ]*##g; s# -O3# -O1#g"); cd "$B" && eval "$c"'
     OLDO="$W/marked/o-old" NEWO="$W/marked/o-new" bash "$0" treebuild; mv "$W/ipra_tree" "$W/ipra_mark";;
mark) shift; "$W/ipra_mark" --tree --strict --ppn --elf "$ELF" "$@";;
*) sed -n 2,11p "$0"; exit 1;;
esac
