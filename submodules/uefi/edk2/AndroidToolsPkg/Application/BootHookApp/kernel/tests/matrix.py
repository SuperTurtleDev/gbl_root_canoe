#!/usr/bin/env python3
import argparse
import base64
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import time
import zipfile


RELEASES = (
    "2025-06_r1", "2025-06_r36", "2025-06_r37", "2025-06_r58",
    "2025-07_r1", "2025-07_r17", "2025-07_r18", "2025-07_r29",
    "2025-08_r1", "2025-08_r26", "2025-09_r1", "2025-09_r2",
    "2025-09_r3", "2025-09_r40", "2025-12_r1", "2026-03_r1",
    "2026-06_r1", "2026-09_r1", "2026-12_r1",
)
BRANCHES = ("android16-qpr2-release", "android17-release", "android17-qpr2-release")
PREBUILTS = "https://android.googlesource.com/kernel/prebuilts/6.12/arm64"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def download(url, path):
    temporary = path.with_suffix(path.suffix + ".part")
    subprocess.run([
        "curl", "--fail", "--location", "--silent", "--show-error",
        "--retry", "2", "--connect-timeout", "20", "--max-time", "240",
        "--output", str(temporary), url,
    ], check=True)
    temporary.replace(path)


def boot_kernel(data):
    if data[:8] != b"ANDROID!":
        raise ValueError("Not an Android boot image")
    size = struct.unpack_from("<I", data, 8)[0]
    version = struct.unpack_from("<I", data, 40)[0]
    if version not in (3, 4) or size <= 0 or 4096 + size > len(data):
        raise ValueError("Unsupported or truncated Android boot header")
    return data[4096:4096 + size]


def fetch_sample(sample, work):
    image = work / (sample["name"] + ".Image")
    if sample["kind"] == "release":
        archive_path = work / (sample["name"] + ".zip")
        download(sample["source"], archive_path)
        with zipfile.ZipFile(archive_path) as archive:
            members = [name for name in archive.namelist() if name.endswith(".img")]
            if len(members) != 1:
                raise ValueError("Expected exactly one boot image")
            image.write_bytes(boot_kernel(archive.read(members[0])))
    elif sample["kind"] == "prebuilt":
        reference = work / (sample["name"] + ".ref.json")
        download(f"{PREBUILTS}/+refs/heads/{sample['branch']}?format=JSON", reference)
        metadata = json.loads(reference.read_text().split("\n", 1)[1])
        commit = metadata[f"refs/heads/{sample['branch']}"]["value"]
        sample["source"] = f"{PREBUILTS}/+/{commit}/16k/kernel-6.12?format=TEXT"
        encoded = work / (sample["name"] + ".base64")
        download(sample["source"], encoded)
        image.write_bytes(base64.b64decode(encoded.read_bytes(), validate=True))
        encoded.unlink()
    elif sample["kind"] == "boot":
        image.write_bytes(boot_kernel(Path(sample["source"]).read_bytes()))
    else:
        shutil.copyfile(sample["source"], image)
    with image.open("rb") as stream:
        header = stream.read(64)
    if header[56:60] != b"ARM\x64":
        raise ValueError("Expected uncompressed ARM64 Image")
    sample["kernel_sha256"] = digest(image)
    sample["image_page_size"] = {0: "unspecified", 1: "4K", 2: "16K", 3: "64K"}[
        (struct.unpack_from("<Q", header, 24)[0] >> 1) & 3
    ]
    return image


def test_sample(sample, work, ramdisk, timeout):
    started = time.monotonic()
    sample = dict(sample)
    sample.update(load="NOT_RUN", functional="NOT_RUN", selinux_ota="NOT_RUN", version_warning=False)
    try:
        image = fetch_sample(sample, work)
        log_path = work / (sample["name"] + ".log")
        sample["log"] = str(log_path)
        with log_path.open("w") as output:
            try:
                result = subprocess.run([
                    "qemu-system-aarch64", "-M", "virt,gic-version=3", "-cpu", "max",
                    "-m", "1536", "-smp", "2", "-nographic", "-no-reboot",
                    "-kernel", str(image), "-initrd", str(ramdisk),
                    "-append", "console=ttyAMA0 earlycon=pl011,0x9000000 rdinit=/init panic=1 loglevel=7 loop.max_part=0 selinux=1 enforcing=1",
                ], stdout=output, stderr=subprocess.STDOUT, timeout=timeout)
                sample["qemu_exit"] = result.returncode
            except subprocess.TimeoutExpired:
                sample["qemu_exit"] = "TIMEOUT"
        log = log_path.read_text(errors="replace")
        release = re.search(r"Linux version (\S+)", log)
        sample["release"] = release.group(1) if release else "UNKNOWN"
        kmi = re.search(r"-android\d+-(\d+)(?:-|$)", sample["release"])
        sample["kmi"] = int(kmi.group(1)) if kmi else None
        sample["load"] = "PASS" if "TEST custom init loaded module before storage or SELinux policy" in log else "FAIL"
        sample["selinux_ota"] = "PASS" if "TEST enforcing OTA domain denied generic block node; both labeled frontends allow read/write" in log else "FAIL"
        sample["version_warning"] = "no extended symbol version" in log
        errors = re.findall(r"^.*(?:TEST FAILED|Unknown symbol|disagrees about version|BUG:|WARNING:|Kernel panic|Oops:).*$", log, re.M)
        sample["errors"] = errors
        sample["functional"] = "PASS" if (
            "TEST PASS" in log and sample["load"] == "PASS" and sample["selinux_ota"] == "PASS"
            and not errors and sample["qemu_exit"] == 0
        ) else "FAIL"
    except (OSError, ValueError, KeyError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        sample["error"] = str(error)
    sample["seconds"] = round(time.monotonic() - started, 2)
    print(f"{sample['name']}: load={sample['load']} functional={sample['functional']} "
          f"{sample.get('release', sample.get('error', ''))}", flush=True)
    return sample


def main():
    parser = argparse.ArgumentParser(description="Same-module QEMU 6.12 GKI load/function matrix")
    parser.add_argument("--workdir", type=Path)
    parser.add_argument("--jobs", type=int, default=4, choices=range(1, 9))
    parser.add_argument("--timeout", type=int, default=120)
    parser.add_argument("--local-only", action="store_true")
    parser.add_argument("--image", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--iceland-boot", type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    work = args.workdir.resolve() if args.workdir else Path(tempfile.mkdtemp(prefix="ksuota2-matrix."))
    work.mkdir(parents=True, exist_ok=True)
    if (work / "module.ko").exists():
        parser.error("Use a fresh workdir to preserve earlier results")
    samples = []
    if not args.local_only:
        samples.extend({"name": release, "kind": "release", "source":
                        f"https://dl.google.com/android/gki/gki-certified-boot-android16-6.12-{release}.zip"}
                       for release in RELEASES)
        samples.extend({"name": branch + ".16k", "kind": "prebuilt", "branch": branch}
                       for branch in BRANCHES)
    if args.iceland_boot:
        samples.append({"name": "iceland", "kind": "boot", "source": str(args.iceland_boot.resolve())})
    for argument in args.image:
        name, location = argument.split("=", 1)
        samples.append({"name": name, "kind": "image", "source": str(Path(location).resolve())})
    names = [sample["name"] for sample in samples]
    if not samples or len(set(names)) != len(names) or any(
        not re.fullmatch(r"[a-zA-Z0-9_-][a-zA-Z0-9_.-]*", name) for name in names
    ):
        parser.error("Provide unique, filename-safe sample names")
    module = work / "module.ko"
    shutil.copyfile(root / "ksuota2.ko", module)
    environment = dict(os.environ, PREPARE_ONLY="1", MODULE_FILE=str(module), BLOCK_SIZE="4096",
                       QMCS_FS="ext4", DIRECT_IO="1", LOOP_MAX_PART="0")
    fixture = subprocess.run(["bash", str(root / "tests/qemu.sh"), "/dev/null", "pass"],
                             env=environment, check=True, text=True, capture_output=True)
    fixture_path = Path(re.search(r"^QEMU artifacts: (.+)$", fixture.stdout, re.M).group(1))
    ramdisk = work / "ram.gz"
    shutil.copyfile(fixture_path / "ram.gz", ramdisk)
    report = {"module_sha256": digest(module), "fixture": str(fixture_path),
              "loader_sha256": digest(fixture_path / "ram/module-loader"),
              "loader_source_sha256": digest(root.parent / "init/hookinit.c"),
              "scenario": "pass", "selinux": "enforcing", "direct_io": 1,
              "block_size": 4096, "filesystem": "ext4",
              "ramdisk_sha256": digest(ramdisk), "results": []}
    print(f"Matrix artifacts: {work}\nModule SHA256: {report['module_sha256']}", flush=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as executor:
        futures = [executor.submit(test_sample, sample, work, ramdisk, args.timeout) for sample in samples]
        for future in concurrent.futures.as_completed(futures):
            report["results"].append(future.result())
            (work / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    report["results"].sort(key=lambda result: names.index(result["name"]))
    (work / "results.json").write_text(json.dumps(report, indent=2) + "\n")
    with (work / "results.tsv").open("w") as output:
        output.write("sample\trelease\tkmi\tpages\tload\tselinux_ota\tfunctional\tversion_warning\n")
        for result in report["results"]:
            output.write("\t".join(str(result.get(key, "")) for key in (
                "name", "release", "kmi", "image_page_size", "load", "selinux_ota", "functional", "version_warning"
            )) + "\n")
    return 0 if all(result["functional"] == "PASS" for result in report["results"]) else 1


if __name__ == "__main__":
    raise SystemExit(main())
