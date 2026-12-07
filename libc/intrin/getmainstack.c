/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2023 Justine Alexandra Roberts Tunney                              │
│                                                                              │
│ Permission to use, copy, modify, and/or distribute this software for         │
│ any purpose with or without fee is hereby granted, provided that the         │
│ above copyright notice and this permission notice appear in all copies.      │
│                                                                              │
│ THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL                │
│ WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED                │
│ WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE             │
│ AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL         │
│ DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR        │
│ PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER               │
│ TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR             │
│ PERFORMANCE OF THIS SOFTWARE.                                                │
╚─────────────────────────────────────────────────────────────────────────────*/
#include "libc/calls/struct/rlimit.h"
#include "libc/elf/def.h"
#include "libc/elf/struct/ehdr.h"
#include "libc/elf/struct/phdr.h"
#include "libc/intrin/getauxval.h"
#include "libc/intrin/maps.h"
#include "libc/intrin/rlimit.h"
#include "libc/macros.h"
#include "libc/runtime/runtime.h"
#include "libc/stdio/sysparam.h"
#include "libc/sysv/consts/auxv.h"

// Hack for guessing boundaries of _start()'s stack
//
// Every UNIX system in our support vector creates arg blocks like:
//
//     <HIGHEST-STACK-ADDRESS>
//     last environ string
//     ...
//     first environ string
//     ...
//     auxiliary value pointers
//     environ pointers
//     argument pointers
//     argument count
//     --- %rsp _start()
//     ...
//     ...
//     ... program's stack
//     ...
//     ...
//     <LOWEST-STACK-ADDRESS>
//
// The region of memory between highest and lowest can be computed
// across all supported platforms ±1 page accuracy as the distance
// between the last character of the last environ variable rounded
// up to the microprocessor page size (this computes the top addr)
// and the bottom is computed by subtracting RLIMIT_STACK rlim_cur
// It's simple but gets tricky if we consider environ can be empty
//
// This code always guesses correctly on Windows because WinMain()
// is written to allocate a stack ourself. Local testing on Linux,
// XNU, FreeBSD, OpenBSD, and NetBSD says that accuracy is ±1 page
// and that error rate applies to both beginning and end addresses

static char *__get_last(char **list) {
  char *res = 0;
  for (int i = 0; list[i]; ++i) {
    res = list[i];
  }
  return res;
}

static int __get_length(const char *s) {
  int n = 0;
  while (*s++)
    ++n;
  return n;
}

static uintptr_t __get_main_top(int pagesz) {
  uintptr_t top;
  const char *s;
  if ((s = __get_last(__envp)) || (s = __get_last(__argv))) {
    top = (uintptr_t)s + __get_length(s);
  } else {
    unsigned long *xp = __auxv;
    while (*xp)
      xp += 2;
    top = (uintptr_t)xp;
  }
  return ROUNDUP(top, pagesz);
}

static size_t __get_stack_size(int pagesz, uintptr_t start, uintptr_t top) {
  size_t stacksz = __rlimit_stack_get().rlim_cur;
  stacksz = MIN(stacksz, 1024ul * 1024 * 1024 * 1024);
  return MAX(ROUNDDOWN(stacksz, pagesz), ROUNDUP(top - start, pagesz));
}

// Returns the size of the vdso at the address `vdso`: the end of its
// last PT_LOAD segment, rounded up to a page. Returns two pages if the
// ELF header is not valid.
static size_t __get_vdso_size(uintptr_t vdso, int pagesz) {
  const Elf64_Ehdr *ehdr = (const Elf64_Ehdr *)vdso;
  size_t size = pagesz * 2;
  if (ehdr->e_ident[EI_MAG0] != ELFMAG0 || ehdr->e_ident[EI_MAG1] != ELFMAG1 ||
      ehdr->e_ident[EI_MAG2] != ELFMAG2 || ehdr->e_ident[EI_MAG3] != ELFMAG3 ||
      ehdr->e_ident[EI_CLASS] != ELFCLASS64 || !ehdr->e_phnum)
    return size;
  const Elf64_Phdr *phdr = (const Elf64_Phdr *)(vdso + ehdr->e_phoff);
  uintptr_t base = -1;
  size_t end = 0;
  for (int i = 0; i < ehdr->e_phnum; ++i) {
    if (phdr[i].p_type != PT_LOAD)
      continue;
    if (base == (uintptr_t)-1)
      base = phdr[i].p_vaddr - phdr[i].p_offset;
    end = MAX(end, phdr[i].p_vaddr - base + phdr[i].p_memsz);
  }
  // a vdso is small. a size that is not small comes from a bad header.
  if (end && end <= 1024 * 1024)
    size = MAX(size, ROUNDUP(end, pagesz));
  return size;
}

/**
 * Returns the boundaries of the main thread stack from its estimate.
 *
 * The estimate is the `size` bytes below `top`. `start` is the address
 * of `__argv`. The vdso is at `vdso` (zero if there is none), and has
 * `vdsosize` bytes. The stack does not include the vdso.
 */
struct AddrSize __get_main_stack_from(uintptr_t start, uintptr_t top,
                                      size_t size, uintptr_t vdso,
                                      size_t vdsosize) {
  uintptr_t bot = top - size;
  if (vdso) {
    if (vdso > start && vdso < top) {
      top = vdso;
    } else if (vdso < start && vdso >= bot) {
      // the vdso is below the stack, in the estimate (rosetta can put it
      // there). the stack starts at the end of the vdso.
      bot = MIN(vdso + vdsosize, start);
    }
  }
  return (struct AddrSize){(char *)bot, top - bot};
}

/**
 * Returns approximate boundaries of main thread stack.
 *
 * This function works on every OS except Windows.
 */
struct AddrSize __get_main_stack(void) {
  int pagesz = __pagesize;
  uintptr_t start = (uintptr_t)__argv;
  uintptr_t top = __get_main_top(pagesz);
  size_t size = __get_stack_size(pagesz, start, top);
  uintptr_t vdso = 0;
  size_t vdsosize = 0;
  struct AuxiliaryValue avdso = __getauxval(AT_SYSINFO_EHDR);
  if (avdso.isfound && avdso.value) {
    vdso = avdso.value;
    vdsosize = __get_vdso_size(vdso, pagesz);
  }
  return __get_main_stack_from(start, top, size, vdso, vdsosize);
}
