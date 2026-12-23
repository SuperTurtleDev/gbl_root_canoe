#!/usr/bin/env python3
"""Independent check of the initrds test_core assembles.

Replays what Linux does with an initrd, with Python's own decompressors:
get_boot_config_from_initrd() (init/main.c) cuts the bootconfig off the end,
then unpack_to_rootfs() (init/initramfs.c) unpacks what is left. The rootfs
that comes out of the assembled initrd must be the original one with /init
swapped for the hook, the original kept as /init.real and the modules added.

Usage: verify_assembled.py <vector-dir> [name ...]
"""

import os
import struct
import sys
import zlib

S_IFMT, S_IFREG, S_IFLNK, S_IFDIR = 0o170000, 0o100000, 0o120000, 0o40000
S_IFBLK, S_IFCHR, S_IFIFO, S_IFSOCK = 0o060000, 0o020000, 0o010000, 0o140000
LZ4_MAGIC = 0x184C2102
LZ4_CHUNK = 8 << 20
BOOTCONFIG_MAGIC = b"#BOOTCONFIG\n"
PATH_MAX = 4096


def nalign(n):
    return ((n + 1) & ~3) + 2


# ---------------------------------------------------------------- decompressors
def lz4_block(src):
    """LZ4 block decoder, written from the format description in lz4 Block
    Format Specification. Raises on anything that does not decode cleanly."""
    out = bytearray()
    i = 0
    n = len(src)
    while True:
        if i >= n:
            raise ValueError("lz4: token missing")
        token = src[i]
        i += 1
        length = token >> 4
        if length == 15:
            while True:
                if i >= n:
                    raise ValueError("lz4: literal length truncated")
                s = src[i]
                i += 1
                length += s
                if s != 255:
                    break
        if i + length > n:
            raise ValueError("lz4: literals truncated")
        out += src[i:i + length]
        i += length
        if i == n:
            return bytes(out)
        if i + 2 > n:
            raise ValueError("lz4: offset truncated")
        offset = src[i] | (src[i + 1] << 8)
        i += 2
        if offset == 0 or offset > len(out):
            raise ValueError("lz4: bad match offset")
        length = token & 15
        if length == 15:
            while True:
                if i >= n:
                    raise ValueError("lz4: match length truncated")
                s = src[i]
                i += 1
                length += s
                if s != 255:
                    break
        length += 4
        if offset >= length:
            out += out[len(out) - offset:len(out) - offset + length]
        else:
            for _ in range(length):
                out.append(out[-offset])


def gunzip_member(data):
    """(decompressed, consumed) for the gzip member at the start of data.
    consumed counts like the kernel's gunzip(): header, deflate stream, and
    the 8-byte trailer that zlib_inflate() leaves untouched."""
    if len(data) < 18 or data[0] != 0x1F or data[1] != 0x8B or data[2] != 8:
        raise ValueError("gzip: bad header")
    flg = data[3]
    pos = 10
    if flg & 0x04:
        xlen = struct.unpack_from("<H", data, pos)[0]
        pos += 2 + xlen
    if flg & 0x08:
        pos = data.index(b"\x00", pos) + 1
    if flg & 0x10:
        pos = data.index(b"\x00", pos) + 1
    if flg & 0x02:
        pos += 2
    d = zlib.decompressobj(-15)
    out = d.decompress(data[pos:]) + d.flush()
    if not d.eof:
        raise ValueError("gzip: truncated deflate stream")
    if len(d.unused_data) < 8:
        raise ValueError("gzip: trailer missing")
    return out, pos + (len(data) - pos - len(d.unused_data)) + 8


# ---------------------------------------------------------------- unpack_to_rootfs
def resolve(name):
    """do_name() hands the raw cpio name to init_mkdir()/filp_open() while the
    kernel thread runs with / as its working directory, so "./init" and
    "/init" land on /init like the VFS resolves them."""
    parts = []
    for comp in name.split(b"/"):
        if comp == b"" or comp == b".":
            continue
        if comp == b".." and parts:
            parts.pop()
        else:
            parts.append(comp)
    return b"/".join(parts)


class Unpacker:
    """init/initramfs.c, function for function. fs maps a path (bytes) to a
    dict(type, mode, uid, gid, data); hardlinked files share one dict, as
    they share an inode in the kernel."""
    START, COLLECT, GOTHEADER, SKIPIT, GOTNAME, COPYFILE, GOTSYMLINK, RESET = range(8)

    def __init__(self):
        self.fs = {}
        self.links = {}
        self.message = None
        self.actions = [self.do_start, self.do_collect, self.do_header, self.do_skip,
                        self.do_name, self.do_copy, self.do_symlink, self.do_reset]

    def error(self, msg):
        if self.message is None:
            self.message = msg

    def eat(self, n):
        if n < 0:
            raise ValueError("negative eat")
        self.victim += n
        self.this_header += n
        self.byte_count -= n

    def read_into(self, size, next_state):
        if self.byte_count >= size:
            self.collected = self.data[self.victim:self.victim + size]
            self.eat(size)
            self.state = next_state
        else:
            self.collecting = bytearray()
            self.remains = size
            self.next_state = next_state
            self.state = self.COLLECT

    def do_start(self):
        self.read_into(110, self.GOTHEADER)
        return 0

    def do_collect(self):
        n = min(self.remains, self.byte_count)
        self.collecting += self.data[self.victim:self.victim + n]
        self.eat(n)
        self.remains -= n
        if self.remains:
            return 1
        self.collected = bytes(self.collecting)
        self.state = self.next_state
        return 0

    def do_header(self):
        c = self.collected
        if c[:6] == b"070701":
            pass
        elif c[:6] == b"070702":
            self.error("070702 archives carry checksums: not simulated")
            return 1
        else:
            self.error("no cpio magic")
            return 1
        # simple_strtoul(buf, NULL, 16): hex digits up to the first other character
        v = []
        for i in range(13):
            field = c[6 + i * 8:14 + i * 8]
            digits = b""
            for ch in field:
                if chr(ch) in "0123456789abcdefABCDEF":
                    digits += bytes([ch])
                else:
                    break
            v.append(int(digits or b"0", 16))
        self.ino, self.mode, self.uid, self.gid, self.nlink = v[0:5]
        self.mtime, self.filesize = v[5], v[6]
        self.dev_major, self.dev_minor = v[7], v[8]
        self.rdev_major, self.rdev_minor = v[9], v[10]
        self.name_len = v[11]
        self.next_header = (self.this_header + nalign(self.name_len) + self.filesize + 3) & ~3
        self.state = self.SKIPIT
        if self.name_len <= 0 or self.name_len > PATH_MAX:
            return 0
        if self.mode & S_IFMT == S_IFLNK:
            if self.filesize > PATH_MAX:
                return 0
            self.collecting = bytearray()
            self.remains = nalign(self.name_len) + self.filesize
            self.next_state = self.GOTSYMLINK
            self.state = self.COLLECT
            return 0
        if (self.mode & S_IFMT == S_IFREG) or not self.filesize:
            self.read_into(nalign(self.name_len), self.GOTNAME)
        return 0

    def do_skip(self):
        if self.this_header + self.byte_count < self.next_header:
            self.eat(self.byte_count)
            return 1
        self.eat(self.next_header - self.this_header)
        self.state = self.next_state
        return 0

    def do_reset(self):
        while self.byte_count and self.data[self.victim] == 0:
            self.eat(1)
        if self.byte_count and (self.this_header & 3):
            self.error("broken padding")
        return 1

    def clean_path(self, path, fmode):
        st = self.fs.get(path)
        if st is not None and ((st["mode"] ^ fmode) & S_IFMT):
            # init_rmdir() on a directory, init_unlink() on anything else; an
            # occupied directory stays, but nothing in the tests has one
            del self.fs[path]

    def maybe_link(self, name):
        if self.nlink >= 2:
            key = (self.dev_major, self.dev_minor, self.ino, self.mode)
            old = self.links.setdefault(key, [])
            if old:
                s = old.pop(0)
                self.clean_path(name, 0)
                self.fs[name] = self.fs[s]
                return 1
            old.append(name)
        return 0

    def do_name(self):
        self.state = self.SKIPIT
        self.next_state = self.RESET
        if self.collected[self.name_len - 1] != 0:
            self.error("malformed archive")
            return 1
        raw = bytes(self.collected[:self.name_len - 1])
        if raw == b"TRAILER!!!":
            self.links.clear()
            return 0
        name = resolve(raw)
        self.clean_path(name, self.mode)
        kind = self.mode & S_IFMT
        if kind == S_IFREG:
            ml = self.maybe_link(name)
            if ml >= 0:
                if ml != 1:
                    self.fs[name] = {"type": S_IFREG, "mode": self.mode, "uid": self.uid,
                                     "gid": self.gid, "data": b""}
                self.wfile = name
                self.wdata = b""
                self.state = self.COPYFILE
        elif kind == S_IFDIR:
            if name not in self.fs:
                self.fs[name] = {"type": S_IFDIR, "mode": self.mode, "uid": self.uid,
                                 "gid": self.gid, "data": None}
            else:
                self.fs[name].update(mode=self.mode, uid=self.uid, gid=self.gid)
        elif kind in (S_IFBLK, S_IFCHR, S_IFIFO, S_IFSOCK):
            if self.maybe_link(name) == 0:
                self.fs[name] = {"type": kind, "mode": self.mode, "uid": self.uid,
                                 "gid": self.gid, "data": None}
        return 0

    def do_copy(self):
        if self.byte_count >= self.filesize:
            self.fs[self.wfile]["data"] = self.wdata + \
                self.data[self.victim:self.victim + self.filesize]
            self.eat(self.filesize)
            self.state = self.SKIPIT
            return 0
        self.wdata += self.data[self.victim:self.victim + self.byte_count]
        self.filesize -= self.byte_count
        self.eat(self.byte_count)
        return 1

    def do_symlink(self):
        if self.collected[self.name_len - 1] != 0:
            self.error("malformed archive")
            return 1
        raw = bytes(self.collected[:self.name_len - 1])
        name = resolve(raw)
        start = nalign(self.name_len)
        target = bytes(self.collected[start:start + self.filesize])
        target = target.split(b"\x00")[0] + b"\x00"
        self.clean_path(name, 0)
        self.fs[name] = {"type": S_IFLNK, "mode": 0o777, "uid": self.uid, "gid": self.gid,
                         "data": target}
        self.state = self.SKIPIT
        self.next_state = self.RESET
        return 0

    def write_buffer(self, data):
        self.data = data
        self.victim = 0
        self.byte_count = len(data)
        while self.actions[self.state]() == 0:
            pass
        return len(data) - self.byte_count

    def flush_buffer(self, data):
        if self.message is not None:
            raise ValueError("flush after error")
        while True:
            written = self.write_buffer(data)
            if written >= len(data) or self.message is not None:
                return
            c = data[written]
            if c == 0x30:            # '0'
                data = data[written:]
                self.state = self.START
            elif c == 0:
                data = data[written:]
                self.state = self.RESET
            else:
                self.error("junk within compressed archive")

    def unlz4(self, pos):
        """lib/decompress_unlz4.c, the input-buffer case. Returns my_inptr."""
        buf = self.buf
        size = len(buf) - pos
        if size < 4 or struct.unpack_from("<I", buf, pos)[0] != LZ4_MAGIC:
            self.error("invalid header")
            return 4
        inp = pos + 4
        size -= 4
        consumed = 4
        while True:
            if size < 4:
                return consumed              # end of input: fine
            chunk = struct.unpack_from("<I", buf, inp)[0]
            if chunk == LZ4_MAGIC:
                inp += 4
                size -= 4
                consumed += 4
                continue
            if chunk == 0:
                return consumed              # not consumed
            inp += 4
            size -= 4
            consumed += 4
            if chunk > size:
                # the kernel reads past the buffer here; call it corrupted
                self.error("data corrupted")
                return consumed
            try:
                out = lz4_block(buf[inp:inp + chunk])
            except ValueError as e:
                self.error("Decoding failed (%s)" % e)
                return consumed
            if len(out) > LZ4_CHUNK:
                self.error("Decoding failed")
                return consumed
            self.flush_buffer(out)
            if self.message is not None:
                return consumed
            inp += chunk
            size -= chunk
            consumed += chunk
            if size == 0:
                return consumed

    def decompress(self, pos):
        """decompress_method() plus the decompressor. Returns (ok, my_inptr)."""
        buf = self.buf
        head = bytes(buf[pos:pos + 2])
        if head == b"\x1f\x8b":
            try:
                out, consumed = gunzip_member(bytes(buf[pos:]))
            except (ValueError, zlib.error) as e:
                self.error("uncompression error (%s)" % e)
                return 0
            self.flush_buffer(out)
            return consumed
        if head == b"\x02\x21":
            return self.unlz4(pos)
        known = {b"\x28\xb5": "zstd", b"\x5d\x00": "lzma", b"\xfd7": "xz",
                 b"\x89L": "lzo", b"BZ": "bzip2"}
        if head in known:
            self.error("compression method %s not configured" % known[head])
            return 0
        self.error("invalid magic at start of compressed archive")
        return 0

    def unpack_to_rootfs(self, buf):
        self.buf = buf
        self.state = self.START
        self.this_header = 0
        self.next_header = 0
        pos = 0
        while self.message is None and pos < len(buf):
            saved_offset = self.this_header
            if buf[pos] == 0x30 and not (self.this_header & 3):
                self.state = self.START
                written = self.write_buffer(buf[pos:])
                if written == 0:
                    raise ValueError("state machine stalled at %d" % pos)
                pos += written
                continue
            if buf[pos] == 0:
                pos += 1
                self.this_header += 1
                continue
            self.this_header = 0
            my_inptr = self.decompress(pos)
            if self.state != self.RESET:
                self.error("junk at the end of compressed archive")
            self.this_header = saved_offset + my_inptr
            pos += my_inptr
        return self.message


def boot_config_offset(blob):
    """get_boot_config_from_initrd(): offset of the bootconfig, or None when
    there is none or the trailer does not check out (then nothing is cut)."""
    for i in range(4):
        magic = len(blob) - 12 - i
        if magic >= 8 and blob[magic:magic + 12] == BOOTCONFIG_MAGIC:
            size, csum = struct.unpack_from("<II", blob, magic - 8)
            start = magic - 8
            if size > start:
                return None
            start -= size
            if (sum(blob[start:magic - 8]) & 0xFFFFFFFF) != csum:
                return None
            return start
    return None


def kernel_boot(blob):
    """What Linux makes of an initrd: (rootfs, message, bootconfig text)."""
    off = boot_config_offset(blob)
    if off is None:
        off = len(blob)
    u = Unpacker()
    message = u.unpack_to_rootfs(blob[:off])
    return u.fs, message, blob[off:]


# ---------------------------------------------------------------- checks
failures = 0
checks = 0


def check(cond, what):
    global failures, checks
    checks += 1
    if not cond:
        failures += 1
        print("FAIL %s" % what)


def same_entry(a, b):
    return (a["type"] == b["type"] and a["mode"] == b["mode"] and a["uid"] == b["uid"] and
            a["gid"] == b["gid"] and a["data"] == b["data"])


def read(path):
    with open(path, "rb") as f:
        return f.read()


def main():
    vdir = sys.argv[1]
    wanted = set(sys.argv[2:])
    hook = read(os.path.join(vdir, "hook.bin"))
    ko = read(os.path.join(vdir, "kmod.ko"))
    with open(os.path.join(vdir, "initrd.manifest")) as f:
        manifest = [line.split() for line in f if line.strip()]

    for line in manifest:
        _, name, bc, bc_off, scan_ok, kind, body = line
        case = name[2:-4]
        if wanted and case not in wanted:
            continue
        blob = read(os.path.join(vdir, name))
        fs, message, bootconfig = kernel_boot(blob)

        # 1. the original alone: Linux unpacks it, and its /init is what the
        #    C scanner said it is (manifest kind/body) whenever that succeeded
        if scan_ok == "1":
            expected = read(os.path.join(vdir, body))
            check(message is None, "%s: kernel unpacks the original (%s)" % (case, message))
            init = fs.get(b"init")
            check(init is not None, "%s: original has /init" % case)
            if init is not None:
                want_type = S_IFLNK if kind == "lnk" else S_IFREG
                check(init["type"] == want_type,
                      "%s: original /init type %o" % (case, init["type"]))
                check(init["data"] == expected,
                      "%s: original /init content (%d vs %d bytes)" % (case, len(init["data"]),
                                                                        len(expected)))

        # 2. the assembled initrd
        path = os.path.join(vdir, "assembled_" + name[2:])
        if scan_ok != "1":
            print("  %-14s scan refused; kernel: %s" %
                  (case, message or "/init unpacked, but unusable for the hook"))
            continue
        if not os.path.exists(path):
            check(False, "%s: assembled initrd missing" % case)
            continue
        new_fs, new_message, new_bootconfig = kernel_boot(read(path))
        check(new_message is None, "%s: kernel unpacks the assembled initrd (%s)" %
              (case, new_message))
        if new_message is not None:
            continue
        check(new_bootconfig == bootconfig, "%s: bootconfig text unchanged" % case)
        if bc == "ok":
            check(boot_config_offset(read(path)) is not None,
                  "%s: bootconfig trailer still recognised" % case)

        init = new_fs.get(b"init")
        check(init is not None and init["type"] == S_IFREG and
              init["mode"] == S_IFREG | 0o755 and init["uid"] == 0 and init["gid"] == 0 and
              init["data"] == hook, "%s: /init is the hook" % case)
        real = new_fs.get(b"init.real")
        old = fs.get(b"init")
        check(real is not None and old is not None and same_entry(real, old),
              "%s: /init.real is the original /init" % case)
        kmod = new_fs.get(b"kmod")
        check(kmod is not None and kmod["type"] == S_IFDIR, "%s: /kmod is a directory" % case)
        mod = new_fs.get(b"kmod/kmod.ko")
        check(mod is not None and mod["type"] == S_IFREG and mod["mode"] == S_IFREG | 0o644 and
              mod["data"] == ko, "%s: /kmod/kmod.ko" % case)
        # everything else is untouched
        rest = set(fs) | set(new_fs)
        rest -= {b"init", b"init.real", b"kmod", b"kmod/kmod.ko"}
        for p in sorted(rest):
            check(p in fs and p in new_fs and same_entry(fs[p], new_fs[p]),
                  "%s: %s differs" % (case, p.decode(errors="replace")))
        # the hook's inode is its own: whatever was linked to the old /init
        # still sees the old content
        for p, e in new_fs.items():
            if p not in (b"init", b"init.real") and e["type"] == S_IFREG:
                check(e["data"] != hook or fs.get(p, {}).get("data") == hook,
                      "%s: %s is not the hook binary" % (case, p.decode(errors="replace")))
        if old is not None:
            print("  %-14s ok: %d entries, /init was %s %o, %d module bytes" %
                  (case, len(new_fs), "symlink" if old["type"] == S_IFLNK else "file",
                   old["mode"] & 0o7777, len(ko)))

    print("%d checks, %d failed" % (checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
