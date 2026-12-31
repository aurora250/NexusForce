#!/usr/bin/env bash
# TEMPORARY macOS arm64 hang diagnostics for Build Verify.

set -uo pipefail

log_file="${1:?usage: watch_macos_arm64_test.sh <log-file> <command> [args...]}"
shift

"$@" >"$log_file" 2>&1 &
test_pid=$!
start_time=$(date +%s)
last_size=-1
last_change=$start_time
stall_limit="${MACOS_ARM64_STALL_SECONDS:-90}"
overall_limit="${MACOS_ARM64_OVERALL_SECONDS:-3000}"
diagnostics_dir="macos-arm64-diagnostics"

collect_diagnostics() {
  local reason="$1"
  mkdir -p "$diagnostics_dir"
  {
    echo "reason=${reason}"
    echo "time=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "test_pid=${test_pid}"
    echo "--- process ---"
    ps -p "$test_pid" -o pid,ppid,state,etime,%cpu,%mem,command 2>&1 || true
    echo "--- threads (ps -M) ---"
    ps -M "$test_pid" 2>&1 || true
    echo "--- open files ---"
    lsof -nP -p "$test_pid" 2>&1 || true
    echo "--- recent test output ---"
    tail -n 120 "$log_file" 2>&1 || true
  } > "$diagnostics_dir/summary.txt" 2>&1
  if command -v sample >/dev/null 2>&1; then
    sample "$test_pid" 3 -file "$diagnostics_dir/sample-1.txt" > "$diagnostics_dir/sample-1.stderr" 2>&1 || true
    if [ ! -s "$diagnostics_dir/sample-1.txt" ]; then
      sudo -n sample "$test_pid" 3 -file "$diagnostics_dir/sample-1.txt" >> "$diagnostics_dir/sample-1.stderr" 2>&1 || true
    fi
    sleep 2
    sample "$test_pid" 3 -file "$diagnostics_dir/sample-2.txt" > "$diagnostics_dir/sample-2.stderr" 2>&1 || true
    if [ ! -s "$diagnostics_dir/sample-2.txt" ]; then
      sudo -n sample "$test_pid" 3 -file "$diagnostics_dir/sample-2.txt" >> "$diagnostics_dir/sample-2.stderr" 2>&1 || true
    fi
  fi
  if command -v vmmap >/dev/null 2>&1; then
    vmmap -summary "$test_pid" > "$diagnostics_dir/vmmap.txt" 2>&1 || true
  fi
  if command -v lldb >/dev/null 2>&1; then
    ( lldb --batch -p "$test_pid" -o 'thread backtrace all' -o 'detach' > "$diagnostics_dir/lldb-backtraces.txt" 2>&1 ) &
    local lldb_pid=$!
    local i=0
    while [ "$i" -lt 20 ]; do
      if ! kill -0 "$lldb_pid" 2>/dev/null; then
        break
      fi
      sleep 1
      i=$((i + 1))
    done
    kill "$lldb_pid" 2>/dev/null || true
    wait "$lldb_pid" 2>/dev/null || true
  fi
  echo "::error::macOS arm64 test process stalled (${reason}). Diagnostics saved under ${diagnostics_dir}/"
  echo "--- last 40 lines of test output ---"
  tail -n 40 "$log_file" 2>&1 || true
}

(
  while kill -0 "$test_pid" 2>/dev/null; do
    size=0
    if [ -f "$log_file" ]; then
      size=$(wc -c < "$log_file" 2>/dev/null | tr -d ' ' || echo 0)
    fi
    now=$(date +%s)
    if [ "$size" != "$last_size" ]; then
      last_size="$size"
      last_change="$now"
    fi
    stalled=$((now - last_change))
    elapsed=$((now - start_time))
    if [ "$stalled" -ge "$stall_limit" ] || [ "$elapsed" -ge "$overall_limit" ]; then
      collect_diagnostics "no output for ${stalled}s, elapsed ${elapsed}s"
      kill -TERM "$test_pid" 2>/dev/null || true
      sleep 2
      kill -KILL "$test_pid" 2>/dev/null || true
      break
    fi
    sleep 10
  done
) &
watchdog_pid=$!

wait "$test_pid"
status=$?
kill "$watchdog_pid" 2>/dev/null || true
wait "$watchdog_pid" 2>/dev/null || true
cat "$log_file" 2>/dev/null || true
exit "$status"
