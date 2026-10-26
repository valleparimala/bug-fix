#!/usr/bin/env bash
# Downloads the Rockchip RKNN runtime SDK (API header + aarch64 runtime library) from the public
# airockchip/rknn-toolkit2 repository into cpp/third_party/rknn (git-ignored), pinned and verified.
# Used by `dev.ps1 fetch-rknn`, by the arm64 image build and by CI.
set -euo pipefail

TAG="v2.3.0"
BASE="https://raw.githubusercontent.com/airockchip/rknn-toolkit2/${TAG}/rknpu2/runtime/Linux/librknn_api"
HEADER_SHA256="340f16c14bc86d41bc5a64251bd1e747dd50899a4438d08707b48d8de384165a"
LIB_SHA256="73993ed4b440460825f21611731564503cc1d5a0c123746477da6cd574f34885"

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
dest="${RKNN_SDK_DIR:-$here/../third_party/rknn}"
mkdir -p "$dest/include" "$dest/lib/aarch64"

fetch() {  # url file sha256
  if [ -f "$2" ] && echo "$3  $2" | sha256sum -c --quiet - 2>/dev/null; then return 0; fi
  curl -fsSL --retry 3 -o "$2" "$1"
  echo "$3  $2" | sha256sum -c -
}
fetch "$BASE/include/rknn_api.h" "$dest/include/rknn_api.h" "$HEADER_SHA256"
fetch "$BASE/aarch64/librknnrt.so" "$dest/lib/aarch64/librknnrt.so" "$LIB_SHA256"
echo "RKNN SDK $TAG ready in $dest"
