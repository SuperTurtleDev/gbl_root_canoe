#!/usr/bin/env python3
"""Generates the host-test vectors for the BootHookApp core modules.

Usage: gen_vectors.py <out-dir>

Everything is produced with independent implementations (zlib, liblz4, GNU
cpio) so the C decoder under test is compared against reference output.
"""

import ctypes
import os
import random
import shutil
import struct
import subprocess
import sys
import zlib

LZ4_MAGIC = 0x184C2102
BOOTCONFIG_MAGIC = b"#BOOTCONFIG\n"


# ---------------------------------------------------------------- data sets
def make_data():
    rng = random.Random(20261222)
    sets = {}
    sets["empty"] = b""
    for n in (1, 2, 3, 7, 17, 100, 600):
        sets["tiny%d" % n] = bytes(rng.getrandbits(8) for _ in range(n))
    words = [b"androidboot.", b"property=", b"/system/bin/init\n", b"first_stage\n",
             b"vendor_ramdisk\x00", b"on post-fs-data\n", b"mount ext4\n"]
    text = b"".join(rng.choice(words) for _ in range(40000))
    sets["text"] = text[:300000]
    sets["random"] = bytes(rng.getrandbits(8) for _ in range(256 * 1024))
    # Long runs -> long matches at distance 1; far repeats -> distances near 32K.
    far = bytearray()
    while len(far) < 5 * 1024 * 1024:
        chunk = bytes(rng.getrandbits(8) for _ in range(rng.randint(1, 3000)))
        far += chunk
        far += b"\x00" * rng.randint(0, 40000)
        if chunk:
            far += chunk  # a match that reaches tens of KB back
    sets["far"] = bytes(far)
    mixed = bytearray()
    while len(mixed) < 5 * 1024 * 1024:
        r = rng.random()
        if r < 0.3:
            mixed += b"A" * rng.randint(1, 5000)
        elif r < 0.6 and len(mixed) > 100:
            back = rng.randint(1, min(32768, len(mixed)))
            ln = rng.randint(3, 600)
            for i in range(ln):
                mixed.append(mixed[-back])
        else:
            mixed += bytes(rng.getrandbits(8) for _ in range(rng.randint(1, 2000)))
    sets["mixed"] = bytes(mixed)
    sets["zeros"] = b"\x00" * (3 * 1024 * 1024)
    # Data that reaches the output limit of one flush several times over with
    # a single stored block is impossible (stored blocks cap at 65535 bytes),
    # so add a big highly compressible stream instead.
    sets["big"] = bytes(rng.getrandbits(8) for _ in range(70000)) * 40
    return sets


# ---------------------------------------------------------------- deflate / gzip
def deflate_variants(data):
    out = {}
    for level in (0, 1, 6, 9):
        for wbits in (-15, -9, -12):
            c = zlib.compressobj(level, zlib.DEFLATED, wbits)
            blob = c.compress(data) + c.flush()
            out["l%d_w%d" % (level, -wbits)] = blob
    for strat, name in ((zlib.Z_FIXED, "fixed"), (zlib.Z_RLE, "rle"),
                        (zlib.Z_HUFFMAN_ONLY, "huff")):
        c = zlib.compressobj(6, zlib.DEFLATED, -15, 9, strat)
        out[name] = c.compress(data) + c.flush()
    return out


def raw_deflate(data, level=6):
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def gzip_member(deflate_blob, data, mtime=0, fname=None, fextra=None, fcomment=None,
                fhcrc=False):
    flg = 0
    extra = b""
    if fextra is not None:
        flg |= 0x04
        extra += struct.pack("<H", len(fextra)) + fextra
    if fname is not None:
        flg |= 0x08
        extra += fname + b"\x00"
    if fcomment is not None:
        flg |= 0x10
        extra += fcomment + b"\x00"
    if fhcrc:
        flg |= 0x02
        extra += struct.pack("<H", zlib.crc32(b"\x1f\x8b\x08%c" % flg) & 0xFFFF)
    head = struct.pack("<3B B I 2B", 0x1F, 0x8B, 8, flg, mtime, 0, 3)
    return head + extra + deflate_blob + struct.pack("<II", zlib.crc32(data) & 0xFFFFFFFF,
                                                     len(data) & 0xFFFFFFFF)


# ---------------------------------------------------------------- lz4
class Lz4:
    def __init__(self):
        self.lib = ctypes.CDLL("liblz4.so.1")
        self.lib.LZ4_compress_default.argtypes = [ctypes.c_char_p, ctypes.c_char_p,
                                                  ctypes.c_int, ctypes.c_int]
        self.lib.LZ4_compress_fast.argtypes = [ctypes.c_char_p, ctypes.c_char_p,
                                               ctypes.c_int, ctypes.c_int, ctypes.c_int]

    def block(self, data, acceleration=None):
        bound = len(data) + len(data) // 255 + 64
        dst = ctypes.create_string_buffer(bound)
        if acceleration is None:
            n = self.lib.LZ4_compress_default(data, dst, len(data), bound)
        else:
            n = self.lib.LZ4_compress_fast(data, dst, len(data), bound, acceleration)
        assert n > 0
        return dst.raw[:n]


def lz4_legacy(blocks, end_mark=True):
    """Legacy container: magic, then [u32 size][block] per block. The Android
    tools write them without the trailing u32 zero that lz4 -l adds, so the
    kernel's unlz4() walks straight on into whatever follows the last block."""
    out = struct.pack("<I", LZ4_MAGIC)
    for b in blocks:
        out += struct.pack("<I", len(b)) + b
    if end_mark:
        out += struct.pack("<I", 0)
    return out


# ---------------------------------------------------------------- cpio (newc)
def cpio_nalign(n):
    return ((n + 1) & ~3) + 2


def cpio_archive(entries, pad_to=512, first_ino=7, mtime=1700000000):
    """entries: list of (name, mode, uid, gid, nlink, data)."""
    out = bytearray()
    for ino, (name, mode, uid, gid, nlink, data) in enumerate(entries, start=first_ino):
        name_b = name.encode() + b"\x00"
        start = len(out)
        fields = [ino, mode, uid, gid, nlink, mtime, len(data), 0, 0, 0, 0,
                  len(name_b), 0]
        out += b"070701" + b"".join(b"%08x" % f for f in fields)
        out += name_b + b"\x00" * (cpio_nalign(len(name_b)) - len(name_b))
        out += data
        next_hdr = (start + 110 + cpio_nalign(len(name_b)) + len(data) + 3) & ~3
        out += b"\x00" * (next_hdr - len(out))
    start = len(out)
    name_b = b"TRAILER!!!\x00"
    out += b"070701" + b"".join(b"%08x" % f for f in (0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                                                        len(name_b), 0))
    out += name_b + b"\x00" * (cpio_nalign(len(name_b)) - len(name_b))
    out += b"\x00" * (((start + 110 + cpio_nalign(len(name_b)) + 3) & ~3) - len(out))
    out += b"\x00" * (-len(out) % pad_to)
    return bytes(out)


def bootconfig(text, grub_shift=0, corrupt_sum=False):
    body = text.encode()
    body += b"\x00" * (-len(body) % 4)
    total = sum(body) & 0xFFFFFFFF
    if corrupt_sum:
        total ^= 0x5A
    trailer = struct.pack("<II", len(body), total) + BOOTCONFIG_MAGIC
    # Grub pads the whole initrd up to a multiple of four: NULs behind the trailer
    return body + trailer + b"\x00" * grub_shift


S_IFREG, S_IFLNK, S_IFDIR = 0o100000, 0o120000, 0o40000


def bootconfig_offset(blob):
    """Offset of the bootconfig, or None when the trailer is absent or bad."""
    for i in range(4):
        magic = len(blob) - 12 - i
        if magic >= 8 and blob[magic:magic + 12] == BOOTCONFIG_MAGIC:
            size, csum = struct.unpack_from("<II", blob, magic - 8)
            start = magic - 8 - size
            if start < 0 or (sum(blob[start:magic - 8]) & 0xFFFFFFFF) != csum:
                return None
            return start
    return None


# ---------------------------------------------------------------- main
def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    rng = random.Random(1)
    lz4 = Lz4()
    manifest = []

    data = make_data()
    for name, blob in data.items():
        orig = os.path.join(out, "%s.orig" % name)
        with open(orig, "wb") as f:
            f.write(blob)
        for tag, packed in deflate_variants(blob).items():
            base = "d_%s_%s" % (name, tag)
            with open(os.path.join(out, base + ".def"), "wb") as f:
                f.write(packed)
            manifest.append("deflate %s %s %d" % (base, name, len(packed)))
            if tag in ("l6_w15", "fixed", "rle") and len(packed) > 3:
                for cut in sorted({len(packed) // 2, len(packed) - 1, len(packed) - 2}):
                    with open(os.path.join(out, "%s_cut%d.def" % (base, cut)), "wb") as f:
                        f.write(packed[:cut])
                    manifest.append("baddeflate %s_cut%d" % (base, cut))
            if tag == "l6_w15":
                with open(os.path.join(out, base + ".tail.def"), "wb") as f:
                    f.write(packed + bytes(rng.getrandbits(8) for _ in range(7)))
                manifest.append("deflate %s.tail %s %d" % (base, name, len(packed)))
        # gzip members: plain, with every optional field, and 4-aligned like Grub
        raw = raw_deflate(blob)
        members = {
            "g_%s_plain" % name: gzip_member(raw, blob, mtime=1234567),
            "g_%s_names" % name: gzip_member(raw, blob, mtime=7, fname=b"ramdisk.img",
                                             fextra=b"\x01\x02\x03\x04", fcomment=b"hello",
                                             fhcrc=True),
        }
        if len(blob) > 64:
            # Grub pads an initrd to 4 bytes: NULs behind the member, not part of it
            members["g_%s_names_shift" % name] = gzip_member(raw, blob, fname=b"x") + b"\x00" * 3
            consumed_shift = len(members["g_%s_names_shift" % name]) - 3
        for base, member in members.items():
            with open(os.path.join(out, base + ".gz"), "wb") as f:
                f.write(member)
            manifest.append("gzip %s %s %d" % (base, name, consumed_shift
                                                if base.endswith("_shift") else len(member)))
        # LZ4 blocks at several accelerations, plus a legacy container
        for acc in (None, 64, 65535):
            blk = lz4.block(blob, acc)
            base = "z_%s_a%s" % (name, "def" if acc is None else acc)
            with open(os.path.join(out, base + ".lz4"), "wb") as f:
                f.write(blk)
            manifest.append("lz4 %s %s" % (base, name))
        chunk = 1024 * 1024
        blocks = [lz4.block(blob[i:i + chunk]) for i in range(0, len(blob), chunk)] or [b""]
        if blob:
            with open(os.path.join(out, "c_%s.lz4" % name), "wb") as f:
                f.write(lz4_legacy(blocks))
            manifest.append("lz4legacy c_%s %s" % (name, name))

    # ---- GNU cpio interop
    if shutil.which("cpio"):
        root = os.path.join(out, "gnu_tree")
        os.makedirs(os.path.join(root, "kmod"), exist_ok=True)
        files = {"init": b"#!/bin/sh\n", "init.real": b"\x7fELF ORIGINAL",
                 "kmod/a.ko": bytes(range(256)) * 3, "empty": b""}
        for rel, content in files.items():
            with open(os.path.join(root, rel), "wb") as f:
                f.write(content)
        os.symlink("/system/bin/init", os.path.join(root, "link"))
        listing = subprocess.run("find . | cpio -o -H newc 2>/dev/null", shell=True,
                                 cwd=root, stdout=subprocess.PIPE, check=True).stdout
        with open(os.path.join(out, "gnu.cpio"), "wb") as f:
            f.write(listing)
        expected = {rel: content for rel, content in files.items()}
        expected["link"] = b"/system/bin/init"
        with open(os.path.join(out, "gnu.expected"), "w") as f:
            for rel, content in sorted(expected.items()):
                f.write("%s %s %d\n" % (rel, "lnk" if rel == "link" else "reg", len(content)))
                with open(os.path.join(out, "gnu.%s.body" % rel.replace("/", "_")), "wb") as g:
                    g.write(content)
        manifest.append("cpio gnu gnu.expected")

    # ---- synthetic initrds
    hook = b"\x7fELF" + bytes(rng.getrandbits(8) for _ in range(8192))
    with open(os.path.join(out, "hook.bin"), "wb") as f:
        f.write(hook)
    ko = bytes(rng.getrandbits(8) for _ in range(50000))
    with open(os.path.join(out, "kmod.ko"), "wb") as f:
        f.write(ko)

    init_symlink = ("init", S_IFLNK | 0o777, 0, 0, 1, b"/system/bin/init\x00")
    vendor = [("lib/modules/a.ko", S_IFREG | 0o644, 0, 0, 1, b"\x7fELFKO" * 50),
              ("fstab.qcom", S_IFREG | 0o644, 0, 0, 1, b"/dev/block/bootdevice/by-name/system /system ext4 ro\n"),
              ("first_stage_ramdisk", S_IFDIR | 0o755, 0, 0, 2, b"")]
    generic = [("init", S_IFLNK | 0o777, 0, 0, 1, b"/system/bin/init\x00"),
               ("system/bin/init", S_IFREG | 0o755, 0, 0, 1, b"\x7fELF REAL INIT" * 1000),
               ("system/etc/init/hw/init.rc", S_IFREG | 0o644, 0, 0, 1, b"on early-init\n")]
    big_init = [("init", S_IFREG | 0o755, 0, 0, 1, b"\x7fELF BIG" * 150000)]  # 1.2 MB
    text = "androidboot.hardware=qcom\nandroidboot.slot_suffix=_a\n"
    cases = []

    def add(name, segments, tail=b"", expect=None, note=""):
        blob = b"".join(segments) + tail
        with open(os.path.join(out, "i_%s.bin" % name), "wb") as f:
            f.write(blob)
        cases.append((name, blob, expect, note))

    g = lambda b: gzip_member(raw_deflate(b), b)
    l4 = lambda b: lz4_legacy([lz4.block(b[i:i + 1024 * 1024])
                               for i in range(0, len(b), 1024 * 1024)] or [b""])
    bc = bootconfig(text)
    add("basic", [l4(cpio_archive(vendor)), g(cpio_archive(generic))], bc,
        expect=("lnk", init_symlink[5]))
    # vendor ramdisk of several fragments, then init_boot (the v4 layout)
    frag = cpio_archive([("lib/modules/b.ko", S_IFREG | 0o644, 0, 0, 1, b"KO2" * 10)])
    add("v4fragments", [l4(cpio_archive(vendor)), l4(frag), g(cpio_archive(generic))], bc,
        expect=("lnk", init_symlink[5]))
    # last archive wins: a real init first, then a symlink one
    add("lastwins", [g(cpio_archive(big_init)), l4(cpio_archive(generic))], bc,
        expect=("lnk", init_symlink[5]))
    add("lastwins2", [l4(cpio_archive(generic)), g(cpio_archive(big_init))], bc,
        expect=("reg", big_init[0][5]))
    # recovery ramdisk between vendor and init_boot, a kernel-less recovery boot
    add("recovery", [l4(cpio_archive(vendor)), g(cpio_archive(big_init)), g(cpio_archive(generic))],
        bc, expect=("lnk", init_symlink[5]))
    add("bcgrub", [l4(cpio_archive(generic))], bootconfig(text, grub_shift=3),
        expect=("lnk", init_symlink[5]))
    add("bcbig", [g(cpio_archive(generic))], bootconfig("k=v\n" * 20000),
        expect=("lnk", init_symlink[5]))
    # no bootconfig (header v0-v3): with and without trailing padding
    v3 = l4(cpio_archive([("init", S_IFREG | 0o755, 0, 0, 1, b"\x7fELF SMALL")]))
    add("v3", [v3], expect=("reg", b"\x7fELF SMALL"))
    add("v3pad", [v3], tail=b"\x00" * 5, expect=("reg", b"\x7fELF SMALL"))
    # uncompressed ramdisk at the top level, then a compressed one
    add("raw", [cpio_archive(vendor), g(cpio_archive(generic))], bc,
        expect=("lnk", init_symlink[5]))
    add("rawonly", [cpio_archive([("init", S_IFREG | 0o750, 0, 0, 1, b"RAW")])],
        expect=("reg", b"RAW"))
    # a hardlink leader is fine; a follower has no data of its own
    add("hlleader", [g(cpio_archive([("init", S_IFREG | 0o755, 0, 0, 2, b"LEADER"),
                                     ("sbin/init", S_IFREG | 0o755, 0, 0, 2, b"")]))], bc,
        expect=("reg", b"LEADER"))
    add("hlfollower", [g(cpio_archive([("sbin/init", S_IFREG | 0o755, 0, 0, 2, b"DATA"),
                                       ("init", S_IFREG | 0o755, 0, 0, 2, b"")]))], bc,
        expect=None)
    add("emptyinit", [g(cpio_archive([("init", S_IFREG | 0o755, 0, 0, 1, b"")]))], bc,
        expect=("reg", b""))
    add("nopadentry", [g(cpio_archive([("a", S_IFREG | 0o644, 0, 0, 1, b"x"),
                                       ("init", S_IFREG | 0o755, 0, 0, 1, b"Y")]))], bc,
        expect=("reg", b"Y"))
    # failures
    add("collision", [g(cpio_archive(generic + [("init.real", S_IFREG | 0o755, 0, 0, 1, b"X")]))],
        bc, expect=None)
    add("kmodcollision", [g(cpio_archive(generic + [("kmod", S_IFDIR | 0o755, 0, 0, 2, b"")]))],
        bc, expect=None)
    add("dirinit", [g(cpio_archive([("init", S_IFDIR | 0o755, 0, 0, 2, b"")]))], bc, expect=None)
    add("noinit", [g(cpio_archive(vendor))], bc, expect=None)
    add("zstd", [g(cpio_archive(generic)), b"\x28\xb5\x2f\xfd" + bytes(64)], bc, expect=None)
    add("junk", [g(cpio_archive(generic)), b"garbage"], bc, expect=None)
    add("misaligned", [g(cpio_archive(generic)), b"\x00\x00070701"], bc, expect=None)
    add("bcbadsum", [g(cpio_archive(generic))], bootconfig(text, corrupt_sum=True), expect=None)
    add("bcbadsize", [g(cpio_archive(generic))],
        struct.pack("<II", 0x7FFFFFFF, 0) + BOOTCONFIG_MAGIC, expect=None)
    add("bcbigmagic", [g(cpio_archive(generic))], b"k=v\n" * 4000 + b"   " + BOOTCONFIG_MAGIC,
        expect=None)  # magic but no header: the size field would be text
    add("truncatedlz4", [l4(cpio_archive(generic))[:-40]], bc, expect=None)
    add("truncatedgzip", [g(cpio_archive(generic))[:-50]], bc, expect=None)
    # multiple archives inside one compressed stream (allowed: back to back)
    two = cpio_archive(generic) + cpio_archive([("init", S_IFREG | 0o755, 0, 0, 1, b"SECOND")])
    add("twoarchives", [g(two)], bc, expect=("reg", b"SECOND"))
    # an entry whose name does not fit: Linux skips it and carries on
    longname = cpio_archive([("d/" + "x" * 300, S_IFREG | 0o644, 0, 0, 1, b"L"),
                             ("init", S_IFREG | 0o755, 0, 0, 1, b"LONGNAME")])
    add("longname", [g(longname)], bc, expect=("reg", b"LONGNAME"))
    # a symlink /init with a target longer than PATH_MAX is dropped by do_header()
    add("longsymlink", [g(cpio_archive(generic)),
                        g(cpio_archive([("init", S_IFLNK | 0o777, 0, 0, 1, b"t" * 5000 + b"\x00")]))],
        bc, expect=("lnk", init_symlink[5]))
    # "./" and "/" prefixed names, as GNU cpio writes them
    add("dotted", [g(cpio_archive([("./init", S_IFREG | 0o755, 0, 0, 1, b"DOT"),
                                   ("/init", S_IFREG | 0o700, 0, 0, 1, b"SLASH")]))], bc,
        expect=("reg", b"SLASH"))
    # raw cpio, a compressed archive, then raw cpio again on a 4-byte boundary
    first = cpio_archive(vendor)
    middle = g(cpio_archive(generic))
    third = cpio_archive([("init", S_IFREG | 0o750, 0, 0, 1, b"THIRD")])
    add("rawgzipraw", [first, middle, b"\x00" * (-(len(first) + len(middle)) % 4), third], bc,
        expect=("reg", b"THIRD"))
    # an odd-sized compressed archive right in front of a raw one is fatal
    add("rawgziprawodd", [first, middle + b"\x00", third], bc, expect=None)
    # a v3-style initrd made of three lz4 fragments and no bootconfig
    add("v3multi", [l4(cpio_archive(vendor)), l4(frag), l4(cpio_archive(generic))],
        expect=("lnk", init_symlink[5]))

    # ---- lz4-legacy streams without the zero end mark, exactly as the Android
    # ramdisk tools write them: unlz4() takes the u32 behind the last block for
    # a block size, so whatever follows has to give it a zero to stop on. The
    # hook supplies that in the NUL run in front of A.
    l4n = lambda b: lz4_legacy([lz4.block(b[i:i + 1024 * 1024])
                                for i in range(0, len(b), 1024 * 1024)] or [b""],
                               end_mark=False)
    # the device layout: vendor ramdisk and init_boot ramdisk back to back, the
    # bootconfig text right behind the last block ("andr..." is what the kernel
    # would read as a block size if it ever got that far unhooked)
    add("noendfrag", [l4n(cpio_archive(vendor)), l4n(frag), l4n(cpio_archive(generic))],
        bc, expect=("lnk", init_symlink[5]))
    add("noend", [g(cpio_archive(vendor)), l4n(cpio_archive(generic))], bc,
        expect=("lnk", init_symlink[5]))
    # a gzipped first fragment in front of an unterminated legacy stream
    add("noendgz", [g(cpio_archive(vendor)), l4n(cpio_archive(big_init))], bc,
        expect=("reg", big_init[0][5]))
    # raw cpio first, then the unterminated stream, and no bootconfig at all
    add("noendv3", [cpio_archive(vendor), l4n(cpio_archive(generic))],
        expect=("lnk", init_symlink[5]))
    # grub-style padding behind the trailer shifts the bootconfig alignment
    add("noendgrub", [l4n(cpio_archive(vendor)), l4n(cpio_archive(generic))],
        bootconfig(text, grub_shift=3), expect=("lnk", init_symlink[5]))

    with open(os.path.join(out, "initrd.manifest"), "w") as f:
        for name, blob, expect, note in cases:
            off = bootconfig_offset(blob)
            trailer = any(len(blob) >= 12 + i and blob[len(blob) - 12 - i:len(blob) - i] ==
                          BOOTCONFIG_MAGIC for i in range(4))
            bc = "ok" if off is not None else ("bad" if trailer else "none")
            if expect is None:
                scan_ok, kind, body = 0, "-", "-"
            else:
                scan_ok, kind = 1, expect[0]
                body = "i_%s.body" % name
                with open(os.path.join(out, body), "wb") as bf:
                    bf.write(expect[1])
            f.write("initrd i_%s.bin %s %s %d %s %s\n" %
                    (name, bc, "-" if off is None else str(off), scan_ok, kind, body))

    # a reference archive for the writer: same entries, same inode numbers
    ref = [("kmod", S_IFDIR | 0o755, 0, 0, 2, b""),
           ("init", S_IFLNK | 0o777, 0, 0, 1, b"x\x00"),
           ("init", S_IFREG | 0o755, 0, 0, 1, hook),
           ("kmod/kmod.ko", S_IFREG | 0o644, 0, 0, 1, ko)]
    with open(os.path.join(out, "w_ref.cpio"), "wb") as f:
        f.write(cpio_archive(ref, pad_to=4, first_ino=1, mtime=0))

    with open(os.path.join(out, "manifest"), "w") as f:
        f.write("\n".join(manifest) + "\n")
    print("vectors: %d" % (len(manifest) + len(cases)))


if __name__ == "__main__":
    main()
