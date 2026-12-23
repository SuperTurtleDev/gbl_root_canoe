/* Host tests for the BootHookApp core modules. Built by run.sh against the
 * vectors gen_vectors.py produces; never compiled into the EFI application.
 *
 * Usage: test_core <vector-dir>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "BhCpio.h"
#include "BhInflate.h"
#include "BhInitrd.h"
#include "BhLz4.h"
#include "BhUtil.h"

long BhTestLiveAllocations (void);

static int  gFail = 0;
static int  gPass = 0;

#define CHECK(cond, ...)                                                        \
  do {                                                                          \
    if (cond) {                                                                 \
      gPass++;                                                                  \
    } else {                                                                    \
      gFail++;                                                                  \
      printf ("FAIL %s:%d: ", __FILE__, __LINE__);                              \
      printf (__VA_ARGS__);                                                     \
      printf ("\n");                                                            \
    }                                                                           \
  } while (0)

typedef struct {
  uint8_t  *Data;
  size_t   Len;
  size_t   Cap;
  int      Calls;
  int      FailAt;    /* 0 = never; otherwise fail on the n-th call */
} SINK;

static BOOLEAN SinkWrite (VOID *Ctx, CONST UINT8 *Data, UINTN Len)
{
  SINK  *S = Ctx;

  S->Calls++;
  if (S->FailAt != 0 && S->Calls == S->FailAt) {
    return FALSE;
  }
  if (S->Len + Len > S->Cap) {
    S->Cap = (S->Len + Len + 65535) & ~(size_t)65535;
    S->Data = realloc (S->Data, S->Cap);
  }
  memcpy (&S->Data[S->Len], Data, Len);
  S->Len += Len;
  return TRUE;
}

static void SinkReset (SINK *S, int FailAt)
{
  free (S->Data);
  memset (S, 0, sizeof (*S));
  S->FailAt = FailAt;
}

/* Exact-size allocation, so the sanitizers catch every over-read. */
static uint8_t *Slurp (FILE *F, size_t *Len)
{
  uint8_t  *Buf;
  long      Size;

  fseek (F, 0, SEEK_END);
  Size = ftell (F);
  fseek (F, 0, SEEK_SET);
  Buf = malloc ((size_t)Size);
  if (Size > 0 && fread (Buf, 1, (size_t)Size, F) != (size_t)Size) {
    printf ("FAIL short read\n");
    exit (2);
  }
  fclose (F);
  *Len = (size_t)Size;
  return Buf;
}

static FILE *OpenFile (const char *Dir, const char *Name)
{
  char  *P = malloc (strlen (Dir) + strlen (Name) + 2);
  FILE  *F;

  sprintf (P, "%s/%s", Dir, Name);
  F = fopen (P, "rb");
  free (P);
  return F;
}

static uint8_t *ReadVec (const char *Dir, const char *Name, size_t *Len)
{
  FILE  *F = OpenFile (Dir, Name);

  if (F == NULL) {
    printf ("FAIL cannot open %s/%s\n", Dir, Name);
    exit (2);
  }
  return Slurp (F, Len);
}

/* ---- inflate / gzip / lz4 against zlib and liblz4 output ---- */

static void TestDeflate (const char *Dir, const char *Base, const char *OrigName,
                         long ExpectedEnd)
{
  char     *DefName = malloc (strlen (Base) + 8);
  size_t   DefLen, OrigLen, End;
  uint8_t  *Def, *Orig;
  SINK     Sink;
  uint64_t OutSize = 1;
  BOOLEAN  Ok;
  long     Before;

  sprintf (DefName, "%s.def", Base);
  Def = ReadVec (Dir, DefName, &DefLen);
  Orig = ReadVec (Dir, OrigName, &OrigLen);
  free (DefName);

  SinkReset (&Sink, 0);
  Ok = BhInflateRaw (Def, DefLen, 0, &End, SinkWrite, &Sink, &OutSize);
  CHECK (Ok, "%s decode", Base);
  CHECK (Ok && End == (size_t)ExpectedEnd, "%s end %zu expected %ld", Base, End, ExpectedEnd);
  CHECK (Ok && Sink.Len == OrigLen, "%s size %zu expected %zu", Base, Sink.Len, OrigLen);
  CHECK (Ok && Sink.Len == OrigLen && (OrigLen == 0 ||
         memcmp (Sink.Data, Orig, OrigLen) == 0), "%s data", Base);
  CHECK (Ok && OutSize == (uint64_t)OrigLen, "%s reported size %llu", Base,
         (unsigned long long)OutSize);

  /* an output callback that gives up must abort cleanly */
  if (Ok && OrigLen != 0) {
    Before = BhTestLiveAllocations ();
    SinkReset (&Sink, 1);
    Ok = BhInflateRaw (Def, DefLen, 0, &End, SinkWrite, &Sink, &OutSize);
    CHECK (!Ok, "%s callback failure is reported", Base);
    CHECK (BhTestLiveAllocations () == Before, "%s leak after callback failure", Base);
  }

  SinkReset (&Sink, 0);
  free (Def);
  free (Orig);
}

static void TestBadDeflate (const char *Dir, const char *Base)
{
  char     *DefName = malloc (strlen (Base) + 8);
  size_t   DefLen, End;
  uint8_t  *Def;
  SINK     Sink;
  uint64_t OutSize = 0;
  BOOLEAN  Ok;

  sprintf (DefName, "%s.def", Base);
  Def = ReadVec (Dir, DefName, &DefLen);
  free (DefName);
  SinkReset (&Sink, 0);
  Ok = BhInflateRaw (Def, DefLen, 0, &End, SinkWrite, &Sink, &OutSize);
  CHECK (!Ok, "%s truncated stream accepted (%zu bytes out)", Base, Sink.Len);
  SinkReset (&Sink, 0);
  free (Def);
}

static void TestGzip (const char *Dir, const char *Base, const char *OrigName,
                      long ExpectedConsumed)
{
  char     *GzName = malloc (strlen (Base) + 8);
  size_t   GzLen, OrigLen, Consumed = 0, First;
  uint8_t  *Gz, *Orig;
  SINK     Sink;
  uint64_t OutSize = 0;
  BOOLEAN  Ok;

  sprintf (GzName, "%s.gz", Base);
  Gz = ReadVec (Dir, GzName, &GzLen);
  Orig = ReadVec (Dir, OrigName, &OrigLen);
  free (GzName);

  SinkReset (&Sink, 0);
  Ok = BhGzipDecode (Gz, GzLen, &Consumed, SinkWrite, &Sink, &OutSize);
  First = Consumed;
  CHECK (Ok, "%s decode", Base);
  CHECK (Ok && First == (size_t)ExpectedConsumed, "%s consumed %zu expected %ld", Base,
         First, ExpectedConsumed);
  CHECK (Ok && Sink.Len == OrigLen && (OrigLen == 0 ||
         memcmp (Sink.Data, Orig, OrigLen) == 0), "%s data", Base);
  /* a bad ISIZE (the last four bytes of the member) must be rejected */
  if (Ok) {
    uint8_t  Saved = Gz[First - 1];

    Gz[First - 1] ^= 0x01;
    Ok = BhGzipDecode (Gz, GzLen, &Consumed, SinkWrite, &Sink, &OutSize);
    CHECK (!Ok, "%s wrong ISIZE accepted", Base);
    Gz[First - 1] = Saved;
  }
  SinkReset (&Sink, 0);
  free (Gz);
  free (Orig);
}

static void TestLz4Block (const char *Dir, const char *Base, const char *OrigName)
{
  char     *LzName = malloc (strlen (Base) + 8);
  size_t   LzLen, OrigLen, Produced = 1;
  uint8_t  *Lz, *Orig, *Out;
  BOOLEAN  Ok;

  sprintf (LzName, "%s.lz4", Base);
  Lz = ReadVec (Dir, LzName, &LzLen);
  Orig = ReadVec (Dir, OrigName, &OrigLen);
  free (LzName);
  Out = malloc (OrigLen + 64);

  Ok = BhLz4Block (Lz, LzLen, Out, OrigLen, &Produced);
  CHECK (Ok && Produced == OrigLen && (OrigLen == 0 || memcmp (Out, Orig, OrigLen) == 0),
         "%s exact", Base);
  if (OrigLen > 0) {
    Ok = BhLz4Block (Lz, LzLen, Out, OrigLen - 1, &Produced);
    CHECK (!Ok, "%s short buffer accepted", Base);
  }
  Ok = BhLz4Block (Lz, LzLen, Out, 8 * 1024 * 1024, &Produced);
  CHECK (Ok && Produced == OrigLen && memcmp (Out, Orig, OrigLen) == 0, "%s roomy", Base);
  if (LzLen > 1) {
    Ok = BhLz4Block (Lz, LzLen - 1, Out, 8 * 1024 * 1024, &Produced);
    CHECK (!Ok || Produced != OrigLen || memcmp (Out, Orig, OrigLen) != 0,
           "%s truncated block reproduced the data", Base);
  }
  free (Out);
  free (Lz);
  free (Orig);
}

/* walks a legacy container with an independent loop and decodes each block */
static void TestLz4Legacy (const char *Dir, const char *Base, const char *OrigName)
{
  char     *LzName = malloc (strlen (Base) + 8);
  size_t   LzLen, OrigLen, Pos, Produced, Total = 0;
  uint8_t  *Lz, *Orig, *Out;

  sprintf (LzName, "%s.lz4", Base);
  Lz = ReadVec (Dir, LzName, &LzLen);
  Orig = ReadVec (Dir, OrigName, &OrigLen);
  free (LzName);
  Out = malloc (8 * 1024 * 1024);

  CHECK (LzLen >= 4 && BhLe32 (Lz) == 0x184C2102, "%s magic", Base);
  for (Pos = 4; Pos + 4 <= LzLen; ) {
    uint32_t  Chunk = BhLe32 (&Lz[Pos]);

    if (Chunk == 0) {
      break;
    }
    Pos += 4;
    CHECK (Pos + Chunk <= LzLen, "%s block runs past the end", Base);
    CHECK (BhLz4Block (&Lz[Pos], Chunk, Out, 8 * 1024 * 1024, &Produced), "%s block", Base);
    CHECK (Total + Produced <= OrigLen && memcmp (Out, &Orig[Total], Produced) == 0,
           "%s block data at %zu", Base, Total);
    Total += Produced;
    Pos += Chunk;
  }
  CHECK (Total == OrigLen, "%s total %zu expected %zu", Base, Total, OrigLen);
  free (Out);
  free (Lz);
  free (Orig);
}

/* ---- cpio ---- */

#define COLLECT_MAX  64

typedef struct {
  char      Names[COLLECT_MAX][BH_CPIO_NAME_MAX + 1];
  uint32_t  Modes[COLLECT_MAX];
  uint32_t  Nlinks[COLLECT_MAX];
  uint8_t  *Bodies[COLLECT_MAX];
  size_t    Sizes[COLLECT_MAX];
  int       Count;
} COLLECT;

static BH_CPIO_WANT CollectWant (VOID *Ctx, CONST CHAR8 *Name, CONST BH_CPIO_HDR *Hdr)
{
  (void)Ctx;
  (void)Name;
  return (Hdr->FileSize <= 65536) ? BhCpioWantBody : BhCpioWantNone;
}

static BOOLEAN CollectEntry (VOID *Ctx, CONST CHAR8 *Name, CONST BH_CPIO_HDR *Hdr,
                             CONST UINT8 *Body)
{
  COLLECT  *C = Ctx;
  int       I = C->Count;

  if (I >= COLLECT_MAX) {
    return FALSE;
  }
  snprintf (C->Names[I], sizeof (C->Names[I]), "%s", Name);
  C->Modes[I] = Hdr->Mode;
  C->Nlinks[I] = Hdr->Nlink;
  C->Sizes[I] = Hdr->FileSize;
  if (Body != NULL && Hdr->FileSize != 0) {
    C->Bodies[I] = malloc (Hdr->FileSize);
    memcpy (C->Bodies[I], Body, Hdr->FileSize);
  }
  C->Count++;
  return TRUE;
}

static void CollectFree (COLLECT *C)
{
  int  I;

  for (I = 0; I < C->Count; I++) {
    free (C->Bodies[I]);
  }
  memset (C, 0, sizeof (*C));
}

static int CollectFind (COLLECT *C, const char *Plain)
{
  int  I, Found = -1;

  for (I = 0; I < C->Count; I++) {
    if (strcmp (BhCpioNormalizeName (C->Names[I]), Plain) == 0) {
      Found = I;
    }
  }
  return Found;
}

static void TestCpioGnu (const char *Dir)
{
  FILE            *Arc, *Exp;
  uint8_t         *Buf;
  size_t           ArcLen, Used;
  COLLECT          Col;
  BH_CPIO_READER   R;
  char             Line[512];

  Arc = OpenFile (Dir, "gnu.cpio");
  if (Arc == NULL) {
    printf ("GNU cpio not installed: archive interop test skipped\n");
    return;
  }
  Buf = Slurp (Arc, &ArcLen);

  memset (&Col, 0, sizeof (Col));
  BhCpioReaderInit (&R, CollectWant, CollectEntry, &Col);
  CHECK (BhCpioReaderFeed (&R, Buf, ArcLen, &Used), "gnu.cpio parses (%zu consumed of %zu)",
         Used, ArcLen);
  CHECK (BhCpioReaderAtRest (&R), "gnu.cpio rests at the end");
  Exp = OpenFile (Dir, "gnu.expected");
  CHECK (Exp != NULL, "gnu.expected present");
  while (Exp != NULL && fgets (Line, sizeof (Line), Exp) != NULL) {
    char     Rel[256], Kind[16], BodyName[320];
    long     Size;
    int      Found;
    uint8_t *Body;
    size_t   BodyLen;

    if (sscanf (Line, "%255s %15s %ld", Rel, Kind, &Size) != 3) {
      continue;
    }
    Found = CollectFind (&Col, Rel);
    CHECK (Found >= 0, "gnu: %s missing", Rel);
    if (Found < 0) {
      continue;
    }
    if (strcmp (Kind, "lnk") == 0) {
      CHECK ((Col.Modes[Found] & S_IFMT) == S_IFLNK, "gnu: %s is a symlink", Rel);
    } else {
      CHECK ((Col.Modes[Found] & S_IFMT) == S_IFREG, "gnu: %s is a regular file", Rel);
    }
    CHECK (Col.Sizes[Found] == (size_t)Size, "gnu: %s size %u expected %ld", Rel,
           (unsigned)Col.Sizes[Found], Size);
    snprintf (BodyName, sizeof (BodyName), "gnu.%s.body", Rel);
    for (char *P = BodyName; *P != '\0'; P++) {
      if (*P == '/') {
        *P = '_';
      }
    }
    Body = ReadVec (Dir, BodyName, &BodyLen);
    CHECK (Col.Sizes[Found] == (size_t)Size && Col.Sizes[Found] == BodyLen &&
           (BodyLen == 0 || memcmp (Col.Bodies[Found], Body, BodyLen) == 0),
           "gnu: %s body", Rel);
    free (Body);
  }
  if (Exp != NULL) {
    fclose (Exp);
  }
  CollectFree (&Col);
  free (Buf);
}

static void TestCpioWriter (const char *Dir)
{
  static const char  *Want[] = { "kmod", "init", "init", "kmod/kmod.ko" };
  uint8_t            *Ref, *Hook, *Ko;
  size_t              RefLen, HookLen, KoLen, Used, I;
  BH_CPIO_WRITER      W;
  BH_CPIO_READER      R;
  COLLECT             Col;
  long                Before = BhTestLiveAllocations ();

  Ref = ReadVec (Dir, "w_ref.cpio", &RefLen);
  Hook = ReadVec (Dir, "hook.bin", &HookLen);
  Ko = ReadVec (Dir, "kmod.ko", &KoLen);

  BhCpioWriterInit (&W);
  BhCpioWriterAdd (&W, "kmod", S_IFDIR | 0755, 0, 0, 2, NULL, 0);
  BhCpioWriterAdd (&W, "init", S_IFLNK | 0777, 0, 0, 1, "x", 2);
  BhCpioWriterAdd (&W, "init", S_IFREG | 0755, 0, 0, 1, Hook, (UINT32)HookLen);
  BhCpioWriterAdd (&W, "kmod/kmod.ko", S_IFREG | 0644, 0, 0, 1, Ko, (UINT32)KoLen);
  BhCpioWriterFinish (&W);
  CHECK (!W.Failed, "writer succeeds");
  CHECK (W.Size == RefLen && memcmp (W.Data, Ref, W.Size) == 0,
         "writer output matches the reference archive (%u vs %zu)", (unsigned)W.Size, RefLen);
  CHECK ((W.Size & 3) == 0, "writer output is 4-aligned");

  /* what we wrote must read back, with the same names and bodies */
  memset (&Col, 0, sizeof (Col));
  BhCpioReaderInit (&R, CollectWant, CollectEntry, &Col);
  CHECK (BhCpioReaderFeed (&R, W.Data, W.Size, &Used) && Used == W.Size, "writer output parses");
  CHECK (BhCpioReaderAtRest (&R), "writer output rests");
  CHECK (Col.Count == 4, "writer output has 4 entries (%d)", Col.Count);
  for (I = 0; I < 4 && I < (size_t)Col.Count; I++) {
    CHECK (strcmp (Col.Names[I], Want[I]) == 0, "entry %zu name %s", I, Col.Names[I]);
  }
  CHECK (Col.Count == 4 && Col.Sizes[2] == HookLen && memcmp (Col.Bodies[2], Hook, HookLen) == 0,
         "writer init body");
  CHECK (Col.Count == 4 && (Col.Modes[0] & S_IFMT) == S_IFDIR && Col.Nlinks[0] == 2,
         "writer kmod is a directory");
  CollectFree (&Col);
  BhCpioWriterFree (&W);
  CHECK (BhTestLiveAllocations () == Before, "writer leaves nothing allocated");

  /* the reader's stop in front of compressed data, and NUL padding */
  BhCpioWriterInit (&W);
  BhCpioWriterAdd (&W, "init", S_IFREG | 0755, 0, 0, 1, "A", 1);
  BhCpioWriterFinish (&W);
  {
    static const uint8_t  Junk[] = { 0x1f, 0x8b, 0x08, 0x00, 'g', 'a', 'r', 'b', 'a', 'g', 'e' };
    uint8_t               *Blob = malloc (W.Size + sizeof (Junk));
    UINTN                  Out;

    memcpy (Blob, W.Data, W.Size);
    memcpy (&Blob[W.Size], Junk, sizeof (Junk));
    BhCpioReaderInit (&R, NULL, NULL, NULL);
    CHECK (BhCpioReaderFeed (&R, Blob, W.Size + sizeof (Junk), &Out) && Out == W.Size,
           "reader stops in front of compressed data (%zu)", (size_t)Out);
    CHECK (BhCpioReaderAtRest (&R), "reader rests in front of compressed data");
    free (Blob);
  }
  BhCpioWriterFree (&W);
  {
    static const uint8_t  Pad[] = { 0, 0, 0, 0, 'x' };
    static const uint8_t  Odd[] = { 0, 0, 0, '0', '7', '0', '7', '0', '1', '0' };
    UINTN                 Out;

    BhCpioReaderInit (&R, NULL, NULL, NULL);
    CHECK (BhCpioReaderFeed (&R, Pad, sizeof (Pad), &Out) && Out == 4, "NUL padding skipped");
    BhCpioReaderInit (&R, NULL, NULL, NULL);
    CHECK (!BhCpioReaderFeed (&R, Odd, sizeof (Odd), &Out), "broken padding rejected");
    /* the same bytes one byte into the stream end on a boundary Linux accepts */
    BhCpioReaderInit (&R, NULL, NULL, NULL);
    R.Offset = 1;
    Out = 99;
    CHECK (BhCpioReaderFeed (&R, Odd, sizeof (Odd), &Out) && Out == sizeof (Odd),
           "padding is aligned the way Linux counts it (%zu)", (size_t)Out);
  }
  free (Ref);
  free (Hook);
  free (Ko);
}

/* ---- initrd ---- */

static void TestInitrd (const char *Dir)
{
  FILE   *M = OpenFile (Dir, "initrd.manifest");
  char    Line[1024];
  uint8_t *Hook, *Ko;
  size_t  HookLen, KoLen;

  CHECK (M != NULL, "initrd.manifest present");
  if (M == NULL) {
    return;
  }
  Hook = ReadVec (Dir, "hook.bin", &HookLen);
  Ko = ReadVec (Dir, "kmod.ko", &KoLen);
  while (fgets (Line, sizeof (Line), M) != NULL) {
    char            Name[128], BcText[16], OffText[64], Kind[16], BodyName[512];
    int             ScanOk;
    size_t          Len, BootOff = 0, BodyLen = 0;
    uint8_t        *Blob, *Body = NULL;
    BOOLEAN         Ok, BcOk;
    BH_INITRD_INIT  Init;
    long            Before = BhTestLiveAllocations ();

    if (sscanf (Line, "initrd %127s %15s %63s %d %15s %511s", Name, BcText, OffText, &ScanOk,
                Kind, BodyName) != 6) {
      continue;
    }
    Blob = ReadVec (Dir, Name, &Len);
    if (strcmp (BodyName, "-") != 0) {
      Body = ReadVec (Dir, BodyName, &BodyLen);
    }

    /* "ok": a trailer that checks out; "none": nothing to find; "bad": a
     * trailer Linux would reject and leave inside the initrd */
    Ok = BhInitrdFindBootconfig (Blob, Len, &BootOff);
    BcOk = (BOOLEAN)(strcmp (BcText, "ok") == 0);
    if (BcOk) {
      CHECK (Ok && BootOff == (size_t)strtoul (OffText, NULL, 10),
             "%s bootconfig detection %d offset %zu expected %s", Name, Ok, BootOff, OffText);
    } else if (strcmp (BcText, "none") == 0) {
      CHECK (Ok && BootOff == Len, "%s no bootconfig: %d offset %zu of %zu", Name, Ok, BootOff, Len);
    } else {
      CHECK (!Ok, "%s bad bootconfig accepted", Name);
    }
    Ok = BhInitrdScan (Blob, BootOff, &Init);
    CHECK (Ok == (BOOLEAN)(ScanOk != 0), "%s scan %d expected %d", Name, Ok, ScanOk);
    if (ScanOk) {
      uint32_t  WantType = (strcmp (Kind, "lnk") == 0) ? S_IFLNK : S_IFREG;

      CHECK ((Init.Mode & S_IFMT) == WantType, "%s init type %o", Name, Init.Mode);
      CHECK (Init.BodySize == BodyLen && (BodyLen == 0 ||
             memcmp (Init.Body, Body, BodyLen) == 0), "%s init body (%u vs %zu)", Name,
             (unsigned)Init.BodySize, BodyLen);
      CHECK (Init.Uid == 0 && Init.Gid == 0, "%s init owner", Name);
    } else {
      CHECK (Init.Body == NULL && !Init.Found, "%s leaves no init behind", Name);
    }
    CHECK (BhTestLiveAllocations () == Before + (Init.Body != NULL ? 1 : 0),
           "%s scan leak (%ld vs %ld)", Name, BhTestLiveAllocations (), Before);

    if (ScanOk) {
      /* full round trip: A (ours) + B (init.real) in front of the bootconfig */
      BH_CPIO_WRITER  A, B;
      size_t          NewSize, ALen, BLen, Prefix;
      uint8_t        *New;
      FILE           *Out;
      char           *P;

      BhCpioWriterInit (&A);
      BhCpioWriterAdd (&A, "init", S_IFLNK | 0777, 0, 0, 1, "x", 2);
      BhCpioWriterAdd (&A, "init", S_IFREG | 0755, 0, 0, 1, Hook, (UINT32)HookLen);
      BhCpioWriterAdd (&A, "kmod", S_IFDIR | 0755, 0, 0, 2, NULL, 0);
      BhCpioWriterAdd (&A, "kmod/kmod.ko", S_IFREG | 0644, 0, 0, 1, Ko, (UINT32)KoLen);
      BhCpioWriterFinish (&A);
      CHECK (!A.Failed, "%s payload archive", Name);
      CHECK (BhInitrdBuildInitReal (&Init, &B), "%s init.real archive", Name);
      ALen = A.Size;
      BLen = B.Size;
      NewSize = BhInitrdNewSize (Len, BootOff, ALen, BLen);
      Prefix = ((BootOff + 3) & ~(size_t)3) + 4;
      CHECK (NewSize != 0 && NewSize == Prefix + ALen + BLen + (Len - BootOff),
             "%s new size %zu", Name, NewSize);
      /* the NUL run must close an unterminated LZ4 legacy stream with a zero
       * block size (unlz4() stops without consuming it) and land A on the
       * 4-byte grid this_header is counted on: at least four NULs, at most
       * seven, and all of them actually zero */
      CHECK ((Prefix & 3) == 0 && Prefix - BootOff >= 4 && Prefix - BootOff <= 7,
             "%s pad %zu behind offset %zu", Name, Prefix - BootOff, BootOff);
      New = malloc (NewSize);
      BhInitrdAssemble (New, Blob, Len, BootOff, A.Data, ALen, B.Data, BLen);
      if (NewSize != 0) {
        size_t  Pad;
        int     PadOk = 1;

        for (Pad = BootOff; Pad < Prefix; Pad++) {
          if (New[Pad] != 0) {
            PadOk = 0;
            break;
          }
        }
        CHECK (PadOk, "%s pad byte %zu is 0x%02x", Name, Pad, New[Pad]);
      }
      CHECK (memcmp (New, Blob, BootOff) == 0, "%s original archives preserved", Name);
      CHECK (memcmp (&New[Prefix], A.Data, ALen) == 0 &&
             memcmp (&New[Prefix + ALen], B.Data, BLen) == 0, "%s fragments placed", Name);
      CHECK (memcmp (&New[Prefix + ALen + BLen], &Blob[BootOff], Len - BootOff) == 0,
             "%s bootconfig preserved and last", Name);
      if (BcOk) {
        size_t  Off2 = 0;

        CHECK (BhInitrdFindBootconfig (New, NewSize, &Off2) && Off2 == Prefix + ALen + BLen,
               "%s bootconfig still found at the end", Name);
      }
      /* the result must be refused as input: it already carries our names */
      BhInitrdInitClear (&Init);
      CHECK (!BhInitrdScan (New, BcOk ? Prefix + ALen + BLen : NewSize, &Init),
             "%s assembled initrd is not hooked twice", Name);

      P = malloc (strlen (Dir) + strlen (Name) + 16);
      sprintf (P, "%s/assembled_%s", Dir, Name + 2);
      Out = fopen (P, "wb");
      if (Out == NULL || fwrite (New, 1, NewSize, Out) != NewSize) {
        printf ("FAIL cannot write %s\n", P);
        exit (2);
      }
      fclose (Out);
      free (P);
      free (New);
      BhCpioWriterFree (&A);
      BhCpioWriterFree (&B);
      CHECK (BhTestLiveAllocations () == Before, "%s leak after assembly (%ld vs %ld)", Name,
             BhTestLiveAllocations (), Before);
    }
    BhInitrdInitClear (&Init);
    CHECK (BhTestLiveAllocations () == Before, "%s leak after cleanup", Name);
    free (Blob);
    free (Body);
  }
  fclose (M);
  free (Hook);
  free (Ko);
}

/* ---- name normalisation ---- */

static void TestNames (void)
{
  CHECK (strcmp (BhCpioNormalizeName ("init"), "init") == 0, "name init");
  CHECK (strcmp (BhCpioNormalizeName ("./init"), "init") == 0, "name ./init");
  CHECK (strcmp (BhCpioNormalizeName ("././init"), "init") == 0, "name ././init");
  CHECK (strcmp (BhCpioNormalizeName ("/init"), "init") == 0, "name /init");
  CHECK (strcmp (BhCpioNormalizeName (".init"), ".init") == 0, "name .init");
  CHECK (strcmp (BhCpioNormalizeName ("../init"), "../init") == 0, "name ../init");
  CHECK (strcmp (BhCpioNormalizeName ("init.real"), "init.real") == 0, "name init.real");
}

int main (int argc, char **argv)
{
  char  *Dir;
  FILE  *M;
  char   Line[1024];

  if (argc != 2) {
    printf ("usage: %s <vector-dir>\n", argv[0]);
    return 2;
  }
  Dir = argv[1];
  M = OpenFile (Dir, "manifest");
  if (M == NULL) {
    printf ("FAIL manifest missing\n");
    return 2;
  }
  while (fgets (Line, sizeof (Line), M) != NULL) {
    char   Kind[32], A[256], B[256], Orig[272];
    long   N = 0;

    if (sscanf (Line, "%31s %255s %255s %ld", Kind, A, B, &N) < 2) {
      continue;
    }
    /* the second word is the data set; the reference bytes are <set>.orig */
    snprintf (Orig, sizeof (Orig), "%s.orig", B);
    if (strcmp (Kind, "deflate") == 0) {
      TestDeflate (Dir, A, Orig, N);
    } else if (strcmp (Kind, "baddeflate") == 0) {
      TestBadDeflate (Dir, A);
    } else if (strcmp (Kind, "gzip") == 0) {
      TestGzip (Dir, A, Orig, N);
    } else if (strcmp (Kind, "lz4") == 0) {
      TestLz4Block (Dir, A, Orig);
    } else if (strcmp (Kind, "lz4legacy") == 0) {
      TestLz4Legacy (Dir, A, Orig);
    }
  }
  fclose (M);
  TestCpioGnu (Dir);
  TestCpioWriter (Dir);
  TestNames ();
  TestInitrd (Dir);
  CHECK (BhTestLiveAllocations () == 0, "allocations left open: %ld", BhTestLiveAllocations ());
  printf ("%d checks passed, %d failed\n", gPass, gFail);
  return (gFail != 0) ? 1 : 0;
}
