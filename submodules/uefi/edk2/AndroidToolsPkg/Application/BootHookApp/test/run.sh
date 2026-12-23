#!/bin/sh
# Host tests for the BootHookApp core modules (cpio, inflate, LZ4, initrd).
#
# Usage: test/run.sh [cc]
#
# Needs python3 with zlib and liblz4.so.1 for the vectors, a compiler with
# the sanitizers (clang by default); GNU cpio is optional. Vectors, the test
# binary and the assembled initrds land in $WORK (default: a new temporary
# directory).
set -eu

cd "$(dirname "$0")"
CC=${1:-${CC:-clang}}
WORK=${WORK:-$(mktemp -d)}
VECTORS="$WORK/vectors"

rm -rf "$VECTORS"
python3 gen_vectors.py "$VECTORS"

# warnings are errors first, without the sanitizers
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I fakeinc -I .. \
    -c ../BhCpio.c -o "$WORK/w_BhCpio.o"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I fakeinc -I .. \
    -c ../BhInflate.c -o "$WORK/w_BhInflate.o"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I fakeinc -I .. \
    -c ../BhLz4.c -o "$WORK/w_BhLz4.o"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I fakeinc -I .. \
    -c ../BhInitrd.c -o "$WORK/w_BhInitrd.o"

"$CC" -std=gnu11 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Wall -Wextra -Wno-unused-parameter -I fakeinc -I .. -o "$WORK/test_core" \
    test_core.c hostshim.c ../BhCpio.c ../BhInflate.c ../BhLz4.c ../BhInitrd.c

"$WORK/test_core" "$VECTORS"
python3 verify_assembled.py "$VECTORS"

echo "passed (work dir: $WORK)"
