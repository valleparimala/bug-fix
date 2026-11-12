#!/usr/bin/env bash
# Plate regression check on real footage: runs the edge service over the same video clips once per
# configuration and lists every plate it locked, so a change that alters plates is seen before it is
# switched on.
#
#   tools/plate-regression/plate_regression.sh            (Linux, macOS, Git Bash)
#
# Exact mode: each clip plays once (EDGE_LOOP_FILES=off, EDGE_FILES_ONCE=on) at camera speed into a
# queue large enough that no frame is dropped, and the run waits until every queued frame has been
# analysed. The same build and settings then give the same plates on every run, so a plate that
# differs between "baseline" and a variant is caused by that variant. "baseline-repeat" proves it:
# its plates must equal the baseline's.
#
# CLIPS:    "id|path inside the container" lines (default: the repository's own videos)
# VARIANTS: "name|ENV=VALUE ENV=VALUE ..." lines; "baseline" uses .env.example as is
# Output:   results/plate-regression-<date>[-OUT_TAG]/<variant>/<clip>.log, plates.txt, summary.txt
set -uo pipefail
cd "$(dirname "$0")/../.."
OUT=results/plate-regression-$(date +%Y-%m-%d-%H%M)${OUT_TAG:+-$OUT_TAG}
P=sentinel-plateregression
CLIPS=${CLIPS:-"car2|/videos/car2.mp4
truck|/videos/heavy truck(1).mp4
traffic|/videos/idle_then_traffic.mp4"}
VARIANTS=${VARIANTS:-"baseline|
baseline-repeat|"}

mkdir -p results
# One run at a time: two runs share the compose project and would replace each other's edge
# container, which silently mixes their cameras and settings.
LOCK=results/.plate-regression.lock
if ! mkdir "$LOCK" 2>/dev/null; then
  echo "another plate regression run is active ($LOCK exists); remove it only if no run is going on"
  exit 1
fi
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
mkdir -p "$OUT"
OVERRIDE="$OUT/override.yml"
C=(docker compose -p "$P" -f infra/docker/docker-compose.yml -f "$OVERRIDE")

write_override() {  # $1 = camera id, $2 = path, $3 = space-separated ENV=VALUE pairs
  {
    echo "services:"
    echo "  edge:"
    echo "    environment:"
    echo "      SENTINEL_CAMERAS: '[{\"id\":\"$1\",\"rtsp_url\":\"$2\"}]'"
    echo "      EDGE_LOOP_FILES: \"off\""
    echo "      EDGE_FILES_ONCE: \"on\""
    echo "      EDGE_QUEUE_CAPACITY: \"400\""
    echo "      EDGE_STATS_INTERVAL_SECONDS: \"1\""
    echo "      EDGE_PREVIEW_FPS: \"0\""
    for pair in $3; do
      echo "      ${pair%%=*}: \"${pair#*=}\""
    done
  } >"$OVERRIDE"
}

# Waits until the camera has finished its file and every queued frame was analysed (or dropped;
# the large queue should keep that at 0). Gives up after 15 minutes.
wait_until_done() {
  local end=$(( $(date +%s) + 900 ))
  while [ "$(date +%s)" -lt "$end" ]; do
    sleep 3
    local log; log=$(docker logs sentinel-ai-edge 2>&1)
    # Only counters written after the camera finished: an earlier line misses the last frames.
    local after; after=$(sed -n '/camera finished: end of the video file/,$p' <<<"$log")
    [ -n "$after" ] || continue
    local stats; stats=$(grep "stats:" <<<"$after" | tail -1)
    [ -n "$stats" ] || continue
    local queued inferred dropped
    queued=$(sed -E 's/.* queued=([0-9]+).*/\1/' <<<"$stats")
    dropped=$(sed -E 's/.* dropped=([0-9]+).*/\1/' <<<"$stats")
    inferred=$(sed -E 's/.* inferred=([0-9]+).*/\1/' <<<"$stats")
    [ -n "$queued" ] && [ $((inferred + dropped)) -ge "$queued" ] && { echo "$stats"; return 0; }
  done
  echo "TIMEOUT"
  return 1
}

echo "build from $(git rev-parse --short HEAD)$(git diff --quiet || echo ' + local changes')" | tee "$OUT/summary.txt"
write_override x /dev/null ""
"${C[@]}" build edge api >"$OUT/build.log" 2>&1 || { echo "build failed, see $OUT/build.log"; exit 1; }

while IFS='|' read -r name settings; do
  [ -z "$name" ] && continue
  dir="$OUT/$name"; mkdir -p "$dir"
  : >"$dir/plates.txt"
  echo "== $name ${settings:-(.env.example)}" | tee -a "$OUT/summary.txt"
  while IFS='|' read -r clip path; do
    [ -z "$clip" ] && continue
    write_override "$clip" "$path" "$settings"
    "${C[@]}" up -d --no-build --force-recreate edge >"$dir/$clip.up.log" 2>&1 || { echo "up failed"; exit 1; }
    result=$(wait_until_done)
    echo "   $clip: ${result#*stats: }" | tee -a "$OUT/summary.txt"
    docker logs sentinel-ai-edge >"$dir/$clip.log" 2>&1
    "${C[@]}" stop -t 15 edge >/dev/null 2>&1
    docker rm -f sentinel-ai-edge >/dev/null 2>&1
    # Every lock (exact or by consensus), in order: camera, vehicle, plate.
    grep -E "\| plate (re)?locked( by consensus)? \|" "$dir/$clip.log" \
      | sed -E 's/.*camera=([^ ]+) vehicle=([^ ]+).* plate=([A-Z0-9]+).*/\1 \2 \3/' >>"$dir/plates.txt"
  done <<<"$CLIPS"
done <<<"$VARIANTS"
"${C[@]}" down -v >/dev/null 2>&1

{
  echo
  echo "Locked plates per variant (camera vehicle plate):"
  for d in "$OUT"/*/; do
    echo "--- $(basename "$d")"
    cat "$d/plates.txt"
  done
  echo
  echo "Differences from baseline (< only in baseline, > only in the variant):"
  for d in "$OUT"/*/; do
    v=$(basename "$d")
    [ "$v" = baseline ] && continue
    echo "--- $v"
    changes=$(diff <(awk '{print $1, $3}' "$OUT/baseline/plates.txt" | sort) \
                   <(awk '{print $1, $3}' "$d/plates.txt" | sort) | grep -E '^[<>]')
    if [ -n "$changes" ]; then echo "$changes"; else echo "    (identical)"; fi
  done
} | tee -a "$OUT/summary.txt"
echo "results: $OUT"
