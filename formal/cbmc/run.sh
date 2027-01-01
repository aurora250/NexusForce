#!/usr/bin/env bash
#
# Bounded CBMC functional checks for src/core/crypto/ct_arith.hpp.
# Default: run the targets that are expected to complete locally.
# --all:   also attempt the currently unresolved targets with CBMC_TIMEOUT.
#
# Tool selection: CBMC / GOTO_CC environment variables, else PATH, else the
# repo-local .tmp/cbmc-root/usr/bin unpacked for this workspace.
# Output is written below .tmp/cbmc-out (ignored by git).

set -u -o pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"
cd "$ROOT" || exit 2

usage() {
    cat <<'EOF'
Usage: formal/cbmc/run.sh [--all]

  (no option)  run the verified target set
  --all        additionally attempt unresolved targets; a timeout makes the
               script exit non-zero

The extended targets (ct_cond_sub_high, ct_from_bytes, ct_to_bytes,
ct_reduce_once, ct_mod_add, ct_mod_sub) run with
--no-array-field-sensitivity; see formal/cbmc/README.md for the CBMC
array-field-sensitivity limitation that motivates this option.

Environment:
  CBMC                 path to the cbmc binary (otherwise PATH)
  GOTO_CC              path to the goto-cc binary (otherwise PATH)
  Z3                   path to the z3 binary for the Z3-assisted targets
  CBMC_TIMEOUT         per-target timeout in seconds (default: 60)
  CBMC_OUT_DIR         build/log directory (default: <repo>/.tmp/cbmc-out)
  MINISAT_LIB_DIR      directory containing libminisat for LD_LIBRARY_PATH

On this workspace the tools may be unpacked in:
  .tmp/cbmc-root/usr/bin/{cbmc,goto-cc}
  .tmp/minisat-root/usr/lib
  .tmp/z3-root/usr/bin/z3
These paths are temporary/ignored and are not part of the repository.
EOF
}

INCLUDE_UNRESOLVED=0
for arg in "$@"; do
    case "$arg" in
        --all|--include-unresolved)
            INCLUDE_UNRESOLVED=1
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "error: unknown argument: $arg" >&2
            usage >&2
            exit 2
            ;;
    esac
done

CBMC_TIMEOUT="${CBMC_TIMEOUT:-60}"
case "$CBMC_TIMEOUT" in
    ''|*[!0-9]*)
        echo "error: CBMC_TIMEOUT must be a positive integer" >&2
        exit 2
        ;;
esac
if [[ "$CBMC_TIMEOUT" -le 0 ]]; then
    echo "error: CBMC_TIMEOUT must be a positive integer" >&2
    exit 2
fi

MINISAT_DIR="${MINISAT_LIB_DIR:-}"
if [[ -z "$MINISAT_DIR" && -d "$ROOT/.tmp/minisat-root/usr/lib" ]]; then
    MINISAT_DIR="$ROOT/.tmp/minisat-root/usr/lib"
fi
if [[ -n "$MINISAT_DIR" ]]; then
    export LD_LIBRARY_PATH="$MINISAT_DIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

LOCAL_TOOL_DIR="$ROOT/.tmp/cbmc-root/usr/bin"

if [[ -n "${CBMC:-}" ]]; then
    CBMC_BIN="$CBMC"
elif CBMC_BIN="$(command -v cbmc 2>/dev/null)"; then
    :
elif [[ -x "$LOCAL_TOOL_DIR/cbmc" ]]; then
    CBMC_BIN="$LOCAL_TOOL_DIR/cbmc"
else
    echo "error: cbmc not found; set CBMC or add it to PATH" >&2
    exit 2
fi

if [[ -n "${GOTO_CC:-}" ]]; then
    GOTO_CC_BIN="$GOTO_CC"
elif GOTO_CC_BIN="$(command -v goto-cc 2>/dev/null)"; then
    :
elif [[ -x "$LOCAL_TOOL_DIR/goto-cc" ]]; then
    GOTO_CC_BIN="$LOCAL_TOOL_DIR/goto-cc"
else
    echo "error: goto-cc not found; set GOTO_CC or add it to PATH" >&2
    exit 2
fi

Z3_BIN="${Z3:-}"
if [[ -z "$Z3_BIN" ]]; then
    if Z3_BIN="$(command -v z3 2>/dev/null)"; then
        :
    elif [[ -x "$ROOT/.tmp/z3-root/usr/bin/z3" ]]; then
        Z3_BIN="$ROOT/.tmp/z3-root/usr/bin/z3"
    else
        Z3_BIN=""
    fi
fi
Z3_AVAILABLE=0
if [[ -n "$Z3_BIN" && -x "$Z3_BIN" ]]; then
    export PATH="$(dirname -- "$Z3_BIN"):$PATH"
    Z3_AVAILABLE=1
fi

if ! CBMC_VERSION_OUTPUT="$("$CBMC_BIN" --version 2>&1)"; then
    echo "error: failed to run cbmc: $CBMC_BIN" >&2
    printf '%s\n' "$CBMC_VERSION_OUTPUT" >&2
    echo "hint: for the repo-local unpack set MINISAT_LIB_DIR=.tmp/minisat-root/usr/lib" >&2
    exit 2
fi
CBMC_VERSION="$(printf '%s\n' "$CBMC_VERSION_OUTPUT" | head -n 1)"
if ! "$GOTO_CC_BIN" --version >/dev/null 2>&1; then
    echo "error: failed to run goto-cc: $GOTO_CC_BIN" >&2
    exit 2
fi

TIMEOUT_BIN=""
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT_BIN="$(command -v timeout)"
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT_BIN="$(command -v gtimeout)"
fi
if [[ -z "$TIMEOUT_BIN" && "$INCLUDE_UNRESOLVED" -eq 1 ]]; then
    echo "warning: no timeout(1)/gtimeout; unresolved targets may run indefinitely" >&2
fi

OUT_DIR="${CBMC_OUT_DIR:-$ROOT/.tmp/cbmc-out}"
LOG_DIR="$OUT_DIR/logs"
mkdir -p "$LOG_DIR" || exit 2

echo "CBMC:         $CBMC_BIN"
echo "CBMC version: $CBMC_VERSION"
echo "goto-cc:      $GOTO_CC_BIN"
if [[ "$Z3_AVAILABLE" -eq 1 ]]; then
    echo "z3:           $Z3_BIN"
else
    echo "z3:           not found (wide-multiply/inverse Z3 targets skipped)"
fi
echo "output dir:   $OUT_DIR"
echo "timeout:      ${CBMC_TIMEOUT}s per target"
echo

BUILD_FAILED=0
for harness in ct_arith_base ct_arith_mul_wide ct_arith_inverse ct_arith_extended ct_arith_mont ct_arith_mont_toy; do
    source_file="$SCRIPT_DIR/$harness.cpp"
    object_file="$OUT_DIR/$harness.gb"
    compile_log="$LOG_DIR/$harness.compile.log"
    rm -f -- "$object_file"
    if "$GOTO_CC_BIN" -std=c++14 -I "$SCRIPT_DIR/stub" -I "$ROOT/src" \
            "$source_file" -o "$object_file" >"$compile_log" 2>&1; then
        echo "[build] $harness: ok"
    else
        echo "[build] $harness: FAILED (see $compile_log)" >&2
        tail -n 20 "$compile_log" >&2
        BUILD_FAILED=1
    fi
done
if [[ "$BUILD_FAILED" -ne 0 ]]; then
    echo "error: harness build failed" >&2
    exit 1
fi
echo

# label | harness | function | unwind | solver | extra CBMC options
VERIFIED_TARGETS=(
    "ct_add|ct_arith_base|check_ct_add|5|"
    "ct_sub|ct_arith_base|check_ct_sub|6|"
    "ct_compare|ct_arith_base|check_ct_compare|6|"
    "ct_select|ct_arith_base|check_ct_select|19|"
    "ct_nonzero|ct_arith_base|check_ct_nonzero|19|"
    "ct_bit_mask|ct_arith_base|check_ct_bit_mask|19|"
    "ct_mul_count1|ct_arith_base|check_ct_mul_count1|5|"
    "ct_cond_sub_high|ct_arith_extended|check_ct_cond_sub_high|6||--no-array-field-sensitivity"
    "ct_from_bytes|ct_arith_extended|check_ct_from_bytes|14||--no-array-field-sensitivity"
    "ct_to_bytes|ct_arith_extended|check_ct_to_bytes|14||--no-array-field-sensitivity"
    "ct_reduce_once|ct_arith_extended|check_ct_reduce_once|5||--no-array-field-sensitivity"
    "ct_mod_add|ct_arith_extended|check_ct_mod_add|5||--no-array-field-sensitivity"
    "ct_mod_sub|ct_arith_extended|check_ct_mod_sub|5||--no-array-field-sensitivity"
    "ct_mont_mul_toy97_count1|ct_arith_mont_toy|check_ct_mont_mul_toy_count1|50||--no-array-field-sensitivity"
    "ct_mont_mul_toy97_count2|ct_arith_mont_toy|check_ct_mont_mul_toy_count2|50||--no-array-field-sensitivity"
    "ct_mont_pow_toy97|ct_arith_mont_toy|check_ct_mont_pow_toy|50||--no-array-field-sensitivity"
    "ct_mod_exp_normal_toy97|ct_arith_mont_toy|check_ct_mod_exp_normal_toy|50||--no-array-field-sensitivity"
    "ct_mod_inverse_prime_toy97|ct_arith_mont_toy|check_ct_mod_inverse_prime_toy|50||--no-array-field-sensitivity"
    "ct_mont_init_toy97|ct_arith_mont_toy|check_ct_mont_init_toy|70||--no-array-field-sensitivity"
    "ct_mont_init_fixture1000003|ct_arith_mont|check_ct_mont_init_count1|70||--no-array-field-sensitivity"
)

# Z3 targets require a z3 executable (the CBMC --z3 backend).
Z3_TARGETS=(
    "ct_mul_count1_wide|ct_arith_mul_wide|check_ct_mul_count1_wide|5|z3"
    "ct_inverse_mod_2_32|ct_arith_inverse|check_ct_inverse_mod_2_32|7|z3"
)

# Known not to finish within the local solver budget; opt-in only.
if [[ "$Z3_AVAILABLE" -eq 1 ]]; then
    UNRESOLVED_TARGETS=(
        "ct_mul_count2|ct_arith_mul_wide|check_ct_mul_count2|6|"
        "ct_mont_mul_count1|ct_arith_mont|check_ct_mont_mul_count1|5||--no-array-field-sensitivity"
    )
else
    UNRESOLVED_TARGETS=(
        "ct_mul_count1_wide|ct_arith_mul_wide|check_ct_mul_count1_wide|5|"
        "ct_mul_count2|ct_arith_mul_wide|check_ct_mul_count2|6|"
        "ct_inverse_mod_2_32|ct_arith_inverse|check_ct_inverse_mod_2_32|7|"
        "ct_mont_mul_count1|ct_arith_mont|check_ct_mont_mul_count1|5||--no-array-field-sensitivity"
    )
fi

PASS_COUNT=0
FAIL_COUNT=0
TIMEOUT_COUNT=0
ERROR_COUNT=0
SKIP_COUNT=0

run_target() {
    local label="$1"
    local harness="$2"
    local function="$3"
    local unwind="$4"
    local solver="${5:-}"
    local extra="${6:-}"
    local object_file="$OUT_DIR/$harness.gb"
    local log="$LOG_DIR/$function.log"
    local rc=0
    local -a command=(
        "$CBMC_BIN" "$object_file"
        --function "$function"
        --unwind "$unwind"
        --unwinding-assertions
        --drop-unused-functions
    )
    if [[ -n "$extra" ]]; then
        local -a extra_args=()
        read -r -a extra_args <<<"$extra"
        command+=("${extra_args[@]}")
    fi
    if [[ "$solver" == "z3" ]]; then
        command+=(--z3)
    fi

    if [[ -n "$TIMEOUT_BIN" ]]; then
        "$TIMEOUT_BIN" "$CBMC_TIMEOUT" "${command[@]}" >"$log" 2>&1
        rc=$?
    else
        "${command[@]}" >"$log" 2>&1
        rc=$?
    fi

    local status="ERROR"
    local detail="exit=$rc"
    if [[ "$rc" -eq 0 ]] && grep -q 'VERIFICATION SUCCESSFUL' "$log" &&
            grep -F "function $function" "$log" >/dev/null; then
        status="PASS"
        detail="VERIFICATION SUCCESSFUL"
        PASS_COUNT=$((PASS_COUNT + 1))
    elif [[ "$rc" -eq 124 || "$rc" -eq 137 ]]; then
        status="TIMEOUT"
        detail="no result within ${CBMC_TIMEOUT}s"
        TIMEOUT_COUNT=$((TIMEOUT_COUNT + 1))
    elif grep -q 'VERIFICATION FAILED' "$log"; then
        status="FAIL"
        detail="VERIFICATION FAILED"
        FAIL_COUNT=$((FAIL_COUNT + 1))
    else
        ERROR_COUNT=$((ERROR_COUNT + 1))
    fi

    printf '[%s] %-22s %s (exit=%s, unwind=%s)\n' \
        "$status" "$label" "$detail" "$rc" "$unwind"
    printf '       function=%s log=%s\n' "$function" "$log"
}

echo "Verified target set:"
for spec in "${VERIFIED_TARGETS[@]}"; do
    IFS='|' read -r label harness function unwind solver extra <<<"$spec"
    run_target "$label" "$harness" "$function" "$unwind" "$solver" "$extra"
done
echo

if [[ "$Z3_AVAILABLE" -eq 1 ]]; then
    echo "Z3-assisted targets:"
    for spec in "${Z3_TARGETS[@]}"; do
        IFS='|' read -r label harness function unwind solver extra <<<"$spec"
        run_target "$label" "$harness" "$function" "$unwind" "$solver" "$extra"
    done
    echo
fi

if [[ "$INCLUDE_UNRESOLVED" -eq 1 ]]; then
    echo "Unresolved targets (attempted with ${CBMC_TIMEOUT}s timeout):"
for spec in "${UNRESOLVED_TARGETS[@]}"; do
        IFS='|' read -r label harness function unwind solver extra <<<"$spec"
        run_target "$label" "$harness" "$function" "$unwind" "$solver" "$extra"
    done
else
    echo "Unresolved targets (not attempted; use --all to try):"
for spec in "${UNRESOLVED_TARGETS[@]}"; do
        IFS='|' read -r label harness function unwind solver extra <<<"$spec"
        SKIP_COUNT=$((SKIP_COUNT + 1))
        printf '[SKIP] %-22s known unresolved (function=%s)\n' "$label" "$function"
    done
fi
echo

echo "Summary: ${PASS_COUNT} passed, ${FAIL_COUNT} failed, ${TIMEOUT_COUNT} timed out, ${ERROR_COUNT} errors, ${SKIP_COUNT} skipped."
if [[ "$FAIL_COUNT" -ne 0 || "$TIMEOUT_COUNT" -ne 0 || "$ERROR_COUNT" -ne 0 ]]; then
    exit 1
fi
if [[ "$SKIP_COUNT" -ne 0 ]]; then
    echo "note: skipped targets are NOT verified; see formal/cbmc/README.md."
fi
exit 0
