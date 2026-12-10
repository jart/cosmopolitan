#!/bin/sh
#
# Upgrades x86 intrinsics headers.
#
#     third_party/intel/upgrade.sh GCC_HEADERS CLANG_HEADERS
#
# Where the arguments are the directories in which the gcc and clang
# builds we're shipping installed their builtin headers, for example:
#
#     .../cosmos/x86_64/lib/gcc/x86_64-linux-cosmo/16.2.0/include
#     .../cosmos/x86_64/lib/clang/23/include
#
# These headers only work with the compiler version they came from. So
# you need to do this at the same time you upgrade cosmocc. If upstream
# has introduced a header that isn't listed here, then this will fail.

s=${1:?need gcc headers directory}
c=${2:?need clang headers directory}
d=third_party/intel

die() {
  printf '%s\n' "$0: $*" >&2
  exit 1
}

[ -f $d/upgrade.sh ] || die "must be run from root of cosmopolitan repo"

FILES='
adxintrin
ammintrin
amxavx512intrin
amxbf16intrin
amxcomplexintrin
amxfp16intrin
amxfp8intrin
amxint8intrin
amxmovrsintrin
amxtf32intrin
amxtileintrin
avx10_2bf16intrin
avx10_2convertintrin
avx10_2copyintrin
avx10_2mediaintrin
avx10_2minmaxintrin
avx10_2satcvtintrin
avx2intrin
avx512bf16intrin
avx512bf16vlintrin
avx512bitalgintrin
avx512bitalgvlintrin
avx512bmmintrin
avx512bmmvlintrin
avx512bwintrin
avx512cdintrin
avx512dqintrin
avx512fintrin
avx512fp16intrin
avx512fp16vlintrin
avx512ifmaintrin
avx512ifmavlintrin
avx512vbmi2intrin
avx512vbmi2vlintrin
avx512vbmiintrin
avx512vbmivlintrin
avx512vlbwintrin
avx512vldqintrin
avx512vlintrin
avx512vnniintrin
avx512vnnivlintrin
avx512vp2intersectintrin
avx512vp2intersectvlintrin
avx512vpopcntdqintrin
avx512vpopcntdqvlintrin
avxifmaintrin
avxintrin
avxneconvertintrin
avxvnniint16intrin
avxvnniint8intrin
avxvnniintrin
bmi2intrin
bmiintrin
bmmintrin
cetintrin
cldemoteintrin
clflushoptintrin
clwbintrin
clzerointrin
cmpccxaddintrin
cpuid
emmintrin
enqcmdintrin
f16cintrin
fma4intrin
fmaintrin
fxsrintrin
gfniintrin
hresetintrin
ia32intrin
immintrin
keylockerintrin
lwpintrin
lzcntintrin
mm3dnow
mm_malloc
mmintrin
movdirintrin
movrsintrin
mwaitintrin
mwaitxintrin
nmmintrin
pconfigintrin
pkuintrin
pmmintrin
popcntintrin
prfchiintrin
prfchwintrin
raointintrin
rdseedintrin
rtmintrin
serializeintrin
sgxintrin
sha512intrin
shaintrin
sm3intrin
sm4intrin
smmintrin
tbmintrin
tmmintrin
tsxldtrkintrin
uintrintrin
usermsrintrin
vaesintrin
vpclmulqdqintrin
waitpkgintrin
wbnoinvdintrin
wmmintrin
x86gprintrin
x86intrin
xmmintrin
xopintrin
xsavecintrin
xsaveintrin
xsaveoptintrin
xsavesintrin
xtestintrin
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
for f in $s/*intrin.h; do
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

sed -i \
    -e 's/#  *include/#include/' \
    -e '/#include .std/d' \
    -e '/#include/ s![<"]!"third_party/intel/!' \
    -e '/#include/ s!\.h[>"]!.internal.h"!' \
    $d/*.h

# the aligned allocator gcc defaults to when cross-compiling clobbers
# memory before the pointer, which means you can't pass it to free().
cat >$d/mm_malloc.internal.h <<'EOF'
#ifndef _MM_MALLOC_H_INCLUDED
#define _MM_MALLOC_H_INCLUDED
#include "libc/mem/mem.h"
#ifndef __cplusplus
extern int posix_memalign (void **, size_t, size_t);
#else
extern "C" int posix_memalign (void **, size_t, size_t);
#endif
static __inline void *
_mm_malloc (size_t __size, size_t __alignment)
{
  void *__ptr;
  if (__alignment == 1)
    return malloc (__size);
  if (__alignment == 2 || (sizeof (void *) == 8 && __alignment == 4))
    __alignment = sizeof (void *);
  if (posix_memalign (&__ptr, __alignment, __size) == 0)
    return __ptr;
  else
    return NULL;
}
static __inline void
_mm_free (void *__ptr)
{
  free (__ptr);
}
#endif
EOF

for f in $d/*.h; do
  strip_c_comments $f >$f.tmp || exit
  mv $f.tmp $f
done

for f in $d/*.h; do
  (
    printf %s\\n '#if defined(__x86_64__) && !(__ASSEMBLER__ + __LINKER__ + 0)'
    cat $f
    printf %s\\n '#endif'
  ) >$f.tmp
  mv $f.tmp $f
done

# everything we include needs to exist
for f in $(sed -n 's!^#include "\(third_party/intel/[^"]*\)".*!\1!p' $d/*.h | sort -u); do
  [ -f $f ] || die "missing $f (should it be added to FILES?)"
done

################################################################################
# clang

rm -f $d/clang/*.h
for f in $c/*intrin.h $c/mm_malloc.h $c/__wmmintrin_*.h; do
  # clang also ships headers here for targets that aren't x86
  case ${f##*/} in
    intrin.h|htm*|s390*|vec*|velintrin.h|wasm*|lsxintrin.h|lasxintrin.h|lasx*|larch*|hvx*|hexagon*|riscv*|sifive*|andes*|opencl*|hlsl*|ppc*|altivec*|ptrauth*|gpu*|spirv*|amdgpu*|nvptx*) ;;
    *) cp $f $d/clang/ || exit ;;
  esac
done
sed -i 's/^\( *# *include\) <\([^>]*\)>/\1 "\2"/' $d/clang/*.h
