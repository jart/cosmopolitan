#!/bin/sh
#
# Upgrades arm64 intrinsics headers.
#
#     third_party/aarch64/upgrade.sh GCC_HEADERS CLANG_HEADERS
#
# Where the arguments are the directories in which the gcc and clang
# builds we're shipping installed their builtin headers, for example:
#
#     .../cosmos/x86_64/lib/gcc/aarch64-linux-cosmo/16.2.0/include
#     .../cosmos/x86_64/lib/clang/23/include
#
# These headers only work with the compiler version they came from. So
# you need to do this at the same time you upgrade cosmocc. If upstream
# has introduced a header that isn't listed here, then this will fail.

s=${1:?need gcc headers directory}
c=${2:?need clang headers directory}
d=third_party/aarch64

die() {
  printf '%s\n' "$0: $*" >&2
  exit 1
}

[ -f $d/upgrade.sh ] || die "must be run from root of cosmopolitan repo"

FILES='
arm_acle
arm_bf16
arm_fp16
arm_neon
arm_neon_sve_bridge
arm_private_fp8
arm_private_neon_types
arm_sme
arm_sve
'

strip_c_comments() {
  # https://stackoverflow.com/a/13062682/1653720
  [ $# -eq 2 ] && arg="$1" || arg=""
  eval file="\$$#"
  sed 's/a/aA/g; s/__/aB/g; s/#/aC/g' "$file" |
    gcc -P -E $arg - |
    sed 's/aC/#/g; s/aB/__/g; s/aA/a/g'
}

# check for new headers
for f in $s/arm_*.h; do
  f=${f##*/}
  f=${f%.h}
  case " $(echo $FILES) " in
    *" $f "*) ;;
    *) die "$s/$f.h needs to be added to FILES" ;;
  esac
done

rm -f $d/*.h

for f in $FILES; do
  cp $s/$f.h $d/$f.internal.h || exit
done

# note `#pragma GCC aarch64 "arm_neon.h"` must not be rewritten
sed -i \
    -e 's/#  *include/#include/' \
    -e '/#include .std/d' \
    -e '/#include/ s![<"]!"third_party/aarch64/!' \
    -e '/#include/ s!\.h[>"]!.internal.h"!' \
    $d/*.h

# gcc considers its own header to be a system header
sed -i \
    -e '/#pragma GCC aarch64/a #pragma GCC diagnostic ignored "-Wmissing-braces"' \
    $d/arm_neon.internal.h

# solve the pedantic gcc linter warning `'vmulxh_f16' is static but used
# in inline function 'vmulxh_laneq_f16' which is not static [-Werror]`
sed -i \
    -e 's/static/extern/g' \
    $d/arm_fp16.internal.h

for f in $d/*.h; do
  strip_c_comments $f >$f.tmp || exit
  mv $f.tmp $f
done

for f in $d/*.h; do
  (
    printf %s\\n '#if defined(__aarch64__) && !(__ASSEMBLER__ + __LINKER__ + 0)'
    cat $f
    printf %s\\n '#endif'
  ) >$f.tmp
  mv $f.tmp $f
done

# everything we include needs to exist
for f in $(sed -n 's!^#include "\(third_party/aarch64/[^"]*\)".*!\1!p' $d/*.h | sort -u); do
  [ -f $f ] || die "missing $f (should it be added to FILES?)"
done

################################################################################
# clang

rm -f $d/clang/*.h
for f in $c/arm_*.h $c/arm64intr.h $c/armintr.h; do
  cp $f $d/clang/ || exit
done
