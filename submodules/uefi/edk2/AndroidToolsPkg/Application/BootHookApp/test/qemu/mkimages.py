#!/usr/bin/env python3
"""Builds the disk image the BootHookApp QEMU test boots from.

    mkimages.py <out-dir> --tools <dir> --init <file> --inputs <dir>
                        --kmod <dir> --template <abl.img> [--control]

<out-dir>/disk.img is a GPT disk with an EFI system partition holding, in
\\EFI\\BOOT: BootHookApp as BOOTAA64.EFI, the payload (init, kmod/), the ABL
image abl_a.img (FakeAbl packaged the way a stock ABL image is), and FakeAbl's
inputs from <inputs-dir> (Image, dtb, cmdline.txt, vendor_ramdisk.bin,
boot_ramdisk.bin, bootconfig.txt); and behind it boot_a and boot_b partitions
carrying the GPT attributes the ABL reads.

--control puts FakeAbl in BOOTAA64.EFI in place of BootHookApp: the same boot
without the hook, to tell the two apart.
"""

import argparse
import lzma
import os
import struct
import subprocess
import sys
import uuid
import zlib

LZ4_MAGIC = 0x184C2102
S_IFREG, S_IFDIR, S_IFLNK, S_IFCHR = 0o100000, 0o40000, 0o120000, 0o020000
SECTOR = 512

FFS2_GUID = uuid.UUID("8c8ce578-8a3d-4f1c-9935-896185c32dd3")
LZMA_GUID = uuid.UUID("ee4e5898-3914-4259-9d6e-dc7bd79403cf")
# the file every stock ABL image holds, and the application inside it
ABL_FILE_GUID = uuid.UUID("9e21fd93-9c72-4c15-8c4b-e77f1db2d792")
LOADER_FILE_GUID = uuid.UUID("f536d559-459f-48fa-8bbc-43b554ecae8d")
ESP_GUID = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b")


# ---------------------------------------------------------------- ABL image
def section(stype, payload, extra=b""):
    size = 4 + len(extra) + len(payload)
    return bytes([size & 0xFF, (size >> 8) & 0xFF, (size >> 16) & 0xFF, stype]) + extra + payload


def align(blob, to):
    return blob + b"\x00" * (-len(blob) % to)


def ffs_file(guid, ftype, payload, alignment=8):
    size = 24 + len(payload)
    # the header checksum makes the sum of the header bytes outside the
    # integrity check zero; the file checksum is the fixed 0xAA
    sum_ = (sum(guid.bytes_le) + ftype + (size & 0xFF) + ((size >> 8) & 0xFF) +
            ((size >> 16) & 0xFF)) & 0xFF
    header = guid.bytes_le + bytes([(-sum_) & 0xFF, 0xAA, ftype, 0x00,
                                    size & 0xFF, (size >> 8) & 0xFF, (size >> 16) & 0xFF,
                                    0xF8])
    return align(header + payload, alignment)


def fv_header(length, blockmap):
    header = (b"\x00" * 16 + FFS2_GUID.bytes_le + struct.pack("<Q", length) + b"_FVH" +
              struct.pack("<I", 0x0003FEFF) + struct.pack("<HHHBB", 0x48, 0, 0, 0, 2) + blockmap)
    assert len(header) == 0x48
    checksum = (-sum(struct.unpack("<36H", header))) & 0xFFFF
    return header[:50] + struct.pack("<H", checksum) + header[52:]


def lzma_alone(data):
    """LZMA1 as EDK2's LzmaCompress writes it: properties, dictionary size, the
    exact uncompressed size, then the stream without an end marker."""
    props = 0x5D                      # lc 3, lp 0, pb 2
    dictionary = 1 << 24
    stream = lzma.compress(data, format=lzma.FORMAT_RAW,
                           filters=[{"id": lzma.FILTER_LZMA1, "preset": 9,
                                     "dict_size": dictionary, "lc": 3, "lp": 0, "pb": 2}])
    return bytes([props]) + struct.pack("<IQ", dictionary, len(data)) + stream


def package_abl(application, name, template):
    """FakeAbl in the shape of a stock ABL image: the ELF wrapper and the outer
    volume header of a real one, then the same nesting of files and sections."""
    elf = open(template, "rb").read()
    fv = 0x1000
    fv_length, = struct.unpack_from("<Q", elf, fv + 32)
    header_length, = struct.unpack_from("<H", elf, fv + 48)
    assert elf[fv + 40:fv + 44] == b"_FVH" and header_length == 0x48
    blockmap = elf[fv + 56:fv + 72]

    # inner volume: a pad file for the extended header, then the application
    app_sections = align(section(0x15, name.encode("utf-16le") + b"\x00\x00"), 4)
    app_sections += section(0x10, application)
    inner_length = 0x48 + 0x30 + len(ffs_file(LOADER_FILE_GUID, 0x09, app_sections))
    pad = ffs_file(uuid.UUID("ffffffff-ffff-ffff-ffff-ffffffffffff"), 0xF0,
                   uuid.UUID("0f6e7d2a-5b31-4c48-9a77-3d1e2f6b8c40").bytes_le +
                   struct.pack("<I", 20), alignment=4)
    assert len(pad) == 0x2C
    inner = fv_header(inner_length, blockmap) + align(pad, 8)
    inner += ffs_file(LOADER_FILE_GUID, 0x09, app_sections)
    assert len(inner) == inner_length

    stream = section(0x19, b"") + section(0x17, inner)
    guided = section(0x02, lzma_alone(stream), LZMA_GUID.bytes_le + struct.pack("<HH", 0x18, 1))
    outer = elf[:fv + 0x48] + ffs_file(ABL_FILE_GUID, 0x0B, align(guided, 4))
    assert len(outer) <= fv + fv_length, "FakeAbl does not fit the template's volume"
    return outer + b"\x00" * (fv + fv_length - len(outer))


# ---------------------------------------------------------------- disk
def gpt_header(current, backup, first_usable, last_usable, entry_lba, table_crc):
    header = (b"EFI PART" + struct.pack("<IIII", 0x00010000, 92, 0, 0) +
              struct.pack("<QQQQ", current, backup, first_usable, last_usable) +
              ESP_GUID.bytes_le + struct.pack("<QIII", entry_lba, 128, 128, table_crc))
    assert len(header) == 92
    return header[:16] + struct.pack("<I", zlib.crc32(header) & 0xFFFFFFFF) + header[20:]


def gpt_disk(path, esp, partitions):
    """protective MBR + GPT, primary and backup; partitions are
    (name, type guid, attributes). The ESP comes first and every partition
    starts at a MiB."""
    entries = []
    offset = 2048
    for name, guid, attrs in partitions:
        length = len(esp) if name == "esp" else 16 << 20
        sectors = (length + SECTOR - 1) // SECTOR
        entries.append((name, guid, offset, offset + sectors - 1, attrs))
        offset += sectors
    sectors = offset + 2048                      # room for the backup table
    table = b""
    for name, guid, first, last, attrs in entries:
        table += (guid.bytes_le + uuid.uuid5(ESP_GUID, name).bytes_le +
                  struct.pack("<QQQ", first, last, attrs) +
                  name.encode("utf-16le")[:72].ljust(72, b"\x00"))
    table = table.ljust(128 * 128, b"\x00")
    table_crc = zlib.crc32(table) & 0xFFFFFFFF
    mbr = (b"\x00" * 446 + b"\x00\x00\x02\x00\xee\xff\xff\xff" +
           struct.pack("<II", 1, min(sectors - 1, 0xFFFFFFFF)) + b"\x00" * 48 + b"\x55\xaa")
    with open(path, "w+b") as f:
        f.write(mbr)
        f.write(gpt_header(1, sectors - 1, 2, sectors - 34, 2, table_crc) + b"\x00" * (512 - 92))
        f.write(table)
        for name, guid, first, last, attrs in entries:
            if name == "esp":
                f.seek(first * SECTOR)
                f.write(esp)
        f.truncate(sectors * SECTOR)
        f.seek((sectors - 33) * SECTOR)
        f.write(table)
        f.seek((sectors - 1) * SECTOR)
        f.write(gpt_header(sectors - 1, 1, 34, sectors - 34, sectors - 33, table_crc) +
                b"\x00" * (512 - 92))


def run(*args):
    subprocess.run(args, check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--tools", required=True, help="directory with BootHookApp.efi and FakeAbl.efi")
    ap.add_argument("--init", required=True, help="the payload init (boothook-init)")
    ap.add_argument("--inputs", required=True, help="FakeAbl's inputs")
    ap.add_argument("--kmod", required=True, help="directory copied to kmod/")
    ap.add_argument("--template", required=True, help="a stock abl.img for the wrapper")
    ap.add_argument("--control", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    assets = os.path.join(args.out, "assets")
    os.makedirs(assets, exist_ok=True)

    files = {name: os.path.join(args.inputs, name) for name in
             ("Image", "dtb", "cmdline.txt", "vendor_ramdisk.bin", "boot_ramdisk.bin",
              "bootconfig.txt")}
    with open(os.path.join(args.tools, "FakeAbl.efi"), "rb") as f:
        files["abl_a.img"] = os.path.join(assets, "abl_a.img")
        with open(files["abl_a.img"], "wb") as g:
            g.write(package_abl(f.read(), "FakeAbl.efi", args.template))
    if args.control:
        files["BOOTAA64.EFI"] = os.path.join(args.tools, "FakeAbl.efi")
    else:
        files["BOOTAA64.EFI"] = os.path.join(args.tools, "BootHookApp.efi")
        files["init"] = args.init
        for name in sorted(os.listdir(args.kmod)):
            if name.endswith(".ko"):
                files["kmod/" + name] = os.path.join(args.kmod, name)
    for name, path in files.items():
        if not os.path.isfile(path):
            sys.exit("missing input: %s (%s)" % (name, path))

    # the ESP, filled with mtools
    esp = os.path.join(assets, "esp.img")
    if os.path.exists(esp):
        os.remove(esp)
    run("mkfs.vfat", "-C", "-F", "32", "-n", "ESP", esp, "262144")
    for directory in ("::/EFI", "::/EFI/BOOT", "::/EFI/BOOT/kmod"):
        run("mmd", "-i", esp, directory)
    for name, source in files.items():
        run("mcopy", "-i", esp, "-m", source, "::/EFI/BOOT/" + name)

    # boot_a is the active slot with top priority and marked successful;
    # boot_b has a lower priority and is not active
    gpt_disk(os.path.join(args.out, "disk.img"), open(esp, "rb").read(), [
        ("esp", ESP_GUID, 0),
        ("boot_a", uuid.UUID("a11e2c4f-6b7d-4e8f-9a01-23456789abcd"), (3 << 48) | (1 << 50) | (1 << 54)),
        ("boot_b", uuid.UUID("a11e2c4f-6b7d-4e8f-9a01-23456789abcd"), (2 << 48) | (1 << 54)),
    ])
    print("disk image: %s" % os.path.join(args.out, "disk.img"))


if __name__ == "__main__":
    sys.exit(main())
