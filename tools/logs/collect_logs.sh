#!/usr/bin/env bash
# Collects the logs of every Sentinel AI container into one zip, ready to download or send.
# Linux / macOS (Windows: collect_logs.ps1).
#
#   tools/logs/collect_logs.sh                 # everything Docker still has
#   tools/logs/collect_logs.sh --since 24h     # only the last 24 hours (also 30m, 2h, 2026-10-30T09:00:00)
#   tools/logs/collect_logs.sh --out /tmp      # where to put the zip (default: current folder)
#
# Result: sentinel-logs_<host>_<date-time>.zip. Whoever receives it extracts it and double-clicks
# EXTRACT_LOGS.bat (Windows) or runs ./extract_logs.sh (Linux): every logs/<service>.txt.gz becomes
# a .txt file and analysis/_report.txt is written. See HOW_TO_READ.txt inside the bundle.
# Needs `zip`; without it a .tar.gz is written instead.
set -euo pipefail

usage() { sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

since=""
out="."
while [ $# -gt 0 ]; do
  case "$1" in
    --since) since="${2:?--since needs a value}"; shift 2 ;;
    --out) out="${2:?--out needs a folder}"; shift 2 ;;
    -h | --help) usage; exit 0 ;;
    *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
command -v docker >/dev/null || { echo "docker is not installed or not on PATH" >&2; exit 1; }
containers=$(docker ps -a --filter "name=sentinel-ai" --format '{{.Names}}' | sort)
if [ -z "$containers" ]; then
  echo "no sentinel-ai containers found (is the stack installed on this machine?)" >&2
  exit 1
fi

host=$(hostname)
stamp=$(date +%Y%m%d-%H%M%S)
name="sentinel-logs_${host}_${stamp}"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
dir="$work/$name"
mkdir -p "$dir/logs" "$dir/scripts" "$out"

for c in $containers; do
  # sentinel-ai-api-1 -> api, sentinel-ai-edge -> edge
  svc="${c#sentinel-ai-}"
  svc="${svc%-[0-9]*}"
  # stdout and stderr together (the edge service logs to stderr), compressed.
  if [ -n "$since" ]; then
    docker logs --since "$since" "$c" 2>&1 | gzip -9 >"$dir/logs/$svc.txt.gz" || true
  else
    docker logs "$c" 2>&1 | gzip -9 >"$dir/logs/$svc.txt.gz" || true
  fi
  echo "  $svc: $(gzip -dc "$dir/logs/$svc.txt.gz" | wc -l | tr -d ' ') lines"
done

{
  echo "collected_at: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "host: $host"
  echo "since: ${since:-everything Docker kept}"
  repo="$(cd "$here/../.." && pwd)"
  if git -C "$repo" rev-parse --short HEAD >/dev/null 2>&1; then
    echo "git: $(git -C "$repo" rev-parse --abbrev-ref HEAD) $(git -C "$repo" rev-parse --short HEAD)"
  fi
  echo
  echo "== containers"
  docker ps -a --filter "name=sentinel-ai" --format 'table {{.Names}}\t{{.Status}}\t{{.Image}}'
  echo
  echo "== resources (snapshot)"
  running=$(docker ps -q --filter "name=sentinel-ai")
  if [ -n "$running" ]; then
    # shellcheck disable=SC2086
    docker stats --no-stream --format 'table {{.Name}}\t{{.CPUPerc}}\t{{.MemUsage}}' $running
  fi
} >"$dir/logs/_info.txt" 2>&1

# The extractor travels with the logs, so the bundle opens on any machine without this repository.
cp "$here/bundle/EXTRACT_LOGS.bat" "$here/bundle/HOW_TO_READ.txt" "$dir/"
cp "$here/parse_logs.sh" "$dir/extract_logs.sh"
cp "$here/parse_logs.ps1" "$dir/scripts/parse_logs.ps1"
chmod +x "$dir/extract_logs.sh"

out_abs=$(cd "$out" && pwd)
if command -v zip >/dev/null; then
  archive="$out_abs/$name.zip"
  (cd "$work" && zip -qr "$archive" "$name")
else
  archive="$out_abs/$name.tar.gz"
  echo "note: 'zip' is not installed (sudo apt install zip); writing a .tar.gz instead"
  tar -czf "$archive" -C "$work" "$name"
fi
echo "logs saved: $archive"
