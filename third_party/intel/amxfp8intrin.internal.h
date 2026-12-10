#if defined(__x86_64__) && !(__ASSEMBLER__ + __LINKER__ + 0)
#if !defined _IMMINTRIN_H_INCLUDED
#error "Never use <amxfp8intrin.h> directly; include <immintrin.h> instead."
#endif
#ifndef _AMXFP8INTRIN_H_INCLUDED
#define _AMXFP8INTRIN_H_INCLUDED
#if defined(__x86_64__)
#define _tile_dpbf8ps_internal(dst,src1,src2) __asm__ volatile ("{tdpbf8ps\t%%tmm%c[_src2], %%tmm%c[_src1], %%tmm%c[_dst]		    |tdpbf8ps\ttmm%c[_dst], tmm%c[_src1], tmm%c[_src2]}" :: [_dst]"i"(dst), [_src1]"i"(src1), [_src2]"i"(src2))
#define _tile_dpbhf8ps_internal(dst,src1,src2) __asm__ volatile ("{tdpbhf8ps\t%%tmm%c[_src2], %%tmm%c[_src1], %%tmm%c[_dst]		    |tdpbhf8ps\ttmm%c[_dst], tmm%c[_src1], tmm%c[_src2]}" :: [_dst]"i"(dst), [_src1]"i"(src1), [_src2]"i"(src2))
#define _tile_dphbf8ps_internal(dst,src1,src2) __asm__ volatile ("{tdphbf8ps\t%%tmm%c[_src2], %%tmm%c[_src1], %%tmm%c[_dst]		    |tdphbf8ps\ttmm%c[_dst], tmm%c[_src1], tmm%c[_src2]}" :: [_dst]"i"(dst), [_src1]"i"(src1), [_src2]"i"(src2))
#define _tile_dphf8ps_internal(dst,src1,src2) __asm__ volatile ("{tdphf8ps\t%%tmm%c[_src2], %%tmm%c[_src1], %%tmm%c[_dst]		    |tdphf8ps\ttmm%c[_dst], tmm%c[_src1], tmm%c[_src2]}" :: [_dst]"i"(dst), [_src1]"i"(src1), [_src2]"i"(src2))
#define _tile_dpbf8ps(dst,src1,src2) _tile_dpbf8ps_internal (dst,src1,src2)
#define _tile_dpbhf8ps(dst,src1,src2) _tile_dpbhf8ps_internal (dst,src1,src2)
#define _tile_dphbf8ps(dst,src1,src2) _tile_dphbf8ps_internal (dst,src1,src2)
#define _tile_dphf8ps(dst,src1,src2) _tile_dphf8ps_internal (dst,src1,src2)
#endif
#ifdef __DISABLE_AMX_FP8__
#undef __DISABLE_AMX_FP8__
#pragma GCC pop_options
#endif
#endif
#endif
