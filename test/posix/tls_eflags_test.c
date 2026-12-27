// test that tls code generation preserves eflags
// https://github.com/jart/cosmopolitan/issues/1558

#include <stdint.h>
#include <threads.h>

typedef int (*fn_t)(void *, uint64_t);

typedef struct {
  fn_t fn;
  void *ud;
  int tripped;
} scope_t;

static thread_local scope_t tl;

dontinline void begin(fn_t fn, void *ud) {
  tl.fn = fn;
  tl.ud = fn ? ud : 0;
  tl.tripped = 0;
}

dontinline int tripped(void) {
  return tl.tripped;
}

dontinline int charge(uint64_t units) {
  if (tl.tripped)
    return 1;
  if (!tl.fn || units == 0)
    return 0;
  if (tl.fn(tl.ud, units) != 0) {
    tl.tripped = 1;
    return 1;
  }
  return 0;
}

typedef int (*fn_t)(void *, uint64_t);

static int ret0(void *ud, uint64_t u) {
  (void)ud;
  (void)u;
  return 0;
}

static int ret1(void *ud, uint64_t u) {
  (void)ud;
  (void)u;
  return 1;
}

int main(void) {
  int bad = 0, r;
  begin(ret0, 0);
  r = charge(64);
  bad |= r != 0;
  begin(ret1, 0);
  r = charge(64);
  bad |= r != 1;
  return bad;
}
