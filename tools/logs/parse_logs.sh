#!/usr/bin/env bash
# Opens a log bundle from collect_logs.sh (.zip, .tar.gz or an extracted folder), extracts it next to
# the archive and writes an analysis. Linux / macOS (Windows: parse_logs.ps1).
#
#   tools/logs/parse_logs.sh sentinel-logs_<host>_<date-time>.zip
#
# Written into the extracted folder:
#   _report.txt        summary: lines per service, edge lines per level and class, errors and
#                      warnings, cameras, plates read, throughput, live view
#   errors.txt         every ERROR / WARN line of every service
#   plates.txt         every locked plate (time, camera, plate, reads)
#   stats.csv          the edge's 30-second counters, one row per line (open in a spreadsheet)
#   by-class/<Class>.txt   the edge log split by the class that wrote each line
set -euo pipefail

usage() { sed -n '2,14p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }
[ $# -eq 1 ] || { usage >&2; exit 2; }
[ "$1" = "-h" ] || [ "$1" = "--help" ] && { usage; exit 0; }

input="$1"
[ -e "$input" ] || { echo "not found: $input" >&2; exit 1; }

# --- 1. extract -------------------------------------------------------------------------------
if [ -d "$input" ]; then
  dir="$input"
else
  parent=$(cd "$(dirname "$input")" && pwd)
  case "$input" in
    *.zip)
      command -v unzip >/dev/null || { echo "'unzip' is not installed (sudo apt install unzip)" >&2; exit 1; }
      unzip -qo "$input" -d "$parent"
      dir="$parent/$(basename "$input" .zip)"
      ;;
    *.tar.gz | *.tgz)
      tar -xzf "$input" -C "$parent"
      dir="$parent/$(basename "$(basename "$input" .tar.gz)" .tgz)"
      ;;
    *) echo "expected a .zip, .tar.gz or a folder: $input" >&2; exit 1 ;;
  esac
fi
[ -d "$dir" ] || { echo "the archive did not contain the expected folder: $dir" >&2; exit 1; }

edge="$dir/sentinel-ai-edge.txt"
report="$dir/_report.txt"

# Edge lines in one shape: "time | LEVEL | SENTINELAI | Class | message | key=value ...".
# JSON lines (LOG_FORMAT=json, and the older builds that had no app / class) are rewritten into it,
# with class "-" when the line has none; libav lines ("[h264 @ ...]") get the class "libav".
normalised="$dir/.edge_normalised.txt"
if [ -f "$edge" ]; then
  awk '
    /^\{"time":/ {
      line = $0; sub(/^\{/, "", line); sub(/\}[[:space:]]*$/, "", line)
      t = ""; lvl = ""; cls = ""; msg = ""; rest = ""
      while (match(line, /"[^"]+":"([^"\\]|\\.)*"/)) {
        pair = substr(line, RSTART, RLENGTH); line = substr(line, RSTART + RLENGTH)
        k = pair; sub(/":".*/, "", k); sub(/^"/, "", k)
        v = pair; sub(/^"[^"]+":"/, "", v); sub(/"$/, "", v)
        if (k == "time") t = v
        else if (k == "level") lvl = v
        else if (k == "class") cls = v
        else if (k == "msg") msg = v
        else if (k != "app") rest = rest " " k "=" v
      }
      if (cls == "") cls = "-"
      printf "%s | %-5s | SENTINELAI | %-15s | %s", t, lvl, cls, msg
      if (rest != "") printf " |%s", rest
      printf "\n"
      next
    }
    /^\[[a-z0-9_]+ @ / { print "- | INFO  | SENTINELAI | libav           | " $0; next }
    { print }
  ' "$edge" >"$normalised"
else
  : >"$normalised"
fi

field() { awk -F' \\| ' -v n="$1" 'NF >= 5 { gsub(/ +$/, "", $n); print $n }'; }

# --- 2. side files ----------------------------------------------------------------------------
grep -hE '\| (ERROR|WARN) |"level":"(ERROR|WARN)"|panic:|fatal' "$dir"/*.txt 2>/dev/null \
  | grep -v '^collected_at' >"$dir/errors.txt" || true

{
  echo "time | camera | plate | reads"
  grep 'plate locked' "$normalised" | sed -E 's/^([^ ]+) .*camera=([^ ]+).* plate=([^ ]+) reads=([0-9]+).*/\1 | \2 | \3 | \4/' || true
} >"$dir/plates.txt"

{
  echo "time,cameras,read,gated,queued,dropped,inferred,events,event_failures,source_errors,stream_lag_ms"
  grep '| stats: ' "$normalised" | awk '
    BEGIN { n = split("cameras read gated queued dropped inferred events event_failures source_errors stream_lag_ms", k, " ") }
    {
      row = $1
      for (i = 1; i <= n; i++) {
        v = ""
        if (match($0, " " k[i] "=-?[0-9]+")) { v = substr($0, RSTART + length(k[i]) + 2, RLENGTH - length(k[i]) - 2) }
        row = row "," v
      }
      print row
    }' || true
} >"$dir/stats.csv"

mkdir -p "$dir/by-class"
rm -f "$dir/by-class/"*.txt
field 4 <"$normalised" | sort -u | while read -r cls; do
  [ -n "$cls" ] || continue
  file="$cls"
  [ "$file" = "-" ] && file="unknown"  # lines from builds that did not log a class
  awk -F' \\| ' -v c="$cls" '{ x = $4; gsub(/ +$/, "", x); if (x == c) print }' "$normalised" >"$dir/by-class/$file.txt"
done

# --- 3. report --------------------------------------------------------------------------------
{
  echo "SENTINEL AI LOG REPORT"
  echo "source: $(basename "$dir")"
  echo "generated: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo
  [ -f "$dir/_info.txt" ] && { cat "$dir/_info.txt"; echo; }

  echo "== lines per service"
  for f in "$dir"/sentinel-ai-*.txt; do
    [ -f "$f" ] && printf '  %-28s %8s lines\n' "$(basename "$f" .txt)" "$(wc -l <"$f" | tr -d ' ')"
  done
  echo

  echo "== edge: first and last line"
  head -1 "$normalised" | cut -c1-160
  tail -1 "$normalised" | cut -c1-160
  echo

  echo "== edge: lines per level"
  field 2 <"$normalised" | sort | uniq -c | sort -rn | sed 's/^/  /'
  echo
  echo "== edge: lines per class"
  field 4 <"$normalised" | sort | uniq -c | sort -rn | sed 's/^/  /'
  echo

  echo "== errors and warnings, all services: $(wc -l <"$dir/errors.txt" | tr -d ' ') lines (full list: errors.txt)"
  echo "  most frequent:"
  sed -E 's/^[0-9T:.Z-]+ \| //; s/"time":"[^"]*",//; s/[0-9a-f]{8}-[0-9a-f-]{27}/<id>/g; s/[0-9]+/N/g' "$dir/errors.txt" \
    | cut -c1-140 | sort | uniq -c | sort -rn | head -15 | sed 's/^/  /'
  echo

  echo "== cameras"
  grep -E 'camera (started|connected|stopped)|camera source error|stream ended' "$normalised" \
    | sed -E 's/^([^ ]+) .*\| ([a-z][^|]*) \| (.*)$/  \1  \2 \3/' | cut -c1-170 | tail -30
  echo

  echo "== plates locked: $(($(wc -l <"$dir/plates.txt") - 1)) (full list: plates.txt)"
  tail -n +2 "$dir/plates.txt" | awk -F' \\| ' '{ print $3 }' | sort | uniq -c | sort -rn | head -20 | sed 's/^/  /'
  echo

  echo "== throughput (30-second counters; full table: stats.csv)"
  rows=$(($(wc -l <"$dir/stats.csv") - 1))
  if [ "$rows" -gt 0 ]; then
    first=$(sed -n '2p' "$dir/stats.csv")
    last=$(tail -1 "$dir/stats.csv")
    echo "  rows: $rows   first: ${first%%,*}   last: ${last%%,*}"
    echo "$last" | awk -F, '{ q = $5; d = $6;
      printf "  last totals: cameras=%s read=%s gated=%s queued=%s dropped=%s inferred=%s events=%s event_failures=%s source_errors=%s\n", $2, $3, $4, $5, $6, $7, $8, $9, $10;
      if (q > 0) printf "  AI frames dropped: %.1f%% (above ~5%% the AI cannot keep up)\n", 100 * d / q }'
  else
    echo "  no stats lines (the edge service ran for less than 30 s, or its log is missing)"
  fi
  echo

  echo "== live view"
  grep '| preview: ' "$normalised" | tail -3 | sed -E 's/^([^ ]+) .*preview: /  \1  /' || echo "  no preview lines"
  echo

  echo "== edge shutdown"
  if grep -q 'edge service stopped cleanly' "$normalised"; then
    echo "  clean stop logged: $(grep 'edge service stopped cleanly' "$normalised" | tail -1 | cut -d' ' -f1)"
  else
    echo "  no clean stop in this log (still running when collected, or it was killed)"
  fi
} >"$report"

rm -f "$normalised"
echo "report: $report"
echo "also:   $dir/errors.txt  $dir/plates.txt  $dir/stats.csv  $dir/by-class/"
