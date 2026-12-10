#if defined(__aarch64__) && !(__ASSEMBLER__ + __LINKER__ + 0)
#ifndef _ARM_SME_H_
#define _ARM_SME_H_
#include "third_party/aarch64/arm_sve.internal.h"
#pragma GCC aarch64 "arm_sme.h"
void __arm_za_disable(void) __arm_streaming_compatible;
void *__arm_sc_memcpy(void *, const void *, __SIZE_TYPE__)
  __arm_streaming_compatible;
void *__arm_sc_memmove(void *, const void *, __SIZE_TYPE__)
  __arm_streaming_compatible;
void *__arm_sc_memset(void *, int, __SIZE_TYPE__)
  __arm_streaming_compatible;
void *__arm_sc_memchr(void *, int, __SIZE_TYPE__)
  __arm_streaming_compatible;
#endif
#endif
