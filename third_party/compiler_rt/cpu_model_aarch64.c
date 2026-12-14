//===-- cpu_model/aarch64.c - Support for __cpu_model builtin  ----*- C -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file is based on LLVM's lib/Support/Host.cpp.
//  It implements __aarch64_cpu_features for AArch64.
//
//  Cosmopolitan Libc changes: this is a port of the upstream getauxval()
//  implementation. It works on every operating system cosmo supports for
//  aarch64, since on XNU, the ape-m1.c loader synthesizes Linux-style
//  AT_HWCAP and AT_HWCAP2 values from the hw.optional.arm.FEAT_xxx sysctls.
//  The __aarch64_have_lse_atomics variable is defined by libc/intrin/armlse.c
//
//===----------------------------------------------------------------------===//

__static_yoink("huge_compiler_rt_license");

#include "libc/intrin/getauxval.h"
#include "libc/sysv/consts/auxv.h"
#ifdef __aarch64__

typedef struct __ifunc_arg_t {
  unsigned long _size;
  unsigned long _hwcap;
  unsigned long _hwcap2;
} __ifunc_arg_t;

// Architecture features used
// in Function Multi Versioning
struct {
  unsigned long long features;
  // As features grows new fields could be added
} __aarch64_cpu_features __attribute__((visibility("hidden"), nocommon));

// clang-format off
#include "third_party/compiler_rt/AArch64CPUFeatures.inc"
#include "third_party/compiler_rt/aarch64-hwcap.inc"
#include "third_party/compiler_rt/aarch64-fmv-hwcap.inc"
// clang-format on

void __init_cpu_features_resolver(unsigned long hwcap,
                                  const __ifunc_arg_t *arg) {
  if (__atomic_load_n(&__aarch64_cpu_features.features, __ATOMIC_RELAXED))
    return;
  __init_cpu_features_constructor(hwcap, arg);
}

__attribute__((__constructor__(90))) void __init_cpu_features(void) {
  // CPU features already initialized.
  if (__atomic_load_n(&__aarch64_cpu_features.features, __ATOMIC_RELAXED))
    return;

  unsigned long hwcap = __getauxval(AT_HWCAP).value;
  unsigned long hwcap2 = __getauxval(AT_HWCAP2).value;

  __ifunc_arg_t arg;
  arg._size = sizeof(__ifunc_arg_t);
  arg._hwcap = hwcap;
  arg._hwcap2 = hwcap2;
  __init_cpu_features_constructor(hwcap | _IFUNC_ARG_HWCAP, &arg);
}

#endif /* __aarch64__ */
