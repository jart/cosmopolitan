#ifndef COSMOPOLITAN_LIBC_SYSV_CONSTS_MAP_INTERNAL_H_
#define COSMOPOLITAN_LIBC_SYSV_CONSTS_MAP_INTERNAL_H_
#if !(__ASSEMBLER__ + __LINKER__ + 0)
COSMOPOLITAN_C_START_

#define MAP_FILE_LINUX            MAP_FILE
#define MAP_SHARED_LINUX          MAP_SHARED
#define MAP_PRIVATE_LINUX         MAP_PRIVATE
#define MAP_SHARED_VALIDATE_LINUX MAP_SHARED_VALIDATE
#define MAP_TYPE_LINUX            MAP_TYPE
#define MAP_FIXED_LINUX           MAP_FIXED
#define MAP_ANONYMOUS_LINUX       MAP_ANONYMOUS
#define MAP_32BIT_LINUX           MAP_32BIT
#define MAP_CONCEAL_LINUX         MAP_CONCEAL
#define MAP_NOSYNC_LINUX          MAP_NOSYNC
#define MAP_JIT_LINUX             MAP_JIT
#define MAP_DENYWRITE_LINUX       MAP_DENYWRITE
#define MAP_EXECUTABLE_LINUX      MAP_EXECUTABLE
#define MAP_LOCKED_LINUX          MAP_LOCKED
#define MAP_NORESERVE_LINUX       MAP_NORESERVE
#define MAP_POPULATE_LINUX        MAP_POPULATE
#define MAP_NONBLOCK_LINUX        MAP_NONBLOCK
#define MAP_HUGETLB_LINUX         MAP_HUGETLB
#define MAP_SYNC_LINUX            MAP_SYNC
#define MAP_FIXED_NOREPLACE_LINUX MAP_FIXED_NOREPLACE
#define MAP_NOCACHE_LINUX         MAP_NOCACHE
#define MAP_NOEXTEND_LINUX        MAP_NOEXTEND
#define MAP_INHERIT_LINUX         MAP_INHERIT
#define MAP_HASSEMAPHORE_LINUX    MAP_HASSEMAPHORE
#define MAP_ANON_LINUX            MAP_ANON
#define MAP_NOCORE_LINUX          MAP_NOCORE
/*      MAP_GROWSDOWN_LINUX       MAP_GROWSDOWN */ /* linux, unused */
/*      MAP_STACK_LINUX           MAP_STACK */     /* linux, unused */

#undef MAP_FILE
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_SHARED_VALIDATE
/* #undef MAP_TYPE */ /* no MAP_TYPE.S */
#undef MAP_FIXED
#undef MAP_ANONYMOUS
#undef MAP_32BIT
#undef MAP_CONCEAL
#undef MAP_NOSYNC
#undef MAP_JIT
#undef MAP_DENYWRITE
#undef MAP_EXECUTABLE
#undef MAP_LOCKED
#undef MAP_NORESERVE
#undef MAP_POPULATE
#undef MAP_NONBLOCK
#undef MAP_HUGETLB
#undef MAP_SYNC
#undef MAP_FIXED_NOREPLACE
#undef MAP_NOCACHE
#undef MAP_NOEXTEND
#undef MAP_INHERIT
#undef MAP_HASSEMAPHORE
#undef MAP_ANON
#undef MAP_NOCORE
/*  #undef MAP_GROWSDOWN */ /* linux, unused */
/*  #undef MAP_STACK */     /* linux, unused */

extern const int MAP_32BIT;
extern const int MAP_ANON;
extern const int MAP_ANONYMOUS;
extern const int MAP_CONCEAL;
extern const int MAP_DENYWRITE;
extern const int MAP_EXECUTABLE;
extern const int MAP_FILE;
extern const int MAP_FIXED;
extern const int MAP_FIXED_NOREPLACE;
extern const int MAP_HASSEMAPHORE;
extern const int MAP_HUGETLB;
extern const int MAP_INHERIT;
extern const int MAP_JIT;
extern const int MAP_LOCKED;
extern const int MAP_NOCACHE;
extern const int MAP_NOEXTEND;
extern const int MAP_NONBLOCK;
extern const int MAP_NORESERVE;
extern const int MAP_NOSYNC;
extern const int MAP_SYNC;
extern const int MAP_POPULATE;
extern const int MAP_PRIVATE;
extern const int MAP_SHARED;
extern const int MAP_SHARED_VALIDATE;

COSMOPOLITAN_C_END_
#endif /* !(__ASSEMBLER__ + __LINKER__ + 0) */

#endif /* COSMOPOLITAN_LIBC_SYSV_CONSTS_MAP_INTERNAL_H_ */
