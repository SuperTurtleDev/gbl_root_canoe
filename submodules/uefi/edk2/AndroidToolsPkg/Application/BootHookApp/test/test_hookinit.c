/** @file
 *  Host test of the changes hookinit makes to a module before init_module().
 *  Built from the payload's own source, it works on a real .ko given on the
 *  command line and writes the patched copy into the directory after it, for
 *  readelf and modinfo to look at.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BH_HOST_TEST 1
#undef NULL
#include "../init/hookinit.c"

static int  gFailed = 0;
static int  gChecks = 0;

#define CHECK(c, ...)  do { gChecks++; if (!(c)) { gFailed++; fprintf (stderr, "FAIL(%d): ", __LINE__); fprintf (stderr, __VA_ARGS__); fputc ('\n', stderr); } } while (0)

static unsigned char *
ReadFile (
  const char      *Path,
  unsigned long   *Size
  )
{
  FILE            *F = fopen (Path, "rb");
  unsigned char   *Buf;
  long            Len;

  if (!F || fseek (F, 0, SEEK_END)) {
    return NULL;
  }
  Len = ftell (F);
  fseek (F, 0, SEEK_SET);
  Buf = calloc (1, (size_t)Len + MODULE_SLACK);
  if (fread (Buf, 1, (size_t)Len, F) != (size_t)Len) {
    return NULL;
  }
  fclose (F);
  *Size = (unsigned long)Len;
  return Buf;
}

/* modinfo of a module file, the given field only */
static int
Modinfo (
  const char  *Path,
  const char  *Field,
  char        *Out,
  size_t      Cap
  )
{
  char  Cmd[512];
  FILE  *P;

  snprintf (Cmd, sizeof (Cmd), "modinfo -F %s '%s' 2>/dev/null", Field, Path);
  P = popen (Cmd, "r");
  if (!P) {
    return -1;
  }
  Out[0] = '\0';
  if (fgets (Out, (int)Cap, P) != NULL) {
    Out[strcspn (Out, "\n")] = '\0';
  }
  return pclose (P) == 0 ? (int)strlen (Out) : -1;
}

int
main (
  int    Argc,
  char   **Argv
  )
{
  unsigned char   *Buf;
  unsigned long   Size, Count, NewSize, OldSize;
  static struct UNDEF  U[MAX_UNDEF];
  char            Line[512], Out[512], A[512], B[512], Patched[1024];
  const char      *V;
  int             R;
  FILE            *F;

  if (Argc != 3) {
    fprintf (stderr, "usage: %s <module.ko> <out-dir>\n", Argv[0]);
    return 2;
  }
  Buf = ReadFile (Argv[1], &Size);
  CHECK (Buf != NULL, "cannot read %s", Argv[1]);
  if (!Buf) {
    return 1;
  }
  OldSize = Size;
  CHECK (ElfCheck (Buf, Size), "ElfCheck");
  Count = CollectUndef (Buf, Size, U, MAX_UNDEF);
  CHECK (Count >= 4 && Count < MAX_UNDEF, "undefined symbols: %lu", Count);
  printf ("undefined symbols: %lu (first: %s %s %s)\n", Count,
          U[0].Name, U[1].Name, U[2].Name);

  /* ---- /proc/kallsyms lines ---- */
  /* a kernel symbol */
  snprintf (Line, sizeof (Line), "ffff0000c0000000 T %s", U[0].Name);
  R = (int)ResolveLine (U, Count, Line, StrLen (Line));
  CHECK (R == 1, "kernel symbol line resolved %d", R);
  CHECK (Load16 (&U[0].Sym[SYM_SHNDX]) == SHN_ABS, "st_shndx %x", Load16 (&U[0].Sym[SYM_SHNDX]));
  CHECK (Load64 (&U[0].Sym[SYM_VALUE]) == 0xffff0000c0000000UL, "st_value %lx", Load64 (&U[0].Sym[SYM_VALUE]));
  CHECK (U[0].Name == NULL, "resolved entry still listed");
  /* the same name again further down: nothing left to do */
  R = (int)ResolveLine (U, Count, Line, StrLen (Line));
  CHECK (R == 0, "second occurrence resolved %d", R);
  /* a symbol with a suffix is looked up under what precedes it */
  snprintf (Line, sizeof (Line), "ffff0000c0000001 t %s$cfi_jt", U[1].Name);
  R = (int)ResolveLine (U, Count, Line, StrLen (Line));
  CHECK (R == 1, "suffixed symbol resolved %d", R);
  CHECK (Load64 (&U[1].Sym[SYM_VALUE]) == 0xffff0000c0000001UL, "st_value %lx", Load64 (&U[1].Sym[SYM_VALUE]));
  /* a hidden address is not bound */
  snprintf (Line, sizeof (Line), "0000000000000000 T %s", U[2].Name);
  R = (int)ResolveLine (U, Count, Line, StrLen (Line));
  CHECK (R == 0 && U[2].Name != NULL, "hidden address resolved %d", R);
  CHECK (Load16 (&U[2].Sym[SYM_SHNDX]) == SHN_UNDEF, "hidden entry changed");
  /* a module's symbol ends the kernel's part, and is not used */
  snprintf (Line, sizeof (Line), "ffff0000c0000003 T %s [some_module]", U[3].Name);
  R = (int)ResolveLine (U, Count, Line, StrLen (Line));
  CHECK (R == -1, "module symbol line returned %d", R);
  CHECK (U[3].Name != NULL && Load16 (&U[3].Sym[SYM_SHNDX]) == SHN_UNDEF, "module symbol was bound");
  /* malformed lines stop as well */
  R = (int)ResolveLine (U, Count, "garbage", 7);
  CHECK (R == -1, "garbage line returned %d", R);

  /* ---- vermagic ---- */
  V = FindVermagic (Buf, Size);
  CHECK (V != NULL, "no vermagic in the module");
  NewSize = Size;
  CHECK (Modinfo (Argv[1], "vermagic", A, sizeof (A)) > 0, "modinfo of the original");
  if (V) {
    CopyStr (B, V, sizeof (B));
    CHECK (StrCmp (A, B) == 0, "FindVermagic '%s', modinfo '%s'", B, A);
  }
  R = ReplaceVermagic (Buf, &NewSize, "1.2.3 SMP preempt mod_unload modversions aarch64");
  CHECK (R == 1, "ReplaceVermagic %d", R);
  CHECK (NewSize > OldSize && NewSize <= OldSize + MODULE_SLACK, "size %lu -> %lu", OldSize, NewSize);
  V = FindVermagic (Buf, NewSize);
  CHECK (V != NULL && StrCmp (V, "1.2.3 SMP preempt mod_unload modversions aarch64") == 0, "vermagic now '%s'", V ? V : "(none)");
  /* nothing else in .modinfo may have changed */
  CHECK (Modinfo (Argv[1], "license", A, sizeof (A)) > 0, "license of the original");
  snprintf (Patched, sizeof (Patched), "%s/patched.ko", Argv[2]);
  F = fopen (Patched, "wb");
  CHECK (F != NULL, "cannot write %s", Patched);
  if (F) {
    fwrite (Buf, 1, NewSize, F);
    fclose (F);
  }
  CHECK (Modinfo (Patched, "vermagic", B, sizeof (B)) > 0, "modinfo of the patched module");
  CHECK (StrCmp (B, "1.2.3 SMP preempt mod_unload modversions aarch64") == 0, "modinfo reads '%s'", B);
  CHECK (Modinfo (Argv[1], "license", A, sizeof (A)) > 0 && Modinfo (Patched, "license", B, sizeof (B)) > 0 && StrCmp (A, B) == 0,
         "license changed: '%s' -> '%s'", A, B);
  CHECK (Modinfo (Argv[1], "name", A, sizeof (A)) > 0 && Modinfo (Patched, "name", B, sizeof (B)) > 0 && StrCmp (A, B) == 0,
         "name changed: '%s' -> '%s'", A, B);
  CHECK (Modinfo (Argv[1], "depends", A, sizeof (A)) >= 0 && Modinfo (Patched, "depends", B, sizeof (B)) >= 0 && StrCmp (A, B) == 0,
         "depends changed: '%s' -> '%s'", A, B);
  /* replacing again replaces, and does not grow without bound */
  R = ReplaceVermagic (Buf, &NewSize, "9.9.9");
  CHECK (R == 1 && StrCmp (FindVermagic (Buf, NewSize), "9.9.9") == 0, "second replacement");
  CHECK (NewSize <= OldSize + 2 * MODULE_SLACK / 4, "size after the second replacement %lu", NewSize);

  /* ---- what the kernel says when it refuses a vermagic ---- */
  CHECK (ExtractRequiredVermagic (
           "6,123,456,-;ksuota: version magic '6.12.76-4k SMP' should be '6.12.58-foo SMP preempt'\n", Out, sizeof (Out)) == 1 &&
         StrCmp (Out, "6.12.58-foo SMP preempt") == 0, "ExtractRequiredVermagic: '%s'", Out);
  /* the newest one wins */
  CHECK (ExtractRequiredVermagic (
           "kernelsu: version magic 'a' should be 'old'\nkernelsu: version magic 'a' should be 'new'\n", Out, sizeof (Out)) == 1 &&
         StrCmp (Out, "new") == 0, "newest: '%s'", Out);
  CHECK (ExtractRequiredVermagic ("ksuota: Unknown symbol vfs_truncate (err -2)\n", Out, sizeof (Out)) == 0, "message without vermagic");
  CHECK (ExtractRequiredVermagic ("kernelsu: version magic 'a' should be ''\n", Out, sizeof (Out)) == 0, "empty requirement");
  CHECK (ExtractRequiredVermagic (NULL, Out, sizeof (Out)) == 0, "no log at all");

  printf ("%s: %d checks, %d failed (%s)\n", Argv[0], gChecks, gFailed, Patched);
  return gFailed != 0;
}
