#!/usr/bin/env bash
set -u

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BUILD_LIB="${NEXUSFORCE_LIB_DIR:-$ROOT/build/lib/Release}"
OUT_DIR="${CTGRIND_OUT_DIR:-$ROOT/.tmp/ctgrind}"
CXX="${CXX:-g++}"
STRICT=0
if [ "${1:-}" = "--strict" ]; then
    STRICT=1
fi

if ! command -v valgrind >/dev/null 2>&1; then
    echo "ctgrind: valgrind not found" >&2
    exit 127
fi
if [ ! -f /usr/include/valgrind/memcheck.h ]; then
    echo "ctgrind: /usr/include/valgrind/memcheck.h not found" >&2
    exit 127
fi
if [ ! -f "$BUILD_LIB/libNexusForce.so" ]; then
    echo "ctgrind: $BUILD_LIB/libNexusForce.so not found" >&2
    exit 127
fi

mkdir -p "$OUT_DIR"
BIN="$OUT_DIR/ctgrind_crypto"
"$CXX" -std=c++17 -g -O1 -fno-access-control -pthread \
    -I"$ROOT/include" \
    "$ROOT/tests/integration/security/ctgrind_crypto.cpp" \
    -L"$BUILD_LIB" -lNexusForce -Wl,-rpath,"$BUILD_LIB" \
    -o "$BIN" || exit 1

cd "$ROOT" || exit 1
MODES="x25519 ecdh ecdsa bigint_mod_exp rsa_pkcs1 rsa_pss"
findings=0
for mode in $MODES; do
    log="$OUT_DIR/${mode}.log"
    valgrind --tool=memcheck --error-exitcode=99 --track-origins=yes --num-callers=30 \
        --leak-check=no --error-limit=no "$BIN" "$mode" >"$log" 2>&1
    status=$?
    errors=$(grep -c "Conditional jump or move depends on uninitialised value" "$log" || true)
    echo "$mode: exit=$status memcheck-findings=$errors log=$log"
    if [ "$status" -ne 0 ]; then
        findings=1
    fi
done
if [ "$STRICT" -eq 1 ] && [ "$findings" -ne 0 ]; then
    exit 99
fi
exit 0
