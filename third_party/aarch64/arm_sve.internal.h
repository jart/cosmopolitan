#if defined(__aarch64__) && !(__ASSEMBLER__ + __LINKER__ + 0)
#ifndef _ARM_SVE_H_
#define _ARM_SVE_H_
#include "third_party/aarch64/arm_private_fp8.internal.h"
#include "third_party/aarch64/arm_private_neon_types.internal.h"
#include "third_party/aarch64/arm_bf16.internal.h"
#pragma GCC aarch64 "arm_sve.h"
#endif
#endif
