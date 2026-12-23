#!/usr/bin/env bash
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
image=${DDK_IMAGE:-docker.cnb.cool/ylarod/ddk/ddk:android16-6.12}
mounts=()
if [[ -n ${KMI_SYMBOLS:-} ]]; then
    [[ -d $KMI_SYMBOLS ]] || { echo "Not a KMI directory: $KMI_SYMBOLS" >&2; exit 1; }
    mounts=(-v "$(realpath -- "$KMI_SYMBOLS"):/kmi:ro" -e KMI_SYMBOLS=/kmi)
fi
exec podman run --rm -v "$root:/work:Z" "${mounts[@]}" -w /work "$image" make "$@"
