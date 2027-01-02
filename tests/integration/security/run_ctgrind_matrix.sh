#!/usr/bin/env bash
set -u

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
SCRIPT="$ROOT/tests/integration/security/run_ctgrind.sh"
GCC_LIB="${GCC_LIB:-$ROOT/build/lib/Release}"
CLANG_LIB="${CLANG_LIB:-$ROOT/cmake-build-release-clang-x64/lib/Release}"

status=0
for compiler in g++ clang++; do
    if ! command -v "$compiler" >/dev/null 2>&1; then
        echo "skip: $compiler not found"
        continue
    fi
    if [ "$compiler" = "g++" ]; then
        library_dir="$GCC_LIB"
    else
        library_dir="$CLANG_LIB"
    fi
    if [ ! -f "$library_dir/libNexusForce.so" ]; then
        echo "skip: $compiler library not found at $library_dir"
        continue
    fi
    for opt in -O1 -O3; do
        tag="${compiler}-${opt#-}"
        echo "=== $tag ==="
        CXX="$compiler" CTGRIND_OPT="$opt" \
            NEXUSFORCE_LIB_DIR="$library_dir" \
            CTGRIND_OUT_DIR="$ROOT/.tmp/ctgrind-matrix/$tag" \
            bash "$SCRIPT" --m1 --strict
        rc=$?
        if [ "$rc" -ne 0 ]; then
            echo "ctgrind matrix: $tag failed with exit code $rc" >&2
            status=1
        fi
    done
done
exit "$status"
