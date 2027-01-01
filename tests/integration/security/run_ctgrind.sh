#!/usr/bin/env bash
set -u

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BUILD_LIB="${NEXUSFORCE_LIB_DIR:-$ROOT/build/lib/Release}"
OUT_DIR="${CTGRIND_OUT_DIR:-$ROOT/.tmp/ctgrind}"
CXX="${CXX:-g++}"
CTGRIND_OPT="${CTGRIND_OPT:--O1}"
STRICT=0
MODES="x25519 ecdh ecdsa bigint_mod_exp bigint_modular rsa_pkcs1 rsa_pss ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes"
M1_MODES="bigint_mod_exp bigint_modular ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes"
while [ "$#" -gt 0 ]; do
    case "$1" in
        --strict)
            STRICT=1
            ;;
        --ct-arith)
            MODES="ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes"
            ;;
        --m1)
            MODES="$M1_MODES"
            ;;
        *)
            echo "ctgrind: unknown option: $1" >&2
            echo "usage: $0 [--strict] [--ct-arith] [--m1]" >&2
            exit 2
            ;;
    esac
    shift
done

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
"$CXX" -std=c++17 -g "$CTGRIND_OPT" -fno-access-control -pthread \
    -I"$ROOT/include" \
    "$ROOT/tests/integration/security/ctgrind_crypto.cpp" \
    -L"$BUILD_LIB" -lNexusForce -Wl,-rpath,"$BUILD_LIB" \
    -o "$BIN" || exit 1

cd "$ROOT" || exit 1
findings=0
for mode in $MODES; do
    log="$OUT_DIR/${mode}.log"
    valgrind --tool=memcheck --error-exitcode=99 --track-origins=yes --num-callers=30 \
        --leak-check=no --error-limit=no "$BIN" "$mode" >"$log" 2>&1
    status=$?
    # The exit status is authoritative.
    # Report both diagnostic classes so a compiler that turns the secret branch into an address dependency is
    # not hidden behind a conditional-jump count of zero.
    errors=$(grep -c "Conditional jump or move depends on uninitialised value" "$log" || true)
    uninitialised=$(grep -c "Use of uninitialised value" "$log" || true)
    echo "$mode: exit=$status memcheck-findings=$errors uninitialised=$uninitialised log=$log"
    if [ "$status" -ne 0 ]; then
        findings=1
    fi
done
if [ "$STRICT" -eq 1 ] && [ "$findings" -ne 0 ]; then
    exit 99
fi
exit 0
