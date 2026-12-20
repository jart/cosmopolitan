#ifndef COSMOPOLITAN_LIBC_STR_CLODHASH_H_
#define COSMOPOLITAN_LIBC_STR_CLODHASH_H_
COSMOPOLITAN_C_START_

extern uint64_t (*clodhash)(const char *);
uint64_t clodhash_pure(const char *);

extern uint64_t (*clodhash_bytes)(const void *, size_t);
uint64_t clodhash_bytes_pure(const void *, size_t);

COSMOPOLITAN_C_END_
#endif /* COSMOPOLITAN_LIBC_STR_CLODHASH_H_ */
