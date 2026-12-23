/** @file
 *  /init of the BootHookApp payload: a freestanding, statically linked AArch64
 *  program that talks to the kernel with raw syscalls only. It loads every
 *  module in /kmod the way KernelSU's ksuinit loads its LKM: with /proc
 *  mounted, each undefined symbol of the module is looked up in /proc/kallsyms
 *  and written into the module as an absolute symbol, so the kernel has
 *  nothing left to resolve against its export table; the vermagic is replaced
 *  with the running kernel's own; and the patched copy goes in through
 *  init_module(). Then the original init, which the payload has moved to
 *  /init.real, runs.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BH_PATH_KMODS
#define BH_PATH_KMODS     "/kmod"
#endif
#ifndef BH_PATH_INIT_REAL
#define BH_PATH_INIT_REAL "/init.real"
#endif
/* The parameters of kernelsu.ko: the file ksud's boot-patch writes, "key=value"
 * pairs separated by spaces. */
#ifndef BH_KSU_CONFIG
#define BH_KSU_CONFIG     "/ksu_config"
#endif
#ifndef BH_OTA_CONFIG
#define BH_OTA_CONFIG     "/ksuota_config"
#endif

#ifndef BH_LOG_PREFIX
#define BH_LOG_PREFIX     "boothook: "
#endif

typedef unsigned long  u64;
typedef long           s64;

#define NULL ((void *)0)

/* asm-generic/unistd.h */
#define __NR_faccessat     48
#define __NR_ioctl         29
#define __NR_mknodat       33
#define __NR_mkdirat       34
#define __NR_unlinkat      35
#define __NR_symlinkat     36
#define __NR_umount2       39
#define __NR_openat        56
#define __NR_close         57
#define __NR_getdents64    61
#define __NR_lseek         62
#define __NR_read          63
#define __NR_write         64
#define __NR_fstat         80
#define __NR_nanosleep     101
#define __NR_init_module   105
#define __NR_reboot        142
#define __NR_prctl         167
#define __NR_munmap        215
#define __NR_mmap          222
#define __NR_execve        221
#define __NR_exit          93
#define __NR_move_mount    429
#define __NR_fsopen        430
#define __NR_fsconfig      431
#define __NR_fsmount       432

#define AT_FDCWD       (-100L)
#define O_RDONLY       0
#define O_WRONLY       1
#define O_NONBLOCK     04000
#define O_DIRECTORY    040000
#define O_CLOEXEC      02000000
#define DT_UNKNOWN     0
#define DT_REG         8
#define S_IFCHR        0020000
#define SEEK_END       2
#define MNT_DETACH     2
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20
#define PROT_READ      1
#define PROT_WRITE     2

/* linux/mount.h */
#define FSOPEN_CLOEXEC           0x00000001
#define FSCONFIG_CMD_CREATE      6
#define FSMOUNT_CLOEXEC          0x00000001
#define MOVE_MOUNT_F_EMPTY_PATH  0x00000004

/* elf.h */
#define SHT_SYMTAB  2
#define SHN_UNDEF   0
#define SHN_ABS     0xfff1

struct linux_dirent64 {
  u64             d_ino;
  s64             d_off;
  unsigned short  d_reclen;
  unsigned char   d_type;
  char            d_name[];
};

struct hook_timespec {
  s64  tv_sec;
  s64  tv_nsec;
};

_Static_assert (sizeof (struct hook_timespec) == 16, "struct timespec");

/* st_size of struct stat on arm64 */
#define STAT_SIZE_OFF  48

#define MAX_MODULES     64
#define NAME_MAX_LEN    64
#define MAX_UNDEF       1024
#define VERMAGIC_LEN    256
#define PARAMS_LEN      4096
#define KMSG_LOG_LEN    (64UL << 10)
/* The new .modinfo goes behind the module, as in ksuinit. */
#define MODULE_SLACK    (64UL << 10)
#define MODULE_MAX      (64UL << 20)

static long  mKmsg = -1;        /* /dev/kmsg, to write */
static long  mKmsgIn = -1;      /* /dev/kmsg, to read what a refused load said */

/* ---- syscalls ---- */

#ifdef BH_HOST_TEST

/* On the host only the ELF routines run; nothing reaches a kernel. */
static long
sys6 (
  long  Nr,
  long  A0,
  long  A1,
  long  A2,
  long  A3,
  long  A4,
  long  A5
  )
{
  (void)Nr;
  (void)A0;
  (void)A1;
  (void)A2;
  (void)A3;
  (void)A4;
  (void)A5;
  return -1;
}

#else

static long
sys6 (
  long  Nr,
  long  A0,
  long  A1,
  long  A2,
  long  A3,
  long  A4,
  long  A5
  )
{
  register long  x8 __asm__ ("x8") = Nr;
  register long  x0 __asm__ ("x0") = A0;
  register long  x1 __asm__ ("x1") = A1;
  register long  x2 __asm__ ("x2") = A2;
  register long  x3 __asm__ ("x3") = A3;
  register long  x4 __asm__ ("x4") = A4;
  register long  x5 __asm__ ("x5") = A5;

  __asm__ volatile (
    "svc #0"
    : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3), "+r" (x4), "+r" (x5)
    : "r" (x8)
    : "memory", "cc");
  return x0;
}

#endif

static long
sys5 (
  long  Nr,
  long  A0,
  long  A1,
  long  A2,
  long  A3,
  long  A4
  )
{
  return sys6 (Nr, A0, A1, A2, A3, A4, 0);
}

static long
sys3 (
  long  Nr,
  long  A0,
  long  A1,
  long  A2
  )
{
  return sys6 (Nr, A0, A1, A2, 0, 0, 0);
}

/* ---- strings ---- */

static unsigned long
StrLen (
  const char  *S
  )
{
  const char  *E = S;

  while (*E != '\0') {
    E++;
  }
  return (unsigned long)(E - S);
}

/* Up to the terminating NUL or to End, whichever comes first. */
static unsigned long
StrLenB (
  const char  *S,
  const char  *End
  )
{
  const char  *E = S;

  while (E < End && *E != '\0') {
    E++;
  }
  return (unsigned long)(E - S);
}

static int
StrCmp (
  const char  *A,
  const char  *B
  )
{
  while (*A != '\0' && *A == *B) {
    A++;
    B++;
  }
  return (int)(unsigned char)*A - (int)(unsigned char)*B;
}

static int
StartsWith (
  const char  *S,
  const char  *Head
  )
{
  while (*Head != '\0') {
    if (*S++ != *Head++) {
      return 0;
    }
  }
  return 1;
}

static int
EndsWith (
  const char  *S,
  const char  *Tail
  )
{
  unsigned long  Len = StrLen (S);
  unsigned long  T = StrLen (Tail);

  if (Len < T) {
    return 0;
  }
  return StrCmp (&S[Len - T], Tail) == 0;
}

static void
CopyStr (
  char            *Dst,
  const char      *Src,
  unsigned long   Cap
  )
{
  unsigned long  I;

  for (I = 0; I + 1 < Cap && Src[I] != '\0'; I++) {
    Dst[I] = Src[I];
  }
  Dst[I] = '\0';
}

static void
CopyMem (
  void            *Dst,
  const void      *Src,
  unsigned long   Len
  )
{
  char        *D = (char *)Dst;
  const char  *S = (const char *)Src;

  while (Len-- > 0) {
    *D++ = *S++;
  }
}

/* Little endian fields of the ELF, read and written byte by byte: the module
 * buffer is ours, but nothing says where in it a section has to be aligned. */
static u64
Load64 (
  const unsigned char  *P
  )
{
  u64   V = 0;
  int   I;

  for (I = 7; I >= 0; I--) {
    V = (V << 8) | P[I];
  }
  return V;
}

static unsigned int
Load32 (
  const unsigned char  *P
  )
{
  return (unsigned int)P[0] | ((unsigned int)P[1] << 8) |
         ((unsigned int)P[2] << 16) | ((unsigned int)P[3] << 24);
}

static unsigned int
Load16 (
  const unsigned char  *P
  )
{
  return (unsigned int)P[0] | ((unsigned int)P[1] << 8);
}

static void
Store64 (
  unsigned char  *P,
  u64            V
  )
{
  int  I;

  for (I = 0; I < 8; I++) {
    P[I] = (unsigned char)V;
    V >>= 8;
  }
}

static void
Store16 (
  unsigned char  *P,
  unsigned int   V
  )
{
  P[0] = (unsigned char)V;
  P[1] = (unsigned char)(V >> 8);
}

/* ---- diagnostics ---- */

static char           mLogBuf[1024];
static unsigned long  mLogLen;

/* Every write to kmsg is a record of its own, so a line is collected first
 * and goes out whole; without kmsg it goes to the console directly. */
static void
LogFlush (
  void
  )
{
  if (mLogLen != 0) {
    long  Fd = (mKmsg >= 0) ? mKmsg : 2;

    mLogBuf[mLogLen] = '\0';
    sys3 (__NR_write, Fd, (long)mLogBuf, (long)mLogLen);
    mLogLen = 0;
  }
}

static void
LogStr (
  const char  *S
  )
{
  unsigned long  I;

  for (I = 0; S[I] != '\0'; I++) {
    if (mLogLen + 2 >= sizeof (mLogBuf)) {
      LogFlush ();      /* a long text goes out in pieces */
    }
    mLogBuf[mLogLen++] = S[I];
    if (S[I] == '\n') {
      LogFlush ();
    }
  }
}

static void
LogDec (
  long  Value
  )
{
  char  Buf[24];
  int   Pos = (int)sizeof (Buf) - 1;
  long  V = Value;

  Buf[Pos] = '\0';
  if (V < 0) {
    V = -V;
  }
  do {
    Buf[--Pos] = (char)('0' + (V % 10));
    V /= 10;
  } while (V != 0);
  if (Value < 0) {
    Buf[--Pos] = '-';
  }
  LogStr (&Buf[Pos]);
}

/* ---- the ELF of a module, as ksuinit changes it before init_module() ---- */

struct UNDEF {
  unsigned char  *Sym;    /* the symbol table entry */
  const char     *Name;   /* NULL once resolved */
};

/* Offsets in Elf64_Ehdr */
#define EHDR_SHOFF       0x28
#define EHDR_SHENTSIZE   0x3a
#define EHDR_SHNUM       0x3c
#define EHDR_SHSTRNDX    0x3e
/* Offsets in Elf64_Shdr */
#define SHDR_TYPE        0x04
#define SHDR_OFFSET      0x18
#define SHDR_SIZE        0x20
#define SHDR_LINK        0x28
#define SHDR_ADDRALIGN   0x30
/* Offsets in Elf64_Sym */
#define SYM_NAME         0x00
#define SYM_SHNDX        0x06
#define SYM_VALUE        0x08
#define SYM_SIZE         24

static u64
EhdrShoff (
  const unsigned char  *Buf
  )
{
  return Load64 (&Buf[EHDR_SHOFF]);
}

static unsigned int
EhdrShnum (
  const unsigned char  *Buf
  )
{
  return Load16 (&Buf[EHDR_SHNUM]);
}

static unsigned char *
Shdr (
  unsigned char  *Buf,
  unsigned int   Index
  )
{
  return &Buf[EhdrShoff (Buf) + (u64)Index * 64];
}

static const char *
ShdrName (
  const unsigned char  *Buf,
  unsigned long        Size,
  const unsigned char  *Sh
  )
{
  unsigned char  *Strtab;
  u64            Off;
  u64            NameOff;
  unsigned int   Strndx = Load16 (&Buf[EHDR_SHSTRNDX]);

  if (Strndx == 0 || Strndx >= EhdrShnum (Buf)) {
    return NULL;
  }
  Strtab  = Shdr ((unsigned char *)Buf, Strndx);
  Off     = Load64 (&Strtab[SHDR_OFFSET]);
  NameOff = Off + Load32 (&Sh[0]);
  if (Off >= Size || NameOff >= Size) {
    return NULL;
  }
  return (const char *)&Buf[NameOff];
}

/* ELF64, little endian, with its section header table inside Size. */
static int
ElfCheck (
  const unsigned char  *Buf,
  unsigned long        Size
  )
{
  u64  Off;

  if (Size < 64 || Buf[0] != 0x7f || Buf[1] != 'E' || Buf[2] != 'L' || Buf[3] != 'F' ||
      Buf[4] != 2 || Buf[5] != 1 || Load16 (&Buf[EHDR_SHENTSIZE]) != 64) {
    return 0;
  }
  Off = EhdrShoff (Buf);
  return Off <= Size && (u64)EhdrShnum (Buf) * 64 <= Size - Off;
}

static unsigned char *
ElfFindSection (
  unsigned char  *Buf,
  unsigned long  Size,
  const char     *Name
  )
{
  unsigned int  I;

  for (I = 0; I < EhdrShnum (Buf); I++) {
    unsigned char  *Sh = Shdr (Buf, I);
    const char     *N = ShdrName (Buf, Size, Sh);

    if (N != NULL && StrLen (N) < Size && StrCmp (N, Name) == 0) {
      return Sh;
    }
  }
  return NULL;
}

/* Every undefined, named symbol of every symbol table. */
static unsigned long
CollectUndef (
  unsigned char   *Buf,
  unsigned long   Size,
  struct UNDEF    *Out,
  unsigned long   Cap
  )
{
  unsigned int   I;
  unsigned long  Count = 0;

  for (I = 0; I < EhdrShnum (Buf); I++) {
    unsigned char  *Symtab = Shdr (Buf, I);
    unsigned char  *Strtab;
    unsigned int   Link;
    u64            SymOff, StrOff, StrSize, N, K;

    if (Load32 (&Symtab[SHDR_TYPE]) != SHT_SYMTAB) {
      continue;
    }
    Link    = Load32 (&Symtab[SHDR_LINK]);
    Strtab  = Shdr (Buf, Link);
    SymOff  = Load64 (&Symtab[SHDR_OFFSET]);
    StrOff  = Load64 (&Strtab[SHDR_OFFSET]);
    StrSize = Load64 (&Strtab[SHDR_SIZE]);
    N       = Load64 (&Symtab[SHDR_SIZE]) / SYM_SIZE;
    if (SymOff + N * SYM_SIZE > Size || StrOff + StrSize > Size) {
      continue;     /* outside the file */
    }
    for (K = 1; K < N && Count < Cap; K++) {
      unsigned char  *Sym = &Buf[SymOff + K * SYM_SIZE];
      unsigned int   NameOff = Load32 (&Sym[SYM_NAME]);
      const char     *Name;

      if (Load16 (&Sym[SYM_SHNDX]) != SHN_UNDEF || NameOff == 0 || NameOff >= StrSize) {
        continue;
      }
      Name = (const char *)&Buf[StrOff + NameOff];
      if (StrLenB (Name, &Name[StrSize - NameOff]) >= StrSize - NameOff) {
        continue;   /* no NUL inside the string table */
      }
      Out[Count].Sym  = Sym;
      Out[Count].Name = Name;
      Count++;
    }
  }
  return Count;
}

/* The name ksuinit looks a kallsyms symbol up under: everything before the
 * first "$", or before the first ".llvm." when there is no "$". */
static unsigned long
KallsymsNameLen (
  const char     *S,
  unsigned long  Len
  )
{
  unsigned long  I;

  for (I = 0; I < Len; I++) {
    if (S[I] == '$') {
      return I;
    }
  }
  for (I = 0; I + 5 <= Len; I++) {
    if (S[I] == '.' && S[I + 1] == 'l' && S[I + 2] == 'l' && S[I + 3] == 'v' && S[I + 4] == 'm') {
      return I;
    }
  }
  return Len;
}

static int
HexVal (
  char  C
  )
{
  if (C >= '0' && C <= '9') {
    return C - '0';
  }
  if (C >= 'a' && C <= 'f') {
    return C - 'a' + 10;
  }
  return -1;
}

/* A against the first Len bytes of B, which has to be all of A. */
static int
StrIsFront (
  const char     *A,
  const char     *B,
  unsigned long  Len
  )
{
  unsigned long  I;

  for (I = 0; I < Len; I++) {
    if (A[I] == '\0' || A[I] != B[I]) {
      return 0;
    }
  }
  return A[Len] == '\0';
}

/* One line of /proc/kallsyms, "ADDRESS TYPE NAME[ MODULE]". Binds what it
 * can and returns how many; -1 at the first symbol that belongs to a module,
 * where the kernel's own symbols end. A hidden address is not bound: calling
 * address 0 would be worse than leaving the symbol to the kernel. */
static long
ResolveLine (
  struct UNDEF    *U,
  unsigned long   Count,
  const char      *Line,
  unsigned long   Len
  )
{
  unsigned long  I, NameLen, N;
  u64            Addr = 0;
  long           Done = 0;

  if (Len < 19 || Line[16] != ' ' || Line[18] != ' ') {
    return -1;
  }
  for (I = 0; I < 16; I++) {
    int  V = HexVal (Line[I]);

    if (V < 0) {
      return -1;
    }
    Addr = (Addr << 4) | (u64)V;
  }
  NameLen = 0;
  while (19 + NameLen < Len && Line[19 + NameLen] != ' ') {
    NameLen++;
  }
  if (19 + NameLen < Len) {
    return -1;        /* a fourth field: the symbol of a module */
  }
  if (Addr == 0) {
    return 0;
  }
  N = KallsymsNameLen (&Line[19], NameLen);
  for (I = 0; I < Count; I++) {
    if (U[I].Name != NULL && StrIsFront (U[I].Name, &Line[19], N)) {
      Store16 (&U[I].Sym[SYM_SHNDX], SHN_ABS);
      Store64 (&U[I].Sym[SYM_VALUE], Addr);
      U[I].Name = NULL;
      Done++;
    }
  }
  return Done;
}

/* The vermagic a kernel names when it refuses one: "version magic 'X' should
 * be 'Y'", with Y what it wants. The newest such line wins, as in ksuinit. */
static int
ExtractRequiredVermagic (
  const char      *Logs,
  char            *Out,
  unsigned long   Cap
  )
{
  static const char  Prefix[]    = "version magic '";
  static const char  Separator[] = "' should be '";
  unsigned long      Len;
  const char         *Line;

  if (Logs == NULL) {
    return 0;
  }
  Len  = StrLen (Logs);
  Line = &Logs[Len];

  while (Line > Logs) {
    const char     *B;
    const char     *End;
    unsigned long  I, Start, Sep;

    Line--;
    while (Line > Logs && Line[-1] != '\n') {
      Line--;
    }
    B   = Line;
    End = B;
    while (*End != '\0' && *End != '\n') {
      End++;
    }
    I = (unsigned long)(End - B);
    for (Start = 0; Start + sizeof (Prefix) <= I; Start++) {
      if (StrIsFront (Prefix, &B[Start], sizeof (Prefix) - 1)) {
        break;
      }
    }
    if (Start + sizeof (Prefix) > I) {
      continue;
    }
    Start += sizeof (Prefix) - 1;
    for (Sep = Start; Sep + sizeof (Separator) <= I; Sep++) {
      if (StrIsFront (Separator, &B[Sep], sizeof (Separator) - 1)) {
        break;
      }
    }
    if (Sep + sizeof (Separator) > I) {
      continue;
    }
    Sep += sizeof (Separator) - 1;
    /* what the kernel wants runs to the closing quote */
    Start = Sep;
    while (Start < I && B[Start] != '\'') {
      Start++;
    }
    if (Start == Sep || Start >= I || (Start - Sep) >= Cap) {
      continue;
    }
    CopyMem (Out, &B[Sep], Start - Sep);
    Out[Start - Sep] = '\0';
    return 1;
  }
  return 0;
}

/* The value of the "vermagic=" entry of the module's .modinfo, or NULL. */
static const char *
FindVermagic (
  unsigned char  *Buf,
  unsigned long  Size
  )
{
  unsigned char  *Sh = ElfFindSection (Buf, Size, ".modinfo");
  const char     *P, *End;

  if (Sh == NULL) {
    return NULL;
  }
  P   = (const char *)&Buf[Load64 (&Sh[SHDR_OFFSET])];
  End = &P[Load64 (&Sh[SHDR_SIZE])];
  if ((unsigned char *)End > &Buf[Size]) {
    return NULL;
  }
  while (P < End) {
    unsigned long  L = StrLenB (P, End);

    if (StartsWith (P, "vermagic=")) {
      return &P[9];
    }
    P += L + 1;
  }
  return NULL;
}

/* Writes a .modinfo with the vermagic replaced behind the module and points
 * the section at it. The buffer needs MODULE_SLACK bytes of room past *Size,
 * which becomes the new length. */
static int
ReplaceVermagic (
  unsigned char   *Buf,
  unsigned long   *Size,
  const char      *Required
  )
{
  static const char  Head[] = "vermagic=";
  unsigned char      *Sh = ElfFindSection (Buf, *Size, ".modinfo");
  unsigned char      *New;
  const char         *P, *End;
  u64                Align, NewOff;
  unsigned long      Len = 0, I, OldSize = *Size, RequiredLen = StrLen (Required);
  int                Replaced = 0;

  if (Sh == NULL || RequiredLen == 0) {
    return 0;
  }
  P   = (const char *)&Buf[Load64 (&Sh[SHDR_OFFSET])];
  End = &P[Load64 (&Sh[SHDR_SIZE])];
  if ((unsigned char *)End > &Buf[OldSize] ||
      (unsigned long)(End - P) + RequiredLen + sizeof (Head) + 16 > MODULE_SLACK) {
    return 0;
  }
  /* The new section is aligned like the old one; the gap is still zero. */
  Align = Load64 (&Sh[SHDR_ADDRALIGN]);
  if (Align == 0 || (Align & (Align - 1)) != 0 || Align > 4096) {
    Align = 1;
  }
  NewOff = (OldSize + Align - 1) & ~(Align - 1);
  New    = &Buf[NewOff];
  while (P < End) {
    I = StrLenB (P, End);
    if (I == 0) {
      P++;
      continue;
    }
    if (!Replaced && StartsWith (P, Head)) {
      for (I = 0; I < sizeof (Head) - 1; I++) {
        New[Len++] = (unsigned char)Head[I];
      }
      for (I = 0; I < RequiredLen; I++) {
        New[Len++] = (unsigned char)Required[I];
      }
      New[Len++] = '\0';
      Replaced   = 1;
    } else {
      for (I = 0; I < StrLenB (P, End); I++) {
        New[Len++] = (unsigned char)P[I];
      }
      New[Len++] = '\0';
    }
    P += I + 1;
  }
  if (!Replaced) {
    for (I = 0; I < sizeof (Head) - 1; I++) {
      New[Len++] = (unsigned char)Head[I];
    }
    for (I = 0; I < RequiredLen; I++) {
      New[Len++] = (unsigned char)Required[I];
    }
    New[Len++] = '\0';
  }
  Store64 (&Sh[SHDR_OFFSET], NewOff);
  Store64 (&Sh[SHDR_SIZE], Len);
  *Size = NewOff + Len;
  return 1;
}

/* ---- files ---- */

static long
FileSize (
  long  Fd
  )
{
  static char  Stat[128];
  long         R;

  R = sys3 (__NR_fstat, Fd, (long)Stat, 0);
  return (R == 0) ? *(long *)&Stat[STAT_SIZE_OFF] : -1;
}

/* A regular file in memory, with Room bytes of zeroed room behind it. *Cap is
 * the size of the mapping, for munmap(). */
static long
ReadWhole (
  const char       *Path,
  unsigned long    Room,
  unsigned long    *Size,
  unsigned long    *Cap
  )
{
  long  Fd, N, Buf, S, Got = 0;

  Fd = sys5 (__NR_openat, AT_FDCWD, (long)Path, O_RDONLY, 0, 0);
  if (Fd < 0) {
    return Fd;
  }
  S = FileSize (Fd);
  if (S <= 0 || S > (long)MODULE_MAX) {
    sys3 (__NR_close, Fd, 0, 0);
    return -1;
  }
  *Cap = ((unsigned long)S + Room + 0xfff) & ~0xfffUL;
  Buf  = sys6 (__NR_mmap, 0, (long)*Cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (Buf < 0 && Buf > -4096) {
    sys3 (__NR_close, Fd, 0, 0);
    return Buf;
  }
  while (Got < S) {
    N = sys3 (__NR_read, Fd, Buf + Got, S - Got);
    if (N <= 0) {
      break;
    }
    Got += N;
  }
  sys3 (__NR_close, Fd, 0, 0);
  if (Got != S) {
    sys3 (__NR_munmap, Buf, (long)*Cap, 0);
    return -1;
  }
  *Size = (unsigned long)S;
  return Buf;
}

/* A small whole file, NUL terminated: parameters and sysctls. Its length, or
 * the error. */
static long
ReadSmall (
  const char      *Path,
  char            *Out,
  unsigned long   Cap
  )
{
  long  Fd, N, Got = 0;

  Fd = sys5 (__NR_openat, AT_FDCWD, (long)Path, O_RDONLY, 0, 0);
  if (Fd < 0) {
    return Fd;
  }
  while (Got + 1 < (long)Cap) {
    N = sys3 (__NR_read, Fd, (long)&Out[Got], Cap - 1 - (unsigned long)Got);
    if (N <= 0) {
      break;
    }
    Got += N;
  }
  sys3 (__NR_close, Fd, 0, 0);
  Out[Got] = '\0';
  return Got;
}

static void
WriteSmall (
  const char  *Path,
  const char  *Text
  )
{
  long  Fd = sys5 (__NR_openat, AT_FDCWD, (long)Path, O_WRONLY, 0, 0);

  if (Fd >= 0) {
    sys3 (__NR_write, Fd, (long)Text, (long)StrLen (Text));
    sys3 (__NR_close, Fd, 0, 0);
  }
}

/* ---- kmsg ---- */

/* /dev/kmsg before anything mounts devtmpfs: a static node 1:11, ours to keep.
 * One descriptor to write, one to read a refused load back. */
static void
OpenKmsg (
  void
  )
{
  long  Fd;

  sys3 (__NR_mkdirat, AT_FDCWD, (long)"/dev", 0755);
  sys6 (__NR_mknodat, AT_FDCWD, (long)"/dev/kmsg", S_IFCHR | 0600, (1 << 8) | 11, 0, 0);
  Fd = sys5 (__NR_openat, AT_FDCWD, (long)"/dev/kmsg", O_WRONLY | O_CLOEXEC, 0, 0);
  if (Fd >= 0) {
    mKmsg = Fd;
  }
  mKmsgIn = sys5 (__NR_openat, AT_FDCWD, (long)"/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0, 0);
}

static void
SeekKmsgEnd (
  void
  )
{
  if (mKmsgIn >= 0) {
    sys3 (__NR_lseek, mKmsgIn, 0, SEEK_END);
  }
}

/* What the kernel said since the last SeekKmsgEnd(), one record per line. */
static const char *
ReadNewKmsg (
  void
  )
{
  static char  Log[KMSG_LOG_LEN];
  static char  Record[4096];
  long         N;
  unsigned long  Have = 0, I;

  if (mKmsgIn < 0) {
    return NULL;
  }
  for (;;) {
    N = sys3 (__NR_read, mKmsgIn, (long)Record, (long)sizeof (Record) - 1);
    if (N <= 0 || Have + (unsigned long)N + 2 >= KMSG_LOG_LEN) {
      break;      /* EAGAIN: nothing more */
    }
    for (I = 0; I < (unsigned long)N; I++) {
      Log[Have++] = Record[I];
    }
    if (Record[N - 1] != '\n') {
      Log[Have++] = '\n';
    }
  }
  Log[Have] = '\0';
  return Log;
}

/* ---- /proc, and the sysctls ksuinit touches ---- */

/* procfs on /proc through fsopen(), as ksuinit's prepare_mount() does. */
static int
MountProc (
  void
  )
{
  long  Sfd, Mfd, R;

#ifdef BH_TEST_EXISTING_PROC
  return 0;
#endif
  sys3 (__NR_mkdirat, AT_FDCWD, (long)"/proc", 0755);
  Sfd = sys3 (__NR_fsopen, (long)"proc", FSOPEN_CLOEXEC, 0);
  if (Sfd < 0) {
    return 0;
  }
  R   = sys5 (__NR_fsconfig, Sfd, FSCONFIG_CMD_CREATE, 0, 0, 0);
  Mfd = (R == 0) ? sys3 (__NR_fsmount, Sfd, FSMOUNT_CLOEXEC, 0) : -1;
  sys3 (__NR_close, Sfd, 0, 0);
  if (Mfd < 0) {
    return 0;
  }
  R = sys5 (__NR_move_mount, Mfd, (long)"", AT_FDCWD, (long)"/proc", MOVE_MOUNT_F_EMPTY_PATH);
  sys3 (__NR_close, Mfd, 0, 0);
  return R == 0;
}

static char  mKptrOld[32];

/* /proc/kallsyms shows its addresses with kptr_restrict at 1 and CAP_SYSLOG,
 * which init has; whatever the file held is put back afterwards. */
static void
SetKptrRestrict (
  void
  )
{
  if (ReadSmall ("/proc/sys/kernel/kptr_restrict", mKptrOld, sizeof (mKptrOld)) >= 0) {
    WriteSmall ("/proc/sys/kernel/kptr_restrict", "1");
  } else {
    mKptrOld[0] = '\0';
  }
}

static void
RestoreKptrRestrict (
  void
  )
{
  if (mKptrOld[0] != '\0') {
    WriteSmall ("/proc/sys/kernel/kptr_restrict", mKptrOld);
  }
}

/* ---- kallsyms ---- */

static char  mKallsymsBuf[8192];

/* Feeds /proc/kallsyms to the table line by line; returns how many of the
 * Count symbols stay unresolved. */
static unsigned long
ResolveFromKallsyms (
  struct UNDEF   *U,
  unsigned long  Count
  )
{
  long           Fd, N, Stop = 0;
  unsigned long  Have = 0, Pos, Left = Count, E;

  Fd = sys5 (__NR_openat, AT_FDCWD, (long)"/proc/kallsyms", O_RDONLY, 0, 0);
  if (Fd < 0) {
    return Count;
  }
  while (!Stop && Left > 0) {
    N = sys3 (__NR_read, Fd, (long)&mKallsymsBuf[Have], (long)(sizeof (mKallsymsBuf) - Have - 1));
    if (N <= 0) {
      break;
    }
    Have += (unsigned long)N;
    mKallsymsBuf[Have] = '\0';
    Pos = 0;
    while (Pos < Have && !Stop) {
      E = Pos;
      while (E < Have && mKallsymsBuf[E] != '\n') {
        E++;
      }
      if (E == Have) {
        break;      /* the line is not complete yet */
      }
      N = ResolveLine (U, Count, &mKallsymsBuf[Pos], E - Pos);
      if (N < 0) {
        Stop = 1;
      } else {
        Left -= (unsigned long)N;
      }
      Pos = E + 1;
    }
    if (Pos > 0) {
      CopyMem (mKallsymsBuf, &mKallsymsBuf[Pos], Have - Pos);
      Have -= Pos;
    } else if (Have == sizeof (mKallsymsBuf) - 1) {
      break;        /* a line longer than the buffer */
    }
  }
  sys3 (__NR_close, Fd, 0, 0);
  return Left;
}

/* ---- modules ---- */

static char  mNames[MAX_MODULES][NAME_MAX_LEN];
static int   mCount;

static void
AddName (
  const char  *Name
  )
{
  int  I, J;

  if (mCount == MAX_MODULES || StrLen (Name) >= NAME_MAX_LEN) {
    return;
  }
  /* insertion sort, so the modules load in a stable order */
  for (I = 0; I < mCount && StrCmp (mNames[I], Name) <= 0; I++) {
    ;
  }
  for (J = mCount; J > I; J--) {
    CopyStr (mNames[J], mNames[J - 1], NAME_MAX_LEN);
  }
  CopyStr (mNames[I], Name, NAME_MAX_LEN);
  mCount++;
}

static void
CollectModules (
  void
  )
{
  static char  Buf[2048];
  long         Fd, N;
  unsigned long  Pos;

  Fd = sys5 (__NR_openat, AT_FDCWD, (long)BH_PATH_KMODS, O_RDONLY | O_DIRECTORY, 0, 0);
  if (Fd < 0) {
    LogStr (BH_LOG_PREFIX "no module directory (");
    LogDec (Fd);
    LogStr (")\n");
    return;
  }
  for (;;) {
    N = sys3 (__NR_getdents64, Fd, (long)Buf, (long)sizeof (Buf));
    if (N <= 0) {
      break;
    }
    for (Pos = 0; Pos < (unsigned long)N; ) {
      struct linux_dirent64  *D = (struct linux_dirent64 *)&Buf[Pos];

      Pos += D->d_reclen;
      if (D->d_type != DT_REG && D->d_type != DT_UNKNOWN) {
        continue;
      }
      if (EndsWith (D->d_name, ".ko")) {
        AddName (D->d_name);
      }
    }
  }
  sys3 (__NR_close, Fd, 0, 0);
}

/* The driver answers a reboot() with its own magic numbers by handing out a
 * descriptor, or the older ones a prctl(); both probes of ksuinit. */
static int
HasKernelSU (
  void
  )
{
  unsigned int  Info[4];
  unsigned int  Legacy[3];
  unsigned int  Version = 0;
  long          Fd = -1;

  Info[0] = 0;
  Info[1] = 0;
  Info[2] = 0;
  Info[3] = 0;
  sys5 (__NR_reboot, 0xDEADBEEFL, 0xCAFEBABEL, 0, (long)&Fd, 0);
  if (Fd >= 0) {
    if (sys3 (__NR_ioctl, Fd, 0x80104b02L, (long)Info) == 0) {
      Version = Info[0];
    } else {
      Legacy[0] = 0;
      Legacy[1] = 0;
      Legacy[2] = 0;
      if (sys3 (__NR_ioctl, Fd, 0x80004b02L, (long)Legacy) == 0) {
        Version = Legacy[0];
      }
    }
    sys3 (__NR_close, Fd, 0, 0);
  }
  if (Version == 0) {
    sys5 (__NR_prctl, 0xDEADBEEFL, 2, (long)&Version, 0, 0);
  }
  return Version != 0;
}

static struct UNDEF  mUndef[MAX_UNDEF];
/* The running kernel's vermagic. Once a module has been taken by the kernel
 * it is known, and every module from then on gets it before its first try. */
static char           mVermagic[VERMAGIC_LEN];

static const char *
ModuleParams (
  const char  *Name
  )
{
  static char  Params[PARAMS_LEN];

  if (StrCmp (Name, "ksuota.ko") == 0 || StrCmp (Name, "ksuota2.ko") == 0) {
    return (ReadSmall (BH_OTA_CONFIG, Params, sizeof (Params)) >= 0) ? Params : "";
  }
  if (StrCmp (Name, "kernelsu.ko") != 0) {
    return "";
  }
  return (ReadSmall (BH_KSU_CONFIG, Params, sizeof (Params)) >= 0) ? Params : "";
}

/* One module, the ksuinit way: symbols bound to kallsyms addresses, vermagic
 * the kernel's own, then init_module() on the patched copy. 0 once it is in
 * the kernel, the error otherwise. */
static long
LoadOne (
  const char  *Path,
  const char  *Name
  )
{
  unsigned long  Size = 0, Cap = 0, Count = 0, Left = 0, I;
  long           Buf, R;
  const char     *Params = ModuleParams (Name);
  const char     *Logs   = NULL;

  Buf = ReadWhole (Path, MODULE_SLACK, &Size, &Cap);
  if (Buf < 0) {
    LogStr (BH_LOG_PREFIX "cannot read ");
    LogStr (Path);
    LogStr (": ");
    LogDec (Buf);
    LogStr ("\n");
    return Buf;
  }
  if (!ElfCheck ((const unsigned char *)Buf, Size)) {
    R = -8;        /* ENOEXEC */
    goto Failed;
  }
  Count = CollectUndef ((unsigned char *)Buf, Size, mUndef, MAX_UNDEF);
  if (Count != 0) {
    Left = ResolveFromKallsyms (mUndef, Count);
  }
  /* Every module gets the kernel's vermagic once that is known. */
  if (mVermagic[0] != '\0') {
    ReplaceVermagic ((unsigned char *)Buf, &Size, mVermagic);
  }
  SeekKmsgEnd ();
  R = sys3 (__NR_init_module, Buf, (long)Size, (long)Params);
  if (R == 0) {
    if (mVermagic[0] == '\0') {
      /* Taken as it was built: its vermagic is the kernel's own. */
      const char  *V = FindVermagic ((unsigned char *)Buf, Size);

      if (V != NULL) {
        CopyStr (mVermagic, V, sizeof (mVermagic));
      }
    }
    goto Done;
  }
  Logs = ReadNewKmsg ();
  /* The kernel has just said what it wants; that is what every module gets
   * from here on, this one included. */
  if (ExtractRequiredVermagic (Logs, mVermagic, sizeof (mVermagic))) {
    ReplaceVermagic ((unsigned char *)Buf, &Size, mVermagic);
    R = sys3 (__NR_init_module, Buf, (long)Size, (long)Params);
    if (R == 0) {
      goto Done;
    }
    Logs = ReadNewKmsg ();
  }

Failed:
  /* Nothing is said while all goes well; a failure says why. */
  LogStr (BH_LOG_PREFIX "cannot load ");
  LogStr (Name);
  LogStr (": ");
  LogDec (R);
  LogStr ("\n");
  if (Logs != NULL) {
    LogStr (Logs);      /* what the kernel said about it */
  }
  if (Left != 0) {
    LogStr (BH_LOG_PREFIX);
    LogStr (Name);
    LogStr (": ");
    LogDec ((long)Left);
    LogStr (" symbols not in kallsyms:");
    for (I = 0; I < Count; I++) {
      if (mUndef[I].Name != NULL) {
        LogStr (" ");
        LogStr (mUndef[I].Name);
      }
    }
    LogStr ("\n");
  }

Done:
  sys3 (__NR_munmap, Buf, (long)Cap, 0);
  return R;
}

static void
LoadModules (
  void
  )
{
  static char  Path[NAME_MAX_LEN + 32];
  int          I, Proc;

  Proc = MountProc ();
#ifdef BH_TEST_EXISTING_PROC
  SetKptrRestrict ();
#else
  if (Proc) {
    /* what ksuinit does once /proc is there */
    WriteSmall ("/proc/sys/kernel/printk_devkmsg", "on");
    SetKptrRestrict ();
  } else {
    LogStr (BH_LOG_PREFIX "cannot mount /proc, symbols stay for the kernel to resolve\n");
  }
#endif
  CollectModules ();
  for (I = 0; I < mCount; I++) {
    if (StrCmp (mNames[I], "kernelsu.ko") == 0 && HasKernelSU ()) {
      continue;       /* already in the kernel */
    }
    CopyStr (Path, BH_PATH_KMODS "/", sizeof (Path));
    CopyStr (&Path[StrLen (Path)], mNames[I], sizeof (Path) - StrLen (Path));
    (void)LoadOne (Path, mNames[I]);
  }
  RestoreKptrRestrict ();
  if (Proc) {
    sys3 (__NR_umount2, (long)"/proc", MNT_DETACH, 0);
  }
}

#ifndef BH_HOST_TEST

/* referenced from the entry code below only. As ksuinit hands over: /init
 * becomes a link to the original, and that is what runs, with the kernel's
 * own argv and envp. */
__attribute__ ((noreturn, used)) void
hook_main (
  long    Argc,
  char    **Argv,
  char    **Envp
  )
{
  struct hook_timespec  Delay;

  (void)Argc;
  Delay.tv_sec  = 1;
  Delay.tv_nsec = 0;
  OpenKmsg ();
  LoadModules ();
#ifdef BH_TEST_LOAD_ONLY
  sys3 (__NR_exit, 0, 0, 0);
#endif
  sys3 (__NR_unlinkat, AT_FDCWD, (long)"/init", 0);
  if (sys5 (__NR_faccessat, AT_FDCWD, (long)BH_PATH_INIT_REAL, 0, 0, 0) == 0) {
    sys3 (__NR_symlinkat, (long)BH_PATH_INIT_REAL, AT_FDCWD, (long)"/init");
  } else {
    sys3 (__NR_symlinkat, (long)"/system/bin/init", AT_FDCWD, (long)"/init");
  }
  for (;;) {
    long  R = sys3 (__NR_execve, (long)"/init", (long)Argv, (long)Envp);

    LogStr (BH_LOG_PREFIX "exec /init failed: ");
    LogDec (R);
    LogStr ("\n");
    sys3 (__NR_nanosleep, (long)&Delay, 0, 0);
  }
}

/* GCC has no naked functions on AArch64; the entry point is written outright.
 * The kernel starts a process with argc at the top of the stack, argv behind
 * it, a NULL, envp, and the auxiliary vector. */
__asm__ (
  ".text\n"
  ".globl _start\n"
  ".type  _start, %function\n"
  "_start:\n"
  "  ldr  x0, [sp]\n"
  "  add  x1, sp, #8\n"
  "  add  x2, x1, x0, lsl #3\n"
  "  add  x2, x2, #8\n"
  "  bl   hook_main\n"
  "  mov  x0, #1\n"
  "  mov  x8, #93\n"
  "  svc  #0\n"
  ".size _start, . - _start\n");

#endif
