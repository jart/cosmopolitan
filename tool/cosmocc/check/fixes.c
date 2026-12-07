// Checks of the fixes of PATCHES.md that a C program can see. Each check
// prints one line, and the exit status is the number of the checks that
// fail. A check that does not apply to the system prints SKIP.
//
//   cosmocc -mcosmo -Os -o fixes.com tool/cosmocc/check/fixes.c
//   ./fixes.com
//
// The long check of C75 runs alone, for 75 minutes:
//
//   ./fixes.com long
#include <cosmo.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "libc/calls/pledge.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/dce.h"
#include "libc/intrin/maps.h"
#include "libc/nt/process.h"

static int failures;

static void Check(const char *what, int ok) {
  printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
  failures += !ok;
}

static void Skip(const char *what, const char *why) {
  printf("SKIP: %s (%s)\n", what, why);
}

static long Millis(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

static long CpuMillis(void) {
  struct rusage ru;
  getrusage(RUSAGE_SELF, &ru);
  return (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000L +
         (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000;
}

static struct sockaddr_in Loopback(void) {
  struct sockaddr_in sa = {0};
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return sa;
}

// A UDP socket on the loopback address, with a port of the system.
static int UdpSocket(struct sockaddr_in *sa) {
  socklen_t n = sizeof(*sa);
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  *sa = Loopback();
  if (fd == -1 || bind(fd, (void *)sa, sizeof(*sa)) || getsockname(fd, (void *)sa, &n)) {
    if (fd != -1) close(fd);
    return -1;
  }
  return fd;
}

// A connected pair of TCP sockets on the loopback address.
static int TcpPair(int fds[2]) {
  struct sockaddr_in sa = Loopback();
  socklen_t n = sizeof(sa);
  int l = socket(AF_INET, SOCK_STREAM, 0);
  fds[0] = fds[1] = -1;
  if (l == -1 || bind(l, (void *)&sa, sizeof(sa)) || listen(l, 1) ||
      getsockname(l, (void *)&sa, &n))
    goto fail;
  fds[0] = socket(AF_INET, SOCK_STREAM, 0);
  if (fds[0] == -1 || connect(fds[0], (void *)&sa, sizeof(sa))) goto fail;
  fds[1] = accept(l, 0, 0);
  if (fds[1] == -1) goto fail;
  close(l);
  return 0;
fail:
  if (l != -1) close(l);
  if (fds[0] != -1) close(fds[0]);
  return -1;
}

// The count of the sockets for the checks of many fds: 150, or less when
// the limit of the fds is low.
static int ManyCount(void) {
  struct rlimit rl;
  int n = 150;
  if (!getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_cur != RLIM_INFINITY &&
      rl.rlim_cur < (rlim_t)n + 32)
    n = rl.rlim_cur > 64 ? rl.rlim_cur - 32 : 32;
  return n;
}

// C61: select() of more than 128 fds. Windows gave E2BIG.
static void CheckSelectMany(void) {
  int n = ManyCount(), fds[150], made = 0, maxfd = -1, rc = -1, ok = 0;
  struct sockaddr_in last;
  if (n <= 128) {
    Skip("C61 select() of more than 128 fds", "the limit of the fds is low");
    return;
  }
  for (; made < n; ++made) {
    if ((fds[made] = UdpSocket(&last)) == -1) break;
    if (fds[made] > maxfd) maxfd = fds[made];
  }
  if (made == n && maxfd < FD_SETSIZE) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    sendto(s, "x", 1, 0, (void *)&last, sizeof(last));
    struct timeval tv = {2, 0};
    fd_set rd;
    FD_ZERO(&rd);
    for (int i = 0; i < n; ++i) FD_SET(fds[i], &rd);
    rc = select(maxfd + 1, &rd, 0, 0, &tv);
    ok = rc == 1 && FD_ISSET(fds[n - 1], &rd);
    close(s);
  }
  printf("  %d sockets, the highest fd %d, select() gives %d (%s)\n", made, maxfd, rc,
         rc == -1 ? strerror(errno) : "no error");
  Check("C61 select() of more than 128 fds finds the one datagram", ok);
  while (made--) close(fds[made]);
}

// C62: poll() of 64 fds or more waits. Windows ended the wait at once and
// used a whole CPU until the timeout.
static void CheckPollWait(void) {
  int n = 70, fds[70], made = 0;
  struct pollfd pfd[70];
  struct sockaddr_in sa;
  for (; made < n; ++made) {
    if ((fds[made] = UdpSocket(&sa)) == -1) break;
    pfd[made].fd = fds[made];
    pfd[made].events = POLLIN;
    pfd[made].revents = 0;
  }
  long t0 = Millis(), c0 = CpuMillis();
  int rc = made == n ? poll(pfd, n, 500) : -1;
  long ms = Millis() - t0, cpu = CpuMillis() - c0;
  printf("  poll() of %d sockets for 500 ms: result %d, %ld ms, %ld ms of CPU\n", made, rc, ms,
         cpu);
  Check("C62 poll() of 70 sockets waits 500 ms with little CPU",
        rc == 0 && ms >= 400 && cpu < 250);
  while (made--) close(fds[made]);
}

// C63: an error or a hangup of a socket shows in writefds, when only
// writefds asks for the socket. Windows gave it only in readfds.
static void CheckSelectReset(void) {
  int p[2], rc = -1;
  if (TcpPair(p)) {
    Check("C63 a reset shows in writefds (no TCP pair)", 0);
    return;
  }
  struct linger lg = {1, 0};
  setsockopt(p[1], SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
  close(p[1]);  // a reset to p[0]
  usleep(100000);
  fd_set wr, rd;
  FD_ZERO(&wr);
  FD_ZERO(&rd);
  FD_SET(p[0], &wr);
  struct timeval tv = {2, 0};
  rc = select(p[0] + 1, &rd, &wr, 0, &tv);
  int in_wr = rc > 0 && FD_ISSET(p[0], &wr), in_rd = rc > 0 && FD_ISSET(p[0], &rd);
  printf("  select() gives %d, writefds %d, readfds %d\n", rc, in_wr, in_rd);
  Check("C63 a reset shows in writefds, and not in readfds that did not ask",
        rc == 1 && in_wr && !in_rd);
  close(p[0]);
}

// C68: rmdir() of a directory with a file fails at once. Windows waited
// about 2 s before it failed.
static void CheckRmdir(void) {
  char dir[64], file[80];
  snprintf(dir, sizeof(dir), "fixes-rmdir.%d", getpid());
  snprintf(file, sizeof(file), "%s/file", dir);
  int ok = !mkdir(dir, 0755);
  int fd = ok ? open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
  ok = ok && fd != -1 && write(fd, "x", 1) == 1 && !close(fd);
  long t0 = Millis();
  int rc = ok ? rmdir(dir) : 0, err = errno;
  long ms = Millis() - t0;
  printf("  rmdir() of a directory with a file: %d (%s) in %ld ms\n", rc, strerror(err), ms);
  int done = !unlink(file) && !rmdir(dir);
  Check("C68 rmdir() of a directory with a file gives ENOTEMPTY in less than 500 ms",
        ok && rc == -1 && (err == ENOTEMPTY || err == EEXIST) && ms < 500 && done);
}

// The result of a child: its exit status, or -1. An alarm ends a child
// that does not end, so that the checks after it run. A child that needs
// more time sets its own alarm.
static int Child(int (*f)(void)) {
  int ws;
  pid_t pid = fork();
  if (!pid) {
    alarm(120);
    _Exit(f());
  }
  if (pid == -1 || waitpid(pid, &ws, 0) != pid || !WIFEXITED(ws)) return -1;
  return WEXITSTATUS(ws);
}

// C47, in a child: 0 when pledge("inet") allows the buffer options and
// still refuses TCP_CONGESTION, 1 when it does not, 2 with no pledge().
static int PledgeChild(void) {
  int fd = socket(AF_INET, SOCK_STREAM, 0), v = 0, ok = fd != -1;
  socklen_t n = sizeof(v);
  struct linger lg = {0, 0};
  socklen_t ln = sizeof(lg);
  char cc[32];
  socklen_t ccn = sizeof(cc);
  __pledge_mode = PLEDGE_PENALTY_RETURN_EPERM;
  if (pledge("stdio inet", 0)) return 2;
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &v, &n);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &v, sizeof(v));
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, &n);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, sizeof(v));
  ok = ok && !getsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, &ln);
  ok = ok && !setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
  ok = ok && !getsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &v, &n);
  ok = ok && getsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, cc, &ccn) == -1 && errno == EPERM;
  return !ok;
}

static void CheckPledge(void) {
  if (!IsLinux()) {
    Skip("C47 pledge(\"inet\") allows the buffer options of a socket", "Linux only");
    return;
  }
  int rc = Child(PledgeChild);
  if (rc == 2) {
    Skip("C47 pledge(\"inet\") allows the buffer options of a socket", "no pledge()");
    return;
  }
  Check("C47 pledge(\"inet\") allows the buffer options of a socket, and not TCP_CONGESTION",
        rc == 0);
}

// C50, in a child: 0 when unveil() controls the removal of files, 1 when
// it does not, 2 with no unveil().
static char g_inside[512], g_outside[512];
static int UnveilChild(void) {
  char a[600], b[600];
  snprintf(a, sizeof(a), "%s/file", g_inside);
  snprintf(b, sizeof(b), "%s/file", g_outside);
  if (unveil(g_inside, "rwc") || unveil(0, 0)) return 2;
  int out = unlink(b), out_err = errno;
  int in = unlink(a);
  return !(out == -1 && out_err == EACCES && in == 0);
}

static void Touch(const char *dir) {
  char f[600];
  snprintf(f, sizeof(f), "%s/file", dir);
  mkdir(dir, 0755);
  close(open(f, O_WRONLY | O_CREAT | O_TRUNC, 0644));
}

static void Remove(const char *dir) {
  char f[600];
  snprintf(f, sizeof(f), "%s/file", dir);
  unlink(f);
  rmdir(dir);
}

static void CheckUnveil(void) {
  if (!IsLinux()) {
    Skip("C50 unveil() controls the removal of files", "Linux only");
    return;
  }
  char cwd[400];
  if (!getcwd(cwd, sizeof(cwd))) cwd[0] = 0;
  snprintf(g_inside, sizeof(g_inside), "%s/fixes-in.%d", cwd, getpid());
  snprintf(g_outside, sizeof(g_outside), "%s/fixes-out.%d", cwd, getpid());
  Touch(g_inside);
  Touch(g_outside);
  int rc = cwd[0] ? Child(UnveilChild) : 2;
  Remove(g_inside);
  Remove(g_outside);
  if (rc == 2) {
    Skip("C50 unveil() controls the removal of files", "no Landlock");
    return;
  }
  Check("C50 unveil() refuses unlink() outside its paths, and allows it with \"c\"", rc == 0);
}

// C69, in a child: 0 when a wait with a deadline that passed ends at
// once with ETIMEDOUT. On macOS, the wait did not end: the relative
// timeout was 0, and ulock_wait() waits forever for a timeout of 0. The
// alarm ends a child that waits.
static struct timespec Past(clockid_t clock) {
  struct timespec ts;
  clock_gettime(clock, &ts);
  ts.tv_sec -= 1;
  return ts;
}

static int DeadlineChild(void) {
  static atomic_int w;
  static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
  static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
  alarm(5);
  struct timespec at = Past(CLOCK_MONOTONIC);
  if (cosmo_futex_wait(&w, 0, PTHREAD_PROCESS_PRIVATE, CLOCK_MONOTONIC, &at) != -ETIMEDOUT)
    return 1;
  at = Past(CLOCK_REALTIME);
  pthread_mutex_lock(&mu);
  int rc = pthread_cond_timedwait(&cv, &mu, &at);
  pthread_mutex_unlock(&mu);
  return rc == ETIMEDOUT ? 0 : 2;
}

static void CheckDeadline(void) {
  long t0 = Millis();
  int rc = Child(DeadlineChild);
  long ms = Millis() - t0;
  printf("  a futex wait and pthread_cond_timedwait() 1 s after the deadline: %d in %ld ms\n", rc, ms);
  Check("C69 a wait with a deadline that passed gives ETIMEDOUT at once", rc == 0 && ms < 2000);
}

// C71, in a child: 0 when two threads that wait on a condition variable,
// one with a deadline and one with no deadline, live through 20 signal
// handlers each. On NetBSD, these waits of nsync use the semaphores of
// the kernel: a handler gave EINTR, and an assert of nsync stopped the
// process. The alarm ends a child that waits.
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static atomic_int g_handled, g_done;

static void OnUsr1(int sig) {
  (void)sig;
  ++g_handled;
}

static void *TimedWaiter(void *arg) {
  struct timespec at;
  (void)arg;
  clock_gettime(CLOCK_REALTIME, &at);
  at.tv_sec += 2;
  pthread_mutex_lock(&g_mu);
  int rc = 0;
  while (!g_done && rc != ETIMEDOUT)
    rc = pthread_cond_timedwait(&g_cv, &g_mu, &at);
  pthread_mutex_unlock(&g_mu);
  return (void *)(intptr_t)(rc == 0 || rc == ETIMEDOUT);
}

static void *Waiter(void *arg) {
  (void)arg;
  pthread_mutex_lock(&g_mu);
  while (!g_done)
    pthread_cond_wait(&g_cv, &g_mu);
  pthread_mutex_unlock(&g_mu);
  return (void *)1;
}

static int SignalChild(void) {
  struct sigaction sa = {.sa_handler = OnUsr1};
  pthread_t t[2];
  void *ok[2];
  alarm(10);
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR1, &sa, 0);
  pthread_create(&t[0], 0, TimedWaiter, 0);
  pthread_create(&t[1], 0, Waiter, 0);
  usleep(100000);
  for (int i = 0; i < 20; i++) {
    pthread_kill(t[0], SIGUSR1);
    pthread_kill(t[1], SIGUSR1);
    usleep(10000);
  }
  pthread_mutex_lock(&g_mu);
  g_done = 1;
  pthread_cond_broadcast(&g_cv);
  pthread_mutex_unlock(&g_mu);
  pthread_join(t[0], &ok[0]);
  pthread_join(t[1], &ok[1]);
  return ok[0] && ok[1] && g_handled > 0 ? 0 : 1;
}

static void CheckSignalWait(void) {
  long t0 = Millis();
  int rc = Child(SignalChild);
  long ms = Millis() - t0;
  printf("  two waits on a condition variable, 20 signal handlers each: %d in %ld ms\n", rc, ms);
  Check("C71 a signal handler does not stop a wait on a condition variable", rc == 0);
}

// C72, in a child: 0 when siglongjmp() to a sigsetjmp() that saved the
// signal mask keeps the registers of the caller, 1 when a register is
// wrong, 2 when the mask did not come back. On aarch64, sigsetjmp() kept
// x19 of the caller in the slot of the mask, and siglongjmp() gave the
// caller the mask in x19.
static sigjmp_buf c72_jb;

static __attribute__((__noinline__)) void Jump72(void) {
  siglongjmp(c72_jb, 1);
}

static long Mix72(long a, long b, long c, long d, long e, long f) {
  return a ^ b * 3 ^ c * 5 ^ d * 7 ^ e * 11 ^ f * 13;
}

// The six values stay in registers that a call keeps.
static __attribute__((__noinline__)) long Keep72(long v) {
  long a = v + 1, b = v * 3, c = v + 5, d = v * 7, e = v + 11, f = v * 13;
  if (!sigsetjmp(c72_jb, 1)) {
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGUSR2);
    sigprocmask(SIG_UNBLOCK, &s, 0);
    Jump72();
  }
  return Mix72(a, b, c, d, e, f);
}

static int JumpChild(void) {
  sigset_t s, now;
  long v = (long)getpid() + 1000;
  sigemptyset(&s);
  sigaddset(&s, SIGUSR2);
  sigprocmask(SIG_BLOCK, &s, 0);
  if (Keep72(v) != Mix72(v + 1, v * 3, v + 5, v * 7, v + 11, v * 13)) return 1;
  sigprocmask(SIG_BLOCK, 0, &now);
  return sigismember(&now, SIGUSR2) ? 0 : 2;
}

static void CheckJump(void) {
  int rc = Child(JumpChild);
  printf("  siglongjmp() to a sigsetjmp() that saved the mask: %d\n", rc);
  Check("C72 siglongjmp() keeps the registers of the caller and the mask", rc == 0);
}

// C73, in a child: 0 when a signal handler gets the thread pointer while
// the interrupted code holds another value in x28, 1 when the handler of
// an asynchronous signal did not run, 2 when the handler of a fault did
// not run. Assembly code of other projects (OpenSSL) uses x28 as a
// register that a call keeps, so it can hold any value at a signal. A
// handler that uses errno then faults, or writes to a wrong place.
static atomic_int c73_async, c73_stop;
static sigjmp_buf c73_jb;

// Puts a bad value in x28 for a short time. With fault, it reads the
// address 0 while x28 has that value.
static __attribute__((__noinline__)) void Garble73(long n, int fault) {
#ifdef __aarch64__
  if (fault) {
    asm volatile("mov\tx9,x28\n\t"
                 "mov\tx28,#16\n\t"
                 "mov\tx10,#0\n\t"
                 "ldr\tx10,[x10]\n\t"
                 "mov\tx28,x9"
                 : : : "x9", "x10", "memory");
  } else {
    asm volatile("mov\tx9,x28\n\t"
                 "mov\tx28,#16\n"
                 "1:\tsubs\t%0,%0,#1\n\t"
                 "b.ne\t1b\n\t"
                 "mov\tx28,x9"
                 : "+r"(n) : : "x9", "cc", "memory");
  }
#else
  if (fault) *(volatile long *)0;
  while (n--) asm volatile("" ::: "memory");
#endif
}

static void OnUsr73(int sig) {
  int e = errno;  // errno is in the thread block
  atomic_fetch_add(&c73_async, 1);
  errno = e;
}

static void OnSegv73(int sig) {
  int e = errno;
  errno = e;
  siglongjmp(c73_jb, 1);
}

static void *Garbler73(void *arg) {
  while (!atomic_load(&c73_stop)) Garble73(100000, 0);
  return 0;
}

static int GarbleChild(void) {
  pthread_t th;
  struct sigaction sa = {.sa_handler = OnUsr73};
  sigaction(SIGUSR1, &sa, 0);
  sa.sa_handler = OnSegv73;
  sigaction(SIGSEGV, &sa, 0);
  if (pthread_create(&th, 0, Garbler73, 0)) return 3;
  long t0 = Millis();
  while (atomic_load(&c73_async) < 200 && Millis() - t0 < 5000) {
    pthread_kill(th, SIGUSR1);
    usleep(1000);
  }
  atomic_store(&c73_stop, 1);
  pthread_join(th, 0);
  if (atomic_load(&c73_async) < 200) return 1;
  if (!sigsetjmp(c73_jb, 1)) {
    Garble73(0, 1);
    return 2;
  }
  return 0;
}

static void CheckGarble(void) {
  int rc = Child(GarbleChild);
  printf("  a signal while x28 holds another value: %d\n", rc);
  Check("C73 a signal handler gets the thread pointer when x28 holds another value", rc == 0);
#ifdef __aarch64__
  // XNU keeps the number of the cpu in tpidr_el0, and malloc() of
  // libSystem reads it. The libc must not write it there.
  if (IsXnu()) {
    long tp;
    asm volatile("mrs\t%0,tpidr_el0\n\thint\t#0x7f" : "=r"(tp));
    printf("  tpidr_el0 at main on XNU: %#lx\n", tp);
    Check("C73 the libc does not write tpidr_el0 on XNU", (unsigned long)tp < 4096);
  }
#endif
}

// C75: on XNU, a wait with no deadline ended with ETIMEDOUT after 71.6
// minutes, and a wait with a later deadline ended at 71.6 minutes too.
// ulock_wait() got the timeout -1u (2^32 - 1 microseconds), and only the
// timeout 0 is no timeout for it. A program that accepts only 0 from
// pthread_cond_wait(), such as the Erlang VM, then calls abort().
//
// The quick check, in a child: 0 when a futex wait and a wait on a
// condition variable, each with a deadline of 2 hours, end at their wake.
// The long check ("fixes.com long") waits longer than the 71.6 minutes.
static atomic_int g_far_word;

static struct timespec After(clockid_t clock, long seconds) {
  struct timespec ts;
  clock_gettime(clock, &ts);
  ts.tv_sec += seconds;
  return ts;
}

static void *FarWaker(void *arg) {
  (void)arg;
  usleep(200000);
  atomic_store(&g_far_word, 1);
  cosmo_futex_wake(&g_far_word, 1, PTHREAD_PROCESS_PRIVATE);
  usleep(200000);
  pthread_mutex_lock(&g_mu);
  g_done = 1;
  pthread_cond_broadcast(&g_cv);
  pthread_mutex_unlock(&g_mu);
  return 0;
}

static int FarDeadlineChild(void) {
  pthread_t th;
  int rc = 0;
  alarm(10);
  struct timespec at = After(CLOCK_MONOTONIC, 7200);
  if (pthread_create(&th, 0, FarWaker, 0)) return 3;
  while (!atomic_load(&g_far_word) && !rc)
    rc = cosmo_futex_wait(&g_far_word, 0, PTHREAD_PROCESS_PRIVATE, CLOCK_MONOTONIC, &at);
  if (rc && rc != -EAGAIN) return 1;
  at = After(CLOCK_REALTIME, 7200);
  rc = 0;
  pthread_mutex_lock(&g_mu);
  while (!g_done && !rc)
    rc = pthread_cond_timedwait(&g_cv, &g_mu, &at);
  pthread_mutex_unlock(&g_mu);
  pthread_join(th, 0);
  return rc ? 2 : 0;
}

static void CheckFarDeadline(void) {
  long t0 = Millis();
  int rc = Child(FarDeadlineChild);
  long ms = Millis() - t0;
  printf("  a futex wait and pthread_cond_timedwait() with a deadline of 2 hours: %d in %ld ms\n", rc, ms);
  Check("C75 a wait with a deadline of 2 hours ends at its wake", rc == 0 && ms < 5000);
}

// The long check of C75, in a child: the count of the waits that fail.
// Each wait starts at the time 0. `part` is the time of the fault (4,295
// seconds), and `margin` is the time between two events after it.
//
// 1. pthread_cond_wait(), sem_wait() and pthread_join() have no deadline.
//    Each of them ends with 0 at its wake, at part + 2 margins.
// 2. pthread_cond_timedwait() with a deadline at part + margin, and no
//    wake, gives ETIMEDOUT at its deadline.
// 3. pthread_cond_timedwait() with a deadline at 2 parts + 3 margins
//    ends with 0 at the wake.
static long g_long_t0, g_long_part, g_long_margin;
static pthread_mutex_t g_long_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_long_cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t g_long_mu2 = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_long_cv2 = PTHREAD_COND_INITIALIZER;
static sem_t g_long_sem;
static atomic_int g_long_done;

struct LongResult {
  int rc, bad;
  long ms;
};

static long LongMillis(void) {
  return Millis() - g_long_t0;
}

// Sleeps until `seconds` after the start, in parts of 10 seconds or less.
static void LongSleepUntil(long seconds) {
  long left;
  while ((left = seconds * 1000 - LongMillis()) > 0)
    usleep(left > 10000 ? 10000000 : left * 1000);
}

// Prints the result of a wait at once, because a fault of another wait
// can stop the child. A wait ends at its event `at`, or a little later
// on a machine with load.
static void LongEnd(const char *what, struct LongResult *r, int want, long at) {
  r->ms = LongMillis();
  r->bad = !(r->rc == want && r->ms >= at * 1000 - 1000 && r->ms < at * 1000 + 30000);
  printf("  %s: %d after %ld ms (%s)\n", what, r->rc, r->ms, r->bad ? "bad" : "good");
}

static long LongDeadline(void) {
  return g_long_part + g_long_margin;
}

static long LongWake(void) {
  return g_long_part + 2 * g_long_margin;
}

static void *LongCond(void *arg) {
  struct LongResult *r = arg;
  pthread_mutex_lock(&g_long_mu);
  while (!g_long_done && !r->rc)
    r->rc = pthread_cond_wait(&g_long_cv, &g_long_mu);
  pthread_mutex_unlock(&g_long_mu);
  LongEnd("pthread_cond_wait()", r, 0, LongWake());
  return 0;
}

static void *LongSem(void *arg) {
  struct LongResult *r = arg;
  r->rc = sem_wait(&g_long_sem) ? errno : 0;
  LongEnd("sem_wait()", r, 0, LongWake());
  return 0;
}

static void *LongTimed(void *arg) {
  struct LongResult *r = arg;
  struct timespec at = After(CLOCK_REALTIME, LongDeadline());
  pthread_mutex_lock(&g_long_mu2);
  while (!r->rc)
    r->rc = pthread_cond_timedwait(&g_long_cv2, &g_long_mu2, &at);
  pthread_mutex_unlock(&g_long_mu2);
  LongEnd("pthread_cond_timedwait() with no wake", r, ETIMEDOUT, LongDeadline());
  return 0;
}

static void *LongTimedWake(void *arg) {
  struct LongResult *r = arg;
  struct timespec at = After(CLOCK_REALTIME, 2 * g_long_part + 3 * g_long_margin);
  pthread_mutex_lock(&g_long_mu);
  while (!g_long_done && !r->rc)
    r->rc = pthread_cond_timedwait(&g_long_cv, &g_long_mu, &at);
  pthread_mutex_unlock(&g_long_mu);
  LongEnd("pthread_cond_timedwait() with a wake", r, 0, LongWake());
  return 0;
}

static void *LongSleeper(void *arg) {
  (void)arg;
  LongSleepUntil(LongWake());
  return 0;
}

static void *LongWaker(void *arg) {
  (void)arg;
  LongSleepUntil(LongWake());
  pthread_mutex_lock(&g_long_mu);
  g_long_done = 1;
  pthread_cond_broadcast(&g_long_cv);
  pthread_mutex_unlock(&g_long_mu);
  sem_post(&g_long_sem);
  return 0;
}

static void *LongProgress(void *arg) {
  (void)arg;
  for (long s = 600; s < LongWake(); s += 600) {
    LongSleepUntil(s);
    printf("  %ld minutes\n", s / 60);
  }
  return 0;
}

static int LongChild(void) {
  enum { COND, SEM, TIMED, WAKE, JOIN, COUNT };
  static struct LongResult r[COUNT];
  pthread_t th[COUNT], waker, progress;
  int bad = 0;
  alarm(LongWake() + 300);
  sem_init(&g_long_sem, 0, 0);
  g_long_t0 = Millis();
  if (pthread_create(&th[COND], 0, LongCond, &r[COND]) ||
      pthread_create(&th[SEM], 0, LongSem, &r[SEM]) ||
      pthread_create(&th[TIMED], 0, LongTimed, &r[TIMED]) ||
      pthread_create(&th[WAKE], 0, LongTimedWake, &r[WAKE]) ||
      pthread_create(&th[JOIN], 0, LongSleeper, 0) ||
      pthread_create(&waker, 0, LongWaker, 0) ||
      pthread_create(&progress, 0, LongProgress, 0))
    return 100;
  r[JOIN].rc = pthread_join(th[JOIN], 0);
  LongEnd("pthread_join()", &r[JOIN], 0, LongWake());
  pthread_join(th[COND], 0);
  pthread_join(th[SEM], 0);
  pthread_join(th[TIMED], 0);
  pthread_join(th[WAKE], 0);
  pthread_join(waker, 0);
  pthread_join(progress, 0);
  for (int i = 0; i < COUNT; i++) bad += r[i].bad;
  return bad;
}

static void CheckLongWait(long part, long margin) {
  g_long_part = part;
  g_long_margin = margin;
  printf("  waits of %ld seconds, with an event each %ld seconds after that\n", part, margin);
  int rc = Child(LongChild);
  printf("  the waits that failed: %d\n", rc);
  Check("C75 a wait of more than 71.6 minutes ends only at its wake or its deadline", rc == 0);
}

// C76: a crash report ends, and threads that crash at the same time end
// the process. On macOS arm64, 30 threads of the Erlang VM called abort()
// at the same time. The process did not end, and it used 1,700% of the
// processors:
//
// - The report runs addr2line for each frame, and then calls wait4(). The
//   Erlang VM ignores SIGCHLD, so the system removes a child at its end.
//   On XNU, a wait4() that waits at that time continues only when the
//   process has no other child, and the VM always has one. The thread
//   with the report waited for good.
// - Only one thread at a time makes a report. Each other thread waited
//   for it in a loop with no pause and no limit.
//
// CrashChild(), in a child: 16 threads call abort() at the same time,
// with the crash reports on. The alarm ends a child that does not end.
//
// 1. CRASH_SLOW: addr2line is a program that does not end. The report
//    waits 5 seconds for it at most.
// 2. CRASH_IGNORE: the program ignores SIGCHLD and has another child,
//    and addr2line ends at once.
// 3. CRASH_FULL: the report goes to a pipe that is full, so the thread
//    that makes the report stops for good. The other threads end the
//    process after 10 seconds.
//
// The report of Windows starts no addr2line, and its log does not go to
// a pipe of the check. Thus Windows runs only the first child.
#define CRASH_THREADS 16
enum { CRASH_SLOW, CRASH_IGNORE, CRASH_FULL };
static pthread_barrier_t g_crash_gate;
static char g_crash_slow[512], g_crash_fast[512];

static void *Crasher(void *arg) {
  (void)arg;
  pthread_barrier_wait(&g_crash_gate);
  abort();
}

static void CrashChild(int mode) {
  pthread_t th;
  int fds[2];
  alarm(60);
  if (mode == CRASH_FULL) {
    // The log of the libc goes to the write end of a pipe that is full.
    // This child keeps the read end open and does not read it.
    char num[16], block[4096] = {0};
    if (pipe(fds)) _Exit(3);
    fcntl(fds[1], F_SETFL, O_NONBLOCK);
    while (write(fds[1], block, sizeof(block)) > 0) {
    }
    while (write(fds[1], block, 1) > 0) {
    }
    fcntl(fds[1], F_SETFL, 0);
    snprintf(num, sizeof(num), "%d", fds[1]);
    setenv("KPRINTF_LOG", num, 1);
  } else {
    // The report of this child goes to no terminal. On Windows, the libc
    // reads KPRINTF_LOG from the environment of the process.
    if (IsWindows()) {
      SetEnvironmentVariable(u"KPRINTF_LOG", u"NUL");
    } else {
      setenv("KPRINTF_LOG", "/dev/null", 1);
    }
    setenv("ADDR2LINE", mode == CRASH_SLOW ? g_crash_slow : g_crash_fast, 1);
  }
  if (mode == CRASH_IGNORE) {
    // The other child lives until this process and each addr2line end:
    // then its read gets the end of the pipe.
    char c;
    if (pipe(fds)) _Exit(3);
    signal(SIGCHLD, SIG_IGN);
    pid_t other = fork();
    if (other == -1) _Exit(3);
    if (!other) {
      close(fds[1]);
      read(fds[0], &c, 1);
      _Exit(0);
    }
    close(fds[0]);
  }
  ShowCrashReports();
  pthread_barrier_init(&g_crash_gate, 0, CRASH_THREADS);
  for (int i = 1; i < CRASH_THREADS; i++)
    if (pthread_create(&th, 0, Crasher, 0)) _Exit(4);
  Crasher(0);
}

struct CrashResult {
  int ws;
  long ms, cpu;
};

static pid_t CrashStart(int mode) {
  pid_t pid = fork();
  if (!pid) {
    CrashChild(mode);
    _Exit(5);
  }
  return pid;
}

// Waits for the `n` children of `pids`, in the order of their ends, so
// each result has the time of its child.
static void CrashEnd(const pid_t *pids, struct CrashResult *r, int n, long t0) {
  int left = 0;
  for (int i = 0; i < n; i++) {
    r[i] = (struct CrashResult){-1, 0, 0};
    left += pids[i] != -1;
  }
  while (left--) {
    int ws;
    struct rusage ru = {0};
    pid_t pid = wait4(-1, &ws, 0, &ru);
    if (pid == -1) break;
    for (int i = 0; i < n; i++) {
      if (pids[i] != pid) continue;
      r[i].ws = ws;
      r[i].ms = Millis() - t0;
      r[i].cpu = (ru.ru_utime.tv_sec + ru.ru_stime.tv_sec) * 1000L +
                 (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1000;
    }
  }
}

// After a report, abort() ends the process with the signal on XNU. On
// the other systems the signal stays blocked, and abort() ends the
// process with the status 128 + SIGABRT.
static int CrashGood(struct CrashResult r) {
  if (r.ws == -1 || r.ms >= 30000 || r.cpu >= 5000) return 0;
  if (WIFSIGNALED(r.ws)) return WTERMSIG(r.ws) == SIGABRT;
  return WIFEXITED(r.ws) && WEXITSTATUS(r.ws) == 128 + SIGABRT;
}

// Makes a program for the variable ADDR2LINE.
static void CrashTool(char *path, size_t size, const char *cwd, const char *name,
                      const char *text) {
  snprintf(path, size, "%s/fixes-%s.%d", cwd, name, getpid());
  FILE *f = fopen(path, "w");
  if (f) {
    fputs(text, f);
    fclose(f);
    chmod(path, 0755);
  }
}

static void CheckCrash(void) {
  char cwd[400];
  const char *ignore_what = "C76 a crash report ends in a program that ignores SIGCHLD and has another child";
  const char *full_what = "C76 threads that crash at the same time end the process when the report stops";
  if (!getcwd(cwd, sizeof(cwd))) {
    Check("C76 threads that crash at the same time end the process (no directory)", 0);
    return;
  }
  CrashTool(g_crash_slow, sizeof(g_crash_slow), cwd, "slow", "#!/bin/sh\nexec sleep 120\n");
  CrashTool(g_crash_fast, sizeof(g_crash_fast), cwd, "fast", "#!/bin/sh\nexit 1\n");
  long t0 = Millis();
  pid_t pids[3];
  struct CrashResult r[3];
  pids[CRASH_SLOW] = CrashStart(CRASH_SLOW);
  pids[CRASH_IGNORE] = IsWindows() ? -1 : CrashStart(CRASH_IGNORE);
  pids[CRASH_FULL] = IsWindows() ? -1 : CrashStart(CRASH_FULL);
  CrashEnd(pids, r, 3, t0);
  struct CrashResult a = r[CRASH_SLOW], b = r[CRASH_IGNORE], c = r[CRASH_FULL];
  unlink(g_crash_slow);
  unlink(g_crash_fast);
  printf("  16 threads call abort(), and addr2line does not end: status %#x in %ld ms, %ld ms of CPU\n",
         a.ws, a.ms, a.cpu);
  Check("C76 threads that crash at the same time end the process", CrashGood(a));
  if (IsWindows()) {
    Skip(ignore_what, "not on Windows");
    Skip(full_what, "not on Windows");
    return;
  }
  printf("  16 threads call abort(), SIGCHLD is ignored, and another child lives: status %#x in %ld ms, %ld ms of CPU\n",
         b.ws, b.ms, b.cpu);
  Check(ignore_what, CrashGood(b));
  printf("  16 threads call abort(), and the report stops at a full pipe: status %#x in %ld ms, %ld ms of CPU\n",
         c.ws, c.ms, c.cpu);
  Check(full_what, CrashGood(c));
}

// C45. The libc of the official cosmocc does not have this function:
// with that libc, the weak name is null, and the check fails.
struct AddrSize __get_main_stack_from(uintptr_t, uintptr_t, size_t, uintptr_t,
                                      size_t);
#pragma weak __get_main_stack_from

// C45: Rosetta can put the vdso below the main stack, in the estimate of
// the stack (RLIMIT_STACK, not more than 1 TiB). Then the estimate starts
// at the end of the vdso. Before the fix, the bottom was the sum of the
// old bottom and the address of the vdso, and the size wrapped around.
static void CheckMainStackVdso(void) {
  const char *what = "C45 the estimate of the main stack starts above a vdso below the stack";
  uintptr_t top = 0x7ffffffff000, start = 0x7fffffffe000;
  uintptr_t vdso = top - (64ul << 20);
  size_t size = 1ul << 40;
  if (!__get_main_stack_from) {
    Check(what, 0);
    return;
  }
  struct AddrSize s = __get_main_stack_from(start, top, size, vdso, 8192);
  Check(what, (uintptr_t)s.addr == vdso + 8192 && s.size == top - (vdso + 8192));
}

// 1 when cosmo_stack_alloc() uses slackmap() for a stack of this size:
// on Linux, when the stack is not larger than RLIMIT_STACK.
static int UsesSlackmap(size_t stacksize) {
  struct rlimit rl;
  if (!IsLinux() || getrlimit(RLIMIT_STACK, &rl)) return 0;
  return stacksize <= (rl.rlim_cur & -(size_t)getpagesize());
}

static int Overlaps(char *a, size_t n, char *b, size_t m) {
  return a < b + m && b < a + n;
}

// C45, in a child: a map that cosmo does not track is where slackmap()
// looks first. The kernel must refuse the guard page of the stack there,
// and the map must keep each page and its data. A lost page stops the
// child with SIGSEGV. 0: pass, 1: fail, 2: the map is not possible.
static int FlixmapChild(void) {
  size_t page = getpagesize(), stacksize = 65536, guardsize = page;
  size_t need = guardsize + stacksize, lost = 0;
  void *v;
  cosmo_stack_clear();
  char *want = __maps.guard.addr - need;
  char *other = __sys_mmap(want, need, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS | 0x100000, -1, 0, 0);
  if (other != want) return 2;
  memset(other, 7, need);
  if (cosmo_stack_alloc(&stacksize, &guardsize, &v)) return 1;
  char *stack = v;
  for (size_t i = 0; i < need; i += page)
    if (other[i] != 7) ++lost;
  if (lost || Overlaps(stack - guardsize, guardsize + stacksize, other, need)) return 1;
  if (cosmo_stack_free(stack, stacksize, guardsize)) return 1;
  cosmo_stack_clear();
  return other[0] != 7;
}

// C45, in a child: a map in the estimate of the main stack, and a map
// below the guard region of the main stack (as the program image). The
// stack must not cover the map below: at the free of the stack, munmap()
// of the region removes it. 0: pass, 1: fail, 2: the maps are not
// possible.
static int StackOverlapChild(void) {
  size_t size = 65536, stacksize = 2 * 1024 * 1024, guardsize = getpagesize();
  void *v;
  cosmo_stack_clear();
  char *want_inside = __maps.stack.addr + size;
  char *inside = mmap(want_inside, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (inside != want_inside) return 2;
  char *want_below = __maps.guard.addr - 2 * size;
  char *below = mmap(want_below, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (below != want_below) return 2;
  memset(below, 7, size);
  if (cosmo_stack_alloc(&stacksize, &guardsize, &v)) return 1;
  char *stack = v;
  if (Overlaps(stack - guardsize, guardsize + stacksize, below, size) ||
      Overlaps(stack - guardsize, guardsize + stacksize, inside, size))
    return 1;
  if (cosmo_stack_free(stack, stacksize, guardsize)) return 1;
  cosmo_stack_clear();
  return below[0] != 7;
}

static void CheckStackMaps(void) {
  const char *keep = "C45 the stack of a thread does not unmap a map that cosmo does not track";
  const char *cover = "C45 the stack of a thread does not cover the maps below a map in the main stack";
  if (!UsesSlackmap(2 * 1024 * 1024)) {
    Skip(keep, "Linux only, with RLIMIT_STACK of 2 MiB or more");
    Skip(cover, "Linux only, with RLIMIT_STACK of 2 MiB or more");
    return;
  }
  int rc = Child(FlixmapChild);
  if (rc == 2)
    Skip(keep, "the map is not possible");
  else
    Check(keep, rc == 0);
  rc = Child(StackOverlapChild);
  if (rc == 2)
    Skip(cover, "the maps are not possible");
  else
    Check(cover, rc == 0);
}

int main(int argc, char *argv[]) {
  setvbuf(stdout, 0, _IONBF, 0);
  if (argc > 1 && !strcmp(argv[1], "long")) {
    // The long check of C75: 75 minutes. The arguments PART and MARGIN,
    // in seconds, make a short run that checks the check.
    CheckLongWait(argc > 2 ? atol(argv[2]) : 4295, argc > 3 ? atol(argv[3]) : 55);
    printf("%s\n", failures ? "the long check failed" : "the long check passed");
    return failures;
  }
  CheckSelectMany();
  CheckPollWait();
  CheckSelectReset();
  CheckRmdir();
  CheckPledge();
  CheckUnveil();
  CheckDeadline();
  CheckSignalWait();
  CheckJump();
  CheckGarble();
  CheckFarDeadline();
  CheckCrash();
  CheckMainStackVdso();
  CheckStackMaps();
  printf("%s\n", failures ? "some checks failed" : "all checks passed");
  return failures;
}
