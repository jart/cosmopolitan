#ifndef COSMOPOLITAN_LIBC_ISYSTEM_ARM_SME_H_
#define COSMOPOLITAN_LIBC_ISYSTEM_ARM_SME_H_
#ifdef __clang__
#include "third_party/aarch64/clang/arm_sme.h"
#else
#include "third_party/aarch64/arm_sme.internal.h"
#endif
#endif /* COSMOPOLITAN_LIBC_ISYSTEM_ARM_SME_H_ */
