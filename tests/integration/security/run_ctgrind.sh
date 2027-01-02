#!/usr/bin/env bash
set -u

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
BUILD_LIB="${NEXUSFORCE_LIB_DIR:-$ROOT/build/lib/Release}"
OUT_DIR="${CTGRIND_OUT_DIR:-$ROOT/.tmp/ctgrind}"
CXX="${CXX:-g++}"
CTGRIND_STD="${CTGRIND_STD:--std=c++20}"
CTGRIND_OPT="${CTGRIND_OPT:--O2}"
if [ -z "${CTGRIND_ARCH_FLAGS+x}" ]; then
    case "$(uname -m)" in
        x86_64|amd64) CTGRIND_ARCH_FLAGS="-mavx2" ;;
        *) CTGRIND_ARCH_FLAGS="" ;;
    esac
fi
BASELINE=""
STRICT=0
ADD_KEYGEN=0

CT_ARITH_MODES="ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes"
M1_MODES="bigint_mod_exp bigint_modular ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes"
HIGH_MODES="x25519 ecdh ecdsa rsa_pkcs1 rsa_pss"
FULL_MODES="$HIGH_MODES $M1_MODES"
KEYGEN_MODES="rsa_keygen"
MODES="$FULL_MODES"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --strict)
            STRICT=1
            ;;
        --ct-arith)
            MODES="$CT_ARITH_MODES"
            ;;
        --m1)
            MODES="$M1_MODES"
            ;;
        --full)
            MODES="$FULL_MODES"
            ;;
        --high)
            MODES="$HIGH_MODES"
            ;;
        --keygen)
            ADD_KEYGEN=1
            ;;
        --baseline)
            shift
            if [ "$#" -eq 0 ]; then
                echo "ctgrind: --baseline requires a file" >&2
                exit 2
            fi
            BASELINE="$1"
            ;;
        *)
            echo "ctgrind: unknown option: $1" >&2
            echo "usage: $0 [--strict] [--ct-arith|--m1|--high|--full] [--keygen] [--baseline FILE]" >&2
            exit 2
            ;;
    esac
    shift
done
if [ "$ADD_KEYGEN" -eq 1 ]; then
    MODES="$MODES $KEYGEN_MODES"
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
if [ -n "$BASELINE" ] && [ ! -f "$BASELINE" ]; then
    echo "ctgrind: baseline file not found: $BASELINE" >&2
    exit 127
fi

mkdir -p "$OUT_DIR"
BIN="$OUT_DIR/ctgrind_crypto"
echo "ctgrind: cxx=$CXX std=$CTGRIND_STD opt=$CTGRIND_OPT arch='$CTGRIND_ARCH_FLAGS' lib=$BUILD_LIB"
"$CXX" $CTGRIND_STD -g $CTGRIND_OPT $CTGRIND_ARCH_FLAGS -fno-access-control -pthread \
    -I"$ROOT/include" \
    "$ROOT/tests/integration/security/ctgrind_crypto.cpp" \
    -L"$BUILD_LIB" -lNexusForce -Wl,-rpath,"$BUILD_LIB" \
    -o "$BIN" || exit 1

cd "$ROOT" || exit 1

run_taint_control() {
    local control="$1"
    local marker="$2"
    local log="$OUT_DIR/${control}.log"
    valgrind --tool=memcheck --error-exitcode=99 --track-origins=yes --num-callers=30 \
        --leak-check=no --error-limit=no "$BIN" "$control" >"$log" 2>&1
    local status=$?
    local hits
    hits=$(grep -c "$marker" "$log" || true)
    echo "ctgrind: positive control $control exit=$status hits=$hits log=$log"
    if [ "$status" -ne 99 ] || [ "$hits" -eq 0 ]; then
        echo "ctgrind: positive control $control failed; taint detection is not working" >&2
        return 1
    fi
    return 0
}

run_taint_control positive_control_branch "Conditional jump or move depends on uninitialised value" || exit 125
run_taint_control positive_control_address "Use of uninitialised value" || exit 125

findings=0
unexpected=0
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
    if [ "$status" -ne 0 ] && [ "$status" -ne 99 ]; then
        unexpected=1
    fi
done

if [ -n "$BASELINE" ]; then
    python3 "$ROOT/tests/integration/security/ctgrind_baseline.py" \
        --baseline "$BASELINE" --log-dir "$OUT_DIR" --modes $MODES
    baseline_status=$?
    if [ "$baseline_status" -ne 0 ]; then
        exit "$baseline_status"
    fi
    if [ "$unexpected" -ne 0 ]; then
        exit 1
    fi
    exit 0
fi

if [ "$STRICT" -eq 1 ] && [ "$findings" -ne 0 ]; then
    exit 99
fi
if [ "$unexpected" -ne 0 ]; then
    exit 1
fi
exit 0
