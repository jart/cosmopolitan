#if defined(__x86_64__) && !(__ASSEMBLER__ + __LINKER__ + 0)
#ifndef _IMMINTRIN_H_INCLUDED
#error "Never use <amxmovrsintrin.h> directly; include <immintrin.h> instead."
#endif
#ifndef _AMX_MOVRSINTRIN_H_INCLUDED
#define _AMX_MOVRSINTRIN_H_INCLUDED
#if defined(__x86_64__)
#if !defined(__AMX_MOVRS__)
#pragma GCC push_options
#pragma GCC target("amx-movrs")
#define __DISABLE_AMX_MOVRS__
#endif
#define _tile_loaddrs_internal(tdst, base, stride) __asm__ volatile ("{tileloaddrs\t(%0,%1,1), %%tmm%c[_tdst]				    |tileloaddrs\ttmm%c[_tdst], [%0+%1*1]}" :: "r" ((const void*) (base)), "r" ((__PTRDIFF_TYPE__) (stride)), [_tdst]"i"(tdst))
#define _tile_loaddrst1_internal(tdst, base, stride) __asm__ volatile ("{tileloaddrst1\t(%0,%1,1), %%tmm%c[_tdst]				    |tileloaddrst1\ttmm%c[_tdst], [%0+%1*1]}" :: "r" ((const void*) (base)), "r" ((__PTRDIFF_TYPE__) (stride)), [_tdst]"i"(tdst))
#define _tile_loaddrs(tdst, base, stride) _tile_loaddrs_internal(tdst, base, stride)
#define _tile_loaddrst1(tdst, base, stride) _tile_loaddrst1_internal(tdst, base, stride)
#ifdef __DISABLE_AMX_MOVRS__
#undef __DISABLE_AMX_MOVRS__
#pragma GCC pop_options
#endif
#endif
#endif
#endif
