#ifndef COSMOPOLITAN_LIBC_ISYSTEM_ARM_NEON_SVE_BRIDGE_H_
#define COSMOPOLITAN_LIBC_ISYSTEM_ARM_NEON_SVE_BRIDGE_H_
#ifdef __clang__
#include "third_party/aarch64/clang/arm_neon_sve_bridge.h"
#else
#include "third_party/aarch64/arm_neon_sve_bridge.internal.h"
#endif
#endif /* COSMOPOLITAN_LIBC_ISYSTEM_ARM_NEON_SVE_BRIDGE_H_ */
