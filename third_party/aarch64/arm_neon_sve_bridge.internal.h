#if defined(__aarch64__) && !(__ASSEMBLER__ + __LINKER__ + 0)
#ifndef _ARM_NEON_SVE_BRIDGE_H_
#define _ARM_NEON_SVE_BRIDGE_H_
#include "third_party/aarch64/arm_neon.internal.h"
#include "third_party/aarch64/arm_sve.internal.h"
#pragma GCC aarch64 "arm_neon_sve_bridge.h"
#endif
#endif
