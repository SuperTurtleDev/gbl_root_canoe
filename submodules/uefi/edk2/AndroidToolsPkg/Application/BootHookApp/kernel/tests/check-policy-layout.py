#!/usr/bin/env python3
import re
import subprocess
import sys

STRUCTURES = (
    "selinux_state", "selinux_policy", "policydb", "type_datum",
    "role_datum", "symtab", "hashtab", "ebitmap", "ebitmap_node",
    "task_security_struct", "lsm_blob_sizes", "selinux_map", "policy_file",
)


def layouts(filename):
    dump = subprocess.check_output(
        ["bpftool", "btf", "dump", "file", filename, "format", "raw"], text=True
    )
    result = {}
    for record in re.split(r"(?m)(?=^\[\d+\])", dump):
        header = re.match(r"\[\d+\] STRUCT '([^']+)' (.*)", record)
        if header and header.group(1) in STRUCTURES:
            members = re.sub(r"type_id=\d+", "type_id=*", record.split("\n", 1)[1])
            result[header.group(1)] = (header.group(2), members)
    return result


def main():
    if len(sys.argv) != 3:
        sys.exit("Usage: check-policy-layout.py BUILD_BTF TARGET_BTF")
    build, target = (layouts(filename) for filename in sys.argv[1:])
    failed = False
    for name in STRUCTURES:
        matched = name in build and name in target and build[name] == target[name]
        print(f"{name}: {'MATCH' if matched else 'MISMATCH/MISSING'}")
        failed |= not matched
    if failed:
        sys.exit(1)
    print("Layout check only; does not establish function ABI or all-kernel compatibility.")


if __name__ == "__main__":
    main()
