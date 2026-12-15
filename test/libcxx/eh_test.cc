// https://github.com/jart/cosmopolitan/issues/1544
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define weak __attribute__((__weak__))

weak extern const unsigned char __eh_frame_hdr_start[];
weak extern const unsigned char __eh_frame_start[], __eh_frame_end[];
weak extern const unsigned char _rodata[];

static int32_t rd32(const unsigned char *p) {
  int32_t x;
  memcpy(&x, p, 4);
  return x;
}

// Does the entry point to an FDE of .eh_frame that starts at the function?
// (FDE: length, CIE pointer, then the start of the function as a 32-bit
// offset from that field, which is how GCC encodes it on x86-64.)
static int entry_is_right(uintptr_t func, uintptr_t fde) {
  if (fde < (uintptr_t)__eh_frame_start || fde + 12 > (uintptr_t)__eh_frame_end)
    return 0;
  const unsigned char *p = (const unsigned char *)fde;
  return rd32(p + 4) != 0 && (uintptr_t)(p + 8) + rd32(p + 8) == func;
}

int main(void) {
  const unsigned char *h = __eh_frame_hdr_start;
  if (!h) {
    puts("no .eh_frame_hdr: link with -Wl,--eh-frame-hdr");
    return 2;
  }
  while ((uintptr_t)h % 4)
    ++h;  // the section is aligned to 4 bytes
  uint32_t count = (uint32_t)rd32(h + 8);
  uint32_t from_hdr = 0, from_rodata = 0;
  for (uint32_t i = 0; i < count; ++i) {
    int32_t func = rd32(h + 12 + 8 * i);
    int32_t fde = rd32(h + 12 + 8 * i + 4);
    from_hdr += entry_is_right((uintptr_t)h + func, (uintptr_t)h + fde);
    from_rodata +=
        entry_is_right((uintptr_t)_rodata + func, (uintptr_t)_rodata + fde);
  }
  // printf("table entries: %u\n", count);
  // printf("right when counted from .eh_frame_hdr: %u\n", from_hdr);
  // printf("right when counted from .rodata:       %u\n", from_rodata);
  return from_hdr == count ? 0 : 1;
}
