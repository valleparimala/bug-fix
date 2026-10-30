#!/usr/bin/env bash
# Packs a ready-to-run Sentinel AI build into one file, so a tester can run it on their own Linux
# machine (with their own cameras) without git, compilers or model conversion.
# Runs on Linux, macOS or Git Bash on Windows.
#
#   tools/build-share/export_build.sh                # build the images, then pack
#   tools/build-share/export_build.sh --no-build     # pack the images already built
#   tools/build-share/export_build.sh --out /tmp     # where to write the file (default: current folder)
#
# Result: sentinel-build_<commit>_<date-time>.tar (about 400 MB) containing the service images, the
# models, the compose file, .env.example and the database setup. The tester extracts it and runs
# ./install.sh (see INSTALL.txt inside).
set -euo pipefail

usage() { sed -n '2,13p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; }

build=1
out="."
while [ $# -gt 0 ]; do
  case "$1" in
    --no-build) build=0; shift ;;
    --out) out="${2:?--out needs a folder}"; shift 2 ;;
    -h | --help) usage; exit 0 ;;
    *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
compose="$repo/infra/docker/docker-compose.yml"
# Images built from this repository; postgres, rabbitmq and redis are public and pulled by the tester.
services="edge api archiver dashboard minio"

command -v docker >/dev/null || { echo "docker is not installed or not on PATH" >&2; exit 1; }
ls "$repo"/cpp/models/*.onnx >/dev/null 2>&1 \
  || { echo "no models in cpp/models (run cpp/scripts/dev.sh export first)" >&2; exit 1; }

if [ "$build" -eq 1 ]; then
  echo "building: $services"
  # shellcheck disable=SC2086
  docker compose -f "$compose" build $services
fi

images=""
for s in $services; do
  img="sentinel-ai-$s:latest"
  docker image inspect "$img" >/dev/null 2>&1 || { echo "image $img not found (build it first)" >&2; exit 1; }
  images="$images $img"
done

commit=$(git -C "$repo" rev-parse --short HEAD 2>/dev/null || echo unknown)
branch=$(git -C "$repo" rev-parse --abbrev-ref HEAD 2>/dev/null || echo unknown)
dirty=""
if [ -n "$(git -C "$repo" status --porcelain --untracked-files=no 2>/dev/null)" ]; then
  dirty="-dirty"  # built from uncommitted changes
fi
name="sentinel-build_${commit}${dirty}_$(date +%Y%m%d-%H%M)"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
dir="$work/$name"

# Same layout as the repository, so the unchanged compose file finds every path it mounts.
mkdir -p "$dir/infra/docker/minio" "$dir/migrations" "$dir/cpp/models" "$dir/videos" "$out"
cp "$compose" "$dir/infra/docker/"
cp "$repo/infra/docker/minio/Dockerfile" "$dir/infra/docker/minio/"
cp "$repo/.env.example" "$dir/"
cp "$repo"/migrations/*.sql "$dir/migrations/"
for f in "$repo"/cpp/models/*.onnx "$repo"/cpp/models/*.rknn "$repo"/cpp/models/en_dict.txt; do
  [ -f "$f" ] && cp "$f" "$dir/cpp/models/"
done
cp "$here/install.sh" "$here/INSTALL.txt" "$dir/"
chmod +x "$dir/install.sh"

echo "saving images (a few minutes)"
# shellcheck disable=SC2086
docker save $images | gzip -1 >"$dir/images.tar.gz"

{
  echo "commit: $commit$dirty"
  echo "branch: $branch"
  echo "built_at: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "built_on: $(hostname)"
  echo "images:"
  for img in $images; do echo "  $img $(docker image inspect --format '{{.Id}}' "$img")"; done
} >"$dir/BUILD_INFO.txt"

out_abs=$(cd "$out" && pwd)
tar -cf "$out_abs/$name.tar" -C "$work" "$name"
echo "build saved: $out_abs/$name.tar ($(du -h "$out_abs/$name.tar" | cut -f1))"
[ -z "$dirty" ] || echo "note: built from uncommitted changes (marked -dirty)"
