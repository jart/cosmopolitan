// Copyright 2026 Justin Alexander Roberts Tunney
//
// Permission to use, copy, modify, and/or distribute this software for
// any purpose with or without fee is hereby granted, provided that the
// above copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
// WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
// AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
// DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR
// PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
// TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
// PERFORMANCE OF THIS SOFTWARE.

#include "libc/calls/calls.h"
#include "libc/calls/struct/stat.h"
#include "libc/calls/struct/timespec.h"
#include "libc/cosmo.h"
#include "libc/cosmotime.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/fmt/wintime.internal.h"
#include "libc/intrin/bsr.h"
#include "libc/limits.h"
#include "libc/macros.h"
#include "libc/mem/alg.h"
#include "libc/mem/mem.h"
#include "libc/runtime/runtime.h"
#include "libc/serialize.h"
#include "libc/stdio/stdio.h"
#include "libc/stdio/sysparam.h"
#include "libc/str/str.h"
#include "libc/str/tab.h"
#include "libc/sysv/consts/at.h"
#include "libc/sysv/consts/o.h"
#include "libc/sysv/consts/s.h"
#include "libc/sysv/consts/utime.h"
#include "libc/thread/thread.h"
#include "libc/time.h"
#include "libc/zip.h"
#include "net/http/escape.h"
#include "third_party/getopt/getopt.internal.h"
#include "third_party/zlib/zlib.h"

static const char *const help = "\
Copyright 2026 Justin Alexander Roberts Tunney - ISC license\n\
Cosmopolitan's multithreaded unzip command. Usage:\n\
fasterunzip [FLAGS...] ARCHIVE [ASSET...]\n\
  -j    remove directory components from extracted assets\n\
  -D    skip timestamp restoration on directories\n\
  -DD   skip timestamp restoration on dirs/files\n\
  -a    auto-convert line endings of text files\n\
  -K    preserve setuid/setgid/sticky bits\n\
  -aa   always auto-convert line endings\n\
  -f    freshen existing files on disk\n\
  -h    show this help information\n\
  -v    increase verbosity\n\
\n";

#define CHUNK       65536
#define MAX_THREADS 8

// strong encryption, masked headers, patched data, encryption
#define UNSUPPORTED_GFLAGS (0x2000 | 0x0040 | 0x0020 | 0x0001)

#define kZipSignatureMagic 0x05054b50

enum Newlines {
  NL_BINARY,
  NL_UNIX,
  NL_DOS,
};

struct Job {
  char *name;            // sanitized output path
  const char *zpath;     // path of zip archive
  const uint8_t *cfile;  // central directory entry
  int64_t offset;        // local file header offset
  int64_t limit;         // asset content must end before here
  int64_t csize;         // compressed size
  int64_t usize;         // uncompressed size
  int method;
  int mode;
  bool skip;
};

struct Jobs {
  size_t n, c;
  struct Job **p;
};

struct Cdir {
  bool is64;
  int64_t count;
  int64_t offset;
  int64_t size;
  uint8_t *data;
};

// tracks file being created by thread, so it's deleted if we die
struct Slot {
  pthread_mutex_t mu;
  const char *partial;
};

struct Desire {
  char *name;
  bool found;
};

struct Desires {
  int n, c;
  struct Desire *p;
};

int zfd;
char *prog;
bool junkit;
bool freshen;
bool funbits;
int verbosity;
int autolines;
int skiptimes;

size_t nextfile;
struct Jobs dirs;
struct Jobs files;
struct Jobs links;
struct Desires desires;
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
struct Slot slots[1 + MAX_THREADS] = {
    [0 ... MAX_THREADS] = {PTHREAD_MUTEX_INITIALIZER},
};

// prevents other threads from doing things and deletes incomplete files
// this must not be called by a thread that's holding one of our mutexes
void Abandon(void) {
  pthread_mutex_lock(&lock);
  for (int i = 0; i < ARRAYLEN(slots); ++i) {
    pthread_mutex_lock(&slots[i].mu);
    if (slots[i].partial)
      unlink(slots[i].partial);
  }
}

[[noreturn]] void Die(const char *thing, const char *reason) {
  Abandon();
  fputs(thing, stderr);
  fputs(": fatal error: ", stderr);
  fputs(reason, stderr);
  fputs("\n", stderr);
  exit(1);
}

[[noreturn]] void DieAsset(const struct Job *job, const char *reason) {
  Abandon();
  fputs(job->zpath, stderr);
  fputs(": ", stderr);
  fputs(job->name, stderr);
  fputs(": fatal error: ", stderr);
  fputs(reason, stderr);
  fputs("\n", stderr);
  exit(1);
}

[[noreturn]] void DieSys(const char *thing) {
  int err = errno;
  Abandon();
  errno = err;
  perror(thing);
  exit(1);
}

[[noreturn]] void DieOom(void) {
  Die(prog, "out of memory");
}

void *Malloc(size_t n) {
  void *p;
  if (!(p = malloc(n)))
    DieOom();
  return p;
}

char *StrDup(const char *s) {
  char *p;
  if (!(p = strdup(s)))
    DieOom();
  return p;
}

void *Calloc(size_t n, size_t z) {
  void *p;
  if (!(p = calloc(n, z)))
    DieOom();
  return p;
}

void *Realloc(void *p, size_t n) {
  if (!(p = realloc(p, n)))
    DieOom();
  return p;
}

char *StrCat(const char *a, const char *b) {
  char *p;
  size_t n, m;
  n = strlen(a);
  m = strlen(b);
  p = Malloc(n + m + 1);
  if (n)
    memcpy(p, a, n);
  memcpy(p + n, b, m + 1);
  return p;
}

void AddDesire(char *name) {
  if (desires.n == desires.c) {
    desires.c += 1;
    desires.c += desires.c >> 1;
    desires.p = Realloc(desires.p, desires.c * sizeof(*desires.p));
  }
  desires.p[desires.n].name = name;
  desires.p[desires.n].found = false;
  desires.n += 1;
}

bool IsDesired(char *name) {
  if (!desires.n)
    return true;
  char *nam2 = StrCat(name, "/");
  for (int i = 0; i < desires.n; ++i) {
    if (!strcmp(name, desires.p[i].name) ||  //
        !strcmp(nam2, desires.p[i].name)) {
      desires.p[i].found = true;
      free(nam2);
      return true;
    }
  }
  free(nam2);
  return false;
}

int GetGmtOffset(int64_t t) {
  struct tm tm;
  localtime_r(&t, &tm);
  return tm.tm_gmtoff;
}

// returns local timezone offset for legacy dos timestamps
int GetDosGmtOffset(const uint8_t *cfile) {
  return GetGmtOffset(DosDateTimeToUnix(ZIP_CFILE_LASTMODIFIEDDATE(cfile),
                                        ZIP_CFILE_LASTMODIFIEDTIME(cfile)));
}

void CopyTimestamps(const char *path, const uint8_t *cfile) {
  struct timespec ts[2];
  GetZipCfileTimestamps(cfile, &ts[1], &ts[0], 0, GetDosGmtOffset(cfile));
  if (!ts[0].tv_sec && !ts[0].tv_nsec)
    ts[0].tv_nsec = UTIME_OMIT;
  if (!ts[1].tv_sec && !ts[1].tv_nsec)
    ts[1].tv_nsec = UTIME_OMIT;
  if (utimensat(AT_FDCWD, path, ts, AT_SYMLINK_NOFOLLOW))
    DieSys(path);
}

bool IsNewerThan(const char *path, const uint8_t *cfile) {
  struct stat st;
  struct timespec mtim;
  GetZipCfileTimestamps(cfile, &mtim, 0, 0, GetDosGmtOffset(cfile));
  if (fstatat(AT_FDCWD, path, &st, AT_SYMLINK_NOFOLLOW)) {
    if (errno == ENOENT)
      return true;
    DieSys(path);
  }
  return timespec_cmp(mtim, st.st_mtim) > 0;
}

void FixSlashes(char *s) {
  for (; *s; ++s)
    if (*s == '\\')
      *s = '/';
}

// returns true if path stays beneath current directory
bool IsSafePath(const char *p) {
  if (!*p)
    return false;
  for (;;) {
    size_t n = strcspn(p, "/");
    if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.'))
      return false;
    // avoid drive letters, alternate streams, and trailing characters
    // that get silently removed
    if (IsWindows() &&
        (memchr(p, ':', n) || p[n - 1] == '.' || p[n - 1] == ' '))
      return false;
    p += n;
    if (!*p || !*++p)
      return true;
  }
}

// returns true if asset name should be interpreted as utf-8
bool IsNameUtf8(const uint8_t *cfile, const char *name, int namesize) {
  if (ZIP_CFILE_GENERALFLAG(cfile) & kZipGflagUtf8)
    return true;
  // unix tools often don't bother setting the flag
  return (ZIP_CFILE_FILEATTRCOMPAT(cfile) == kZipOsUnix ||
          ZIP_CFILE_FILEATTRCOMPAT(cfile) == kZipOsOsxdarwin) &&
         isutf8(name, namesize);
}

char *GetZipName(const char *path, const uint8_t *cfile) {
  char *u8str;
  const char *name = ZIP_CFILE_NAME(cfile);
  int namesize = ZIP_CFILE_NAMESIZE(cfile);
  if (memchr(name, 0, namesize))
    Die(path, "archive contains asset name with nul character");
  if (IsNameUtf8(cfile, name, namesize)) {
    if (!isutf8(name, namesize))
      Die(path, "archive contains invalid utf8 asset name");
    u8str = Malloc(namesize + 1);
    memcpy(u8str, name, namesize);
    u8str[namesize] = 0;
    // visualization may introduce backslashes so fix slashes first
    FixSlashes(u8str);
    // we don't support the infozip flag for allowing control codes (-^)
    // because cosmopolitan openat / mkdirat wouldn't allow that anyway.
    char *safestr;
    if (!(safestr = VisualizeControlCodes(u8str, namesize, 0)))
      DieOom();
    free(u8str);
    u8str = safestr;
  } else {
    u8str = Malloc(namesize * 3 + 4);
    int j = 0;
    for (int i = 0; i < namesize; ++i) {
      uint32_t w = tpenc(kCp437[name[i] & 255]);
      WRITE32LE(u8str + j, w);
      j += bsr(w) >> 3;
      j += 1;
    }
    u8str[j] = 0;
    FixSlashes(u8str);
  }
  if (!IsSafePath(u8str))
    Die(u8str, "archive contains unsafe or denormalized path");
  return u8str;
}

int ConvertLinesToUnix(int *t, uint8_t *inout, int size) {
  int i, j;
  for (i = j = 0; i < size; ++i) {
    switch (*t) {
      case 0:
        if (inout[i] == '\r') {
          inout[j++] = '\n';
          *t = 1;
        } else {
          inout[j++] = inout[i];
        }
        break;
      case 1:
        if (inout[i] == '\n') {
          *t = 0;
        } else if (inout[i] == '\r') {
          inout[j++] = '\n';
        } else {
          inout[j++] = inout[i];
          *t = 0;
        }
        break;
      default:
        abort();
    }
  }
  return j;
}

int ConvertLinesToDos(int *t, uint8_t *out, const uint8_t *in, int size) {
  int i, j;
  for (i = j = 0; i < size; ++i) {
    switch (*t) {
      case 0:
        if (in[i] == '\r') {
          out[j++] = '\r';
          out[j++] = '\n';
          *t = 1;
        } else if (in[i] == '\n') {
          out[j++] = '\r';
          out[j++] = '\n';
        } else {
          out[j++] = in[i];
        }
        break;
      case 1:
        if (in[i] == '\n') {
          *t = 0;
        } else if (in[i] == '\r') {
          out[j++] = '\r';
          out[j++] = '\n';
        } else {
          out[j++] = in[i];
          *t = 0;
        }
        break;
      default:
        abort();
    }
  }
  return j;
}

void PreadFully(const char *zpath, void *buf, int64_t size, int64_t offset) {
  ssize_t rc;
  for (int64_t i = 0; i < size; i += rc) {
    if ((rc = pread(zfd, (char *)buf + i, size - i, offset + i)) == -1)
      DieSys(zpath);
    if (!rc)
      Die(zpath, "unexpected end of archive");
  }
}

// receives asset content, checking it as it goes
struct Sink {
  struct Job *job;
  const char *path;   // where fd is located
  int fd;             // used if mem is null
  char *mem;          // has job->usize bytes, if non-null
  enum Newlines nl;   // only applies to fd
  int state;          // for newline conversion
  uint8_t *winchunk;  // for NL_DOS
  int64_t total;      // bytes before newline conversion
  uint32_t crc;       // crc32 before newline conversion
};

void Emit(struct Sink *sink, uint8_t *data, int n) {
  if (n > sink->job->usize - sink->total)
    DieAsset(sink->job, "asset is larger than its declared size");
  sink->crc = crc32(sink->crc, data, n);
  if (sink->mem) {
    memcpy(sink->mem + sink->total, data, n);
    sink->total += n;
    return;
  }
  sink->total += n;
  int outlength;
  uint8_t *outbytes;
  switch (sink->nl) {
    case NL_BINARY:
      outlength = n;
      outbytes = data;
      break;
    case NL_UNIX:
      outlength = ConvertLinesToUnix(&sink->state, data, n);
      outbytes = data;
      break;
    case NL_DOS:
      outlength = ConvertLinesToDos(&sink->state, sink->winchunk, data, n);
      outbytes = sink->winchunk;
      break;
    default:
      abort();
  }
  ssize_t rc;
  for (int i = 0; i < outlength; i += rc) {
    if ((rc = write(sink->fd, outbytes + i, outlength - i)) == -1)
      DieSys(sink->path);
    if (!rc)
      Die(sink->path, "write failed to make progress");
  }
}

// validates local file header and returns offset of asset content
int64_t GetDataOffset(struct Job *job) {
  uint8_t lfile[kZipLfileHdrMinSize];
  PreadFully(job->zpath, lfile, kZipLfileHdrMinSize, job->offset);
  if (ZIP_LFILE_MAGIC(lfile) != kZipLfileHdrMagic)
    DieAsset(job, "corrupted local file header magic");
  if (ZIP_LFILE_GENERALFLAG(lfile) & UNSUPPORTED_GFLAGS)
    DieAsset(job, "encrypted or patched assets aren't supported");
  if (ZIP_LFILE_COMPRESSIONMETHOD(lfile) != job->method)
    DieAsset(job, "local header disagrees on compression method");
  // if names differ, then we might be about to extract the wrong data
  int namesize = ZIP_CFILE_NAMESIZE(job->cfile);
  if (ZIP_LFILE_NAMESIZE(lfile) != namesize)
    DieAsset(job, "local header disagrees on asset name");
  char *name = Malloc(namesize);
  PreadFully(job->zpath, name, namesize, job->offset + kZipLfileHdrMinSize);
  if (memcmp(name, ZIP_CFILE_NAME(job->cfile), namesize))
    DieAsset(job, "local header disagrees on asset name");
  free(name);
  int64_t offset = job->offset + ZIP_LFILE_HDRSIZE(lfile);
  if (offset > job->limit || job->csize > job->limit - offset)
    DieAsset(job, "asset content overlaps central directory");
  return offset;
}

// reads and verifies entire asset, or dies
void ReadAsset(struct Sink *sink) {
  struct Job *job = sink->job;
  int64_t offset = GetDataOffset(job);
  uint8_t *in = Malloc(CHUNK);
  if (sink->nl == NL_DOS && !sink->mem)
    sink->winchunk = Malloc(CHUNK * 2);
  if (job->method == kZipCompressionNone) {
    int n;
    for (int64_t i = 0; i < job->csize; i += n) {
      n = MIN(CHUNK, job->csize - i);
      PreadFully(job->zpath, in, n, offset + i);
      Emit(sink, in, n);
    }
  } else if (job->csize || job->usize) {
    int ret;
    int64_t i = 0;
    z_stream strm = {0};
    uint8_t *out = Malloc(CHUNK);
    if (inflateInit2(&strm, -MAX_WBITS) != Z_OK)
      DieOom();
    do {
      if (!strm.avail_in && i < job->csize) {
        int n = MIN(CHUNK, job->csize - i);
        PreadFully(job->zpath, in, n, offset + i);
        strm.next_in = in;
        strm.avail_in = n;
        i += n;
      }
      strm.next_out = out;
      strm.avail_out = CHUNK;
      // this returns z_buf_error if we run out of input. it's important
      // to not stop earlier, since there could still be pending output.
      ret = inflate(&strm, Z_NO_FLUSH);
      if (ret == Z_MEM_ERROR)
        DieOom();
      if (ret == Z_BUF_ERROR)
        DieAsset(job, "compressed data is truncated");
      if (ret != Z_OK && ret != Z_STREAM_END)
        DieAsset(job, "compressed data is corrupted");
      Emit(sink, out, CHUNK - strm.avail_out);
    } while (ret != Z_STREAM_END);
    if (strm.avail_in || i < job->csize)
      DieAsset(job, "compressed data has trailing garbage");
    inflateEnd(&strm);
    free(out);
  }
  free(sink->winchunk);
  free(in);
  if (sink->total != job->usize)
    DieAsset(job, "asset is smaller than its declared size");
  if (sink->crc != ZIP_CFILE_CRC32(job->cfile))
    DieAsset(job, "asset has bad crc32 checksum");
}

// returns true if asset should be extracted
bool ShouldExtract(struct Job *job) {
  if (!freshen)
    return true;
  struct stat st;
  if (lstat(job->name, &st)) {
    if (errno == ENOENT)
      return true;
    DieSys(job->name);
  }
  if ((st.st_mode & S_IFMT) != (job->mode & S_IFMT)) {
    // a symlink may be replaced by a file. rename() replaces the link
    // itself rather than writing through it, so this is safe.
    if (S_ISLNK(st.st_mode) && S_ISREG(job->mode))
      return true;
    Die(job->name, "already exists as a different type of file");
  }
  return IsNewerThan(job->name, job->cfile);
}

// returns path where we should create asset
//
// when freshening, the existing file isn't touched until its
// replacement has been fully written and verified.
char *GetOutputPath(struct Job *job) {
  char suffix[40];
  if (!freshen)
    return StrDup(job->name);
  snprintf(suffix, sizeof(suffix), ".fasterunzip.%d", getpid());
  return StrCat(job->name, suffix);
}

// atomically creates file and registers it for deletion on failure
int CreatePartial(struct Slot *slot, struct Job *job, const char *path,
                  const char *target) {
  int rc, err;
  pthread_mutex_lock(&slot->mu);
  if (target) {
    rc = symlink(target, path);
  } else {
    // o_excl ensures we never delete a file we didn't create
    rc = open(path, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_NOCTTY,
              job->mode & 0777);
  }
  err = errno;
  if (rc != -1)
    slot->partial = path;
  pthread_mutex_unlock(&slot->mu);
  if (rc == -1) {
    errno = err;
    DieSys(path);
  }
  return rc;
}

// moves file to its final destination once it's known to be good
void FinishPartial(struct Slot *slot, struct Job *job, char *path) {
  int rc = 0, err;
  if (skiptimes < 2)
    CopyTimestamps(path, job->cfile);
  pthread_mutex_lock(&slot->mu);
  if (freshen)
    rc = rename(path, job->name);
  err = errno;
  if (!rc)
    slot->partial = 0;
  pthread_mutex_unlock(&slot->mu);
  if (rc) {
    errno = err;
    DieSys(job->name);
  }
  free(path);
}

void LogAsset(struct Job *job) {
  if (verbosity) {
    flockfile(stderr);
    fputs_unlocked(job->name, stderr);
    fputs_unlocked("\n", stderr);
    funlockfile(stderr);
  }
}

void ExtractFile(struct Slot *slot, struct Job *job) {
  if (!ShouldExtract(job))
    return;
  LogAsset(job);
  struct Sink sink = {.job = job};
  if (autolines > 1 ||
      (autolines && (ZIP_CFILE_INTERNALATTRIBUTES(job->cfile) & kZipIattrText)))
    sink.nl = IsWindows() ? NL_DOS : NL_UNIX;
  char *path = GetOutputPath(job);
  sink.path = path;
  sink.fd = CreatePartial(slot, job, path, 0);
  ReadAsset(&sink);
  if (funbits && (job->mode & 07000))
    if (fchmod(sink.fd, job->mode & 07777))
      DieSys(path);
  if (close(sink.fd))
    DieSys(path);
  FinishPartial(slot, job, path);
}

void ExtractLink(struct Slot *slot, struct Job *job) {
  if (!ShouldExtract(job))
    return;
  LogAsset(job);
  struct Sink sink = {.job = job};
  if (!job->usize)
    DieAsset(job, "symlink is empty");
  if (job->usize >= PATH_MAX)
    DieAsset(job, "symlink is too long");
  sink.mem = Malloc(job->usize + 1);
  ReadAsset(&sink);
  sink.mem[job->usize] = 0;
  if (strlen(sink.mem) != job->usize)
    DieAsset(job, "symlink contains nul character");
  char *path = GetOutputPath(job);
  CreatePartial(slot, job, path, sink.mem);
  FinishPartial(slot, job, path);
  free(sink.mem);
}

void *Worker(void *arg) {
  struct Slot *slot = arg;
  for (;;) {
    struct Job *job = 0;
    pthread_mutex_lock(&lock);
    if (nextfile < files.n)
      job = files.p[nextfile++];
    pthread_mutex_unlock(&lock);
    if (!job)
      return 0;
    ExtractFile(slot, job);
  }
}

// creates directory and its parents, without following symlinks
void MakeDirs(const char *path) {
  struct stat st;
  char *buf = StrDup(path);
  for (char *p = buf;; ++p) {
    if (*p && *p != '/')
      continue;
    char c = *p;
    *p = 0;
    if (lstat(buf, &st)) {
      if (errno != ENOENT)
        DieSys(buf);
      if (mkdir(buf, 0755))
        DieSys(buf);
    } else if (S_ISLNK(st.st_mode)) {
      Die(buf, "refusing to extract through symbolic link");
    } else if (!S_ISDIR(st.st_mode)) {
      Die(buf, "already exists as non-directory");
    }
    if (!(*p = c))
      break;
  }
  free(buf);
}

void MakeParents(const char *path) {
  static char *last;
  const char *slash = strrchr(path, '/');
  if (!slash)
    return;
  char *dir = StrDup(path);
  dir[slash - path] = 0;
  if (last && !strcmp(dir, last)) {
    free(dir);
    return;
  }
  MakeDirs(dir);
  free(last);
  last = dir;
}

// finds and loads central directory
void LoadCdir(const char *zpath, struct Cdir *cd) {
  int64_t zsize;
  if ((zsize = lseek(zfd, 0, SEEK_END)) == -1)
    DieSys(zpath);

  // search backwards for end-of-central-directory (eocd) record, which
  // may be followed by a comment of up to 65535 bytes.
  int64_t amt = MIN(zsize, kZipCdirHdrMinSize + 65535);
  int64_t off = zsize - amt;
  uint8_t *tail = Malloc(amt);
  PreadFully(zpath, tail, amt, off);
  int64_t i;
  for (i = amt - kZipCdirHdrMinSize; i >= 0; --i)
    if (ZIP_READ32(tail + i) == kZipCdirHdrMagic &&
        i + ZIP_CDIR_HDRSIZE(tail + i) <= amt)
      break;
  if (i < 0)
    Die(zpath, "not a zip archive, or it's been truncated");
  const uint8_t *eocd = tail + i;
  int64_t eocd_offset = off + i;

  // the zip64 locator, if it exists, comes immediately before the eocd
  bool is64 = false;
  uint8_t loc[kZipCdir64LocatorSize];
  if (eocd_offset >= kZipCdir64LocatorSize) {
    PreadFully(zpath, loc, sizeof(loc), eocd_offset - sizeof(loc));
    is64 = ZIP_LOCATE64_MAGIC(loc) == kZipCdir64LocatorMagic;
  }

  int64_t limit;
  if (is64) {
    uint8_t z64[kZipCdir64HdrMinSize];
    limit = ZIP_LOCATE64_OFFSET(loc);
    if (limit < 0 ||
        limit > eocd_offset - kZipCdir64LocatorSize - kZipCdir64HdrMinSize)
      Die(zpath, "corrupted zip64 locator");
    PreadFully(zpath, z64, sizeof(z64), limit);
    if (ZIP_CDIR64_MAGIC(z64) != kZipCdir64HdrMagic)
      Die(zpath, "corrupted zip64 end of central directory");
    cd->count = ZIP_CDIR64_RECORDS(z64);
    cd->offset = ZIP_CDIR64_OFFSET(z64);
    cd->size = ZIP_CDIR64_SIZE(z64);
    if (ZIP_CDIR64_DISK(z64) || ZIP_CDIR64_STARTINGDISK(z64) ||
        ZIP_CDIR64_RECORDSONDISK(z64) != cd->count)
      Die(zpath, "multi-part archives aren't supported");
    // legacy fields should be saturated, truncated, or the same
    if ((ZIP_CDIR_RECORDS(eocd) != 0xffff &&
         ZIP_CDIR_RECORDS(eocd) != (cd->count & 0xffff)) ||
        (ZIP_CDIR_SIZE(eocd) != 0xffffffffu &&
         ZIP_CDIR_SIZE(eocd) != (cd->size & 0xffffffffu)) ||
        (ZIP_CDIR_OFFSET(eocd) != 0xffffffffu &&
         ZIP_CDIR_OFFSET(eocd) != (cd->offset & 0xffffffffu)))
      Die(zpath, "zip64 and legacy central directories disagree");
  } else {
    limit = eocd_offset;
    cd->count = ZIP_CDIR_RECORDS(eocd);
    cd->offset = ZIP_CDIR_OFFSET(eocd);
    cd->size = ZIP_CDIR_SIZE(eocd);
    if (ZIP_CDIR_DISK(eocd) || ZIP_CDIR_STARTINGDISK(eocd) ||
        ZIP_CDIR_RECORDSONDISK(eocd) != cd->count)
      Die(zpath, "multi-part archives aren't supported");
    if (cd->offset == 0xffffffffu || cd->size == 0xffffffffu)
      Die(zpath, "zip64 end of central directory is missing");
  }
  cd->is64 = is64;
  if (cd->count < 0 || cd->offset < 0 || cd->size < 0 || cd->offset > limit ||
      cd->size > limit - cd->offset)
    Die(zpath, "central directory is out of bounds");
  free(tail);

  // the padding ensures malformed extra fields can't cause overreads
  cd->data = Calloc(cd->size + 256, 1);
  PreadFully(zpath, cd->data, cd->size, cd->offset);
}

void AddJob(struct Jobs *jobs, struct Job *job) {
  if (jobs->n == jobs->c) {
    jobs->c += 16;
    jobs->c += jobs->c >> 1;
    jobs->p = Realloc(jobs->p, jobs->c * sizeof(*jobs->p));
  }
  jobs->p[jobs->n++] = job;
}

int GetMode(const uint8_t *cfile, bool isdir) {
  int mode;
  if (ZIP_CFILE_FILEATTRCOMPAT(cfile) == kZipOsOsxdarwin) {
    mode = ZIP_CFILE_EXTERNALATTRIBUTES(cfile) >> 16;
  } else {
    mode = GetZipCfileMode(cfile);
  }
  if (!mode)
    mode = isdir ? 0755 : 0644;  // creator didn't specify
  if (isdir)
    return S_IFDIR | (mode & 07777);
  if (!(mode & S_IFMT))
    mode |= S_IFREG;
  return mode;
}

// validates central directory entry and schedules its extraction
void PlanJob(const char *zpath, const uint8_t *cfile, int64_t limit) {
  char *name = GetZipName(zpath, cfile);
  if (!IsDesired(name)) {
    free(name);
    return;
  }
  struct Job *job = Calloc(1, sizeof(struct Job));
  bool slash = endswith(name, "/");
  job->zpath = zpath;
  job->cfile = cfile;
  job->name = name;
  job->limit = limit;
  job->mode = GetMode(cfile, slash || S_ISDIR(GetZipCfileMode(cfile)));
  if (slash)
    name[strlen(name) - 1] = 0;

  // check for things we don't support
  if (ZIP_CFILE_GENERALFLAG(cfile) & UNSUPPORTED_GFLAGS)
    DieAsset(job, "encrypted or patched assets aren't supported");
  if (!S_ISREG(job->mode) && !S_ISLNK(job->mode) && !S_ISDIR(job->mode))
    DieAsset(job, "unsupported file type");
  job->method = ZIP_CFILE_COMPRESSIONMETHOD(cfile);
  if (job->method != kZipCompressionNone &&
      job->method != kZipCompressionDeflate)
    DieAsset(job, "unsupported compression method");

  // check sizes and offsets
  if ((job->csize = GetZipCfileCompressedSize(cfile)) < 0)
    DieAsset(job, "bad compressed size");
  if ((job->usize = GetZipCfileUncompressedSize(cfile)) < 0)
    DieAsset(job, "bad uncompressed size");
  if (job->method == kZipCompressionNone && job->csize != job->usize)
    DieAsset(job, "compressed and uncompressed sizes not same");
  if ((job->offset = GetZipCfileOffset(cfile)) < 0 ||
      job->offset > limit - kZipLfileHdrMinSize ||
      job->csize > limit - kZipLfileHdrMinSize - job->offset)
    DieAsset(job, "asset is out of bounds");

  if (S_ISDIR(job->mode)) {
    if (job->usize)
      DieAsset(job, "directory has content");
    if (!junkit) {
      job->skip = freshen && !IsNewerThan(job->name, cfile);
      AddJob(&dirs, job);
    }
    return;
  }
  if (junkit) {
    char *base = strrchr(job->name, '/');
    if (base)
      job->name = base + 1;
  }
  AddJob(S_ISLNK(job->mode) ? &links : &files, job);
}

int CompareNames(const char *a, const char *b) {
  // o_excl catches this for us, except when we're replacing files
  if (freshen && (IsWindows() || IsXnu()))
    return strcasecmp(a, b);
  return strcmp(a, b);
}

int CompareJobs(const void *a, const void *b) {
  return CompareNames((*(struct Job **)a)->name, (*(struct Job **)b)->name);
}

void CheckForDuplicates(void) {
  struct Jobs all = {0};
  struct Jobs *lists[] = {&files, &links, &dirs};
  for (int i = 0; i < ARRAYLEN(lists); ++i)
    for (size_t j = 0; j < lists[i]->n; ++j)
      AddJob(&all, lists[i]->p[j]);
  if (all.n)
    qsort(all.p, all.n, sizeof(*all.p), CompareJobs);
  for (size_t i = 1; i < all.n; ++i)
    if (!CompareJobs(&all.p[i - 1], &all.p[i]) &&
        !(S_ISDIR(all.p[i - 1]->mode) && S_ISDIR(all.p[i]->mode)))
      DieAsset(all.p[i], "multiple assets have this name");
  free(all.p);
}

void Unzip(const char *zpath) {
  if ((zfd = open(zpath, O_RDONLY)) == -1)
    DieSys(zpath);

  // validate all the metadata before touching the filesystem
  struct Cdir cd = {0};
  LoadCdir(zpath, &cd);
  int64_t got = 0;
  for (int64_t i = 0; i < cd.size; ++got) {
    const uint8_t *cfile = cd.data + i;
    if (cd.size - i >= 4 && ZIP_READ32(cfile) == kZipSignatureMagic)
      break;
    if (cd.size - i < kZipCfileHdrMinSize ||
        ZIP_CFILE_MAGIC(cfile) != kZipCfileHdrMagic ||
        ZIP_CFILE_HDRSIZE(cfile) > cd.size - i)
      Die(zpath, "corrupted zip central directory entry");
    PlanJob(zpath, cfile, cd.offset);
    i += ZIP_CFILE_HDRSIZE(cfile);
  }
  // some tools let the legacy 16-bit counter wrap around
  if ((cd.is64 ? got : got & 0xffff) != cd.count)
    Die(zpath, "central directory has wrong number of entries");
  CheckForDuplicates();

  // create all directories before anything else and create symlinks after
  // everything else. that way it's not possible for an archive to create
  // a symlink, and then trick us into writing to wherever it points.
  for (size_t i = 0; i < dirs.n; ++i)
    MakeDirs(dirs.p[i]->name);
  for (size_t i = 0; i < files.n; ++i)
    MakeParents(files.p[i]->name);
  for (size_t i = 0; i < links.n; ++i)
    MakeParents(links.p[i]->name);

  // launch threads
  //
  // on a linux system with a 96 core threadripper and an nvme m.2
  // stick, eight was the optimal number of threads. anything more
  // caused too much contention inside the kernel to do much help.
  int err;
  int cpu_count = cosmo_cpu_count();
  int thread_count = MIN(files.n, MAX(MIN(cpu_count, MAX_THREADS), 0));
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 65536 - getpagesize());
  pthread_attr_setguardsize(&attr, getpagesize());
  bool te[MAX_THREADS] = {0};
  pthread_t th[MAX_THREADS];
  for (int i = 0; i < thread_count; ++i)
    if (!pthread_create(&th[i], &attr, Worker, &slots[1 + i]))
      te[i] = true;
  Worker(&slots[0]);
  for (int i = 0; i < thread_count; ++i)
    if (te[i])
      if ((err = pthread_join(th[i], 0)))
        Die("pthread_join", strerror(err));
  pthread_attr_destroy(&attr);

  // create symlinks
  for (size_t i = 0; i < links.n; ++i)
    ExtractLink(&slots[0], links.p[i]);

  // adjust directory mode and timestamps, children first
  if (dirs.n)
    qsort(dirs.p, dirs.n, sizeof(*dirs.p), CompareJobs);
  for (size_t i = dirs.n; i--;) {
    struct Job *job = dirs.p[i];
    if (job->skip)
      continue;
    if (chmod(job->name, job->mode & (funbits ? 07777 : 0777)))
      DieSys(job->name);
    if (skiptimes < 1)
      CopyTimestamps(job->name, job->cfile);
  }

  // cleanup
  close(zfd);
}

int main(int argc, char *argv[]) {

  // get prog
  prog = argv[0];
  if (!prog)
    prog = "fasterunzip";

  // get flags
  int opt;
  while ((opt = getopt(argc, argv, "afhjvDK")) != -1) {
    switch (opt) {
      case 'a':
        ++autolines;
        break;
      case 'j':
        junkit = true;
        break;
      case 'K':
        funbits = true;
        break;
      case 'f':
        freshen = true;
        break;
      case 'D':
        ++skiptimes;
        break;
      case 'v':
        ++verbosity;
        break;
      case 'h':
        fputs(help, stdout);
        exit(0);
      default:
        fputs(help, stderr);
        exit(1);
    }
  }

  // get archive argument
  if (optind == argc)
    Die(prog, "missing archive argument");
  char *archive = argv[optind++];

  // get optional list of desired names to extract
  for (int i = optind; i < argc; ++i)
    AddDesire(argv[i]);

  // unzip archive
  Unzip(archive);

  // make sure desires were satisfied
  if (desires.n)
    for (int i = 0; i < desires.n; ++i)
      if (!desires.p[i].found)
        Die(desires.p[i].name, "asset not found in zip archive");
}
