#!/usr/bin/env bash
# Installs the OpenVINO runtime (C++ headers + libs) into /opt/openvino.
# Single source of truth for version + checksum, used by docker/Dockerfile.dev and by CI.
set -euo pipefail

VERSION="2025.3.0.19807.44526285f24"
URL="https://storage.openvinotoolkit.org/repositories/openvino/packages/2025.3/linux/openvino_toolkit_ubuntu24_${VERSION}_x86_64.tgz"
SHA256="de0d5e16b161efea013a5c017e3b2bce1191ca009a1947d392ccab8ed9d0f6e4"
PREFIX="${OPENVINO_PREFIX:-/opt/openvino}"

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
curl -fsSL --retry 3 -o "$tmp/openvino.tgz" "$URL"
echo "${SHA256}  $tmp/openvino.tgz" | sha256sum -c -
sudo_cmd=""
if [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null 2>&1; then sudo_cmd="sudo"; fi
$sudo_cmd mkdir -p "$PREFIX"
$sudo_cmd tar -xzf "$tmp/openvino.tgz" -C "$PREFIX" --strip-components=1
echo "OpenVINO installed to $PREFIX"
