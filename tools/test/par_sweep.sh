#!/usr/bin/env bash
# MKW_REPLAY_PAR's cost against its thread count, without the game: a capture replayed in chunks with each
# MKW_REPLAY_PAR_THREADS value REPEAT times (3), one line per replay: the submissions' replay time, the chunks'
# recording summed over the threads per frame, and the walk and chunks per frame (the "replay in chunks" log line).
# For a change to what the chunk threads share (#600: per-draw cost growing with the threads), before and after.
# Extra MKW_* pass through. Same memory floor and GPU check as replay.sh (one replay at a time).
# Usage: tools/test/par_sweep.sh CAPTURE_DIR NAME [THREADS...]   (default 0 1 2 3 4 5; logs in CAPTURE_DIR/NAME/)
set -euo pipefail
cd "$(dirname "$0")/../.."
cap=${1:?usage: par_sweep.sh CAPTURE_DIR NAME [THREADS...]}
name=${2:?usage: par_sweep.sh CAPTURE_DIR NAME [THREADS...]}
shift 2
threads=("$@")
[ ${#threads[@]} -gt 0 ] || threads=(0 1 2 3 4 5)
if [ -n "$(find runtime -newer build/mkw -name '*.[ch]' -print -quit)" ]; then
  echo "${0##*/}: runtime/ is newer than build/mkw: build first" >&2; exit 1
fi
tools/run/gpu_ok.sh || exit 1
export MKW_GPU_GUARD=${MKW_GPU_GUARD:-1}
out="$cap/$name"
rm -rf "$out"; mkdir -p "$out"
printf '%-8s %-4s %12s %16s %10s %10s\n' threads rep submits_ms chunk_rec_ms/f walk_ms/f chunks_ms/f
for t in "${threads[@]}"; do
  for r in $(seq 1 "${REPEAT:-3}"); do
    avail=$(tools/run/avail.sh --wait "${MIN_AVAIL:-8500}")
    [ "$avail" -ge "${MIN_AVAIL:-8500}" ] || { echo "par_sweep.sh: only $avail MB available" >&2; exit 1; }
    log="$out/t$t-$r.log"
    if ! JOB_MEM=${JOB_MEM:-12G} MKW_REPLAY_PAR=1 MKW_REPLAY_PAR_THREADS=$t tools/run/job.sh run "sweep-t$t-$r" \
        build/mkw --replay "$cap" --out "$out/t$t-$r" --tag f > "$log" 2>&1; then
      echo "t$t-$r: FAILED ($log)"; continue
    fi
    rm -rf "${out:?}/t$t-$r"   # the presents' PNGs: only the timings matter here
    sub=$(grep -oP 'submits replayed in \K[0-9.]+' "$log" || echo -)
    rec=$(grep -oP "chunks' recording \K[0-9.]+" "$log" || echo -)
    walk=$(grep -oP 'per frame walk \K[0-9.]+' "$log" || echo -)
    chk=$(grep -oP 'per frame walk [0-9.]+ ms, chunks \K[0-9.]+' "$log" || echo -)
    printf '%-8s %-4s %12s %16s %10s %10s\n' "$t" "$r" "$sub" "$rec" "$walk" "$chk"
  done
done
