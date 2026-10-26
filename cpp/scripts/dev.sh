#!/usr/bin/env bash
# Build / test helper for Linux and macOS: the same tasks as dev.ps1 (Windows PowerShell).
# Everything runs in Docker so the toolchain matches the Linux targets.
#
#   cpp/scripts/dev.sh image        build the dev image (once)
#   cpp/scripts/dev.sh tools-image  build the offline Python tooling image (paddle): export + golden only
#   cpp/scripts/dev.sh export       convert the Paddle weights to ONNX (cpp/models/*.onnx, git-ignored)
#   cpp/scripts/dev.sh test         configure + build + run tests (warnings are errors)
#   cpp/scripts/dev.sh sanitize     same, under AddressSanitizer + UBSan
#   cpp/scripts/dev.sh tsan         ThreadSanitizer on the worker / pipeline tests
#   cpp/scripts/dev.sh rknn         RKNN backend against the runtime test double
#   cpp/scripts/dev.sh tidy         clang-tidy over src/
#   cpp/scripts/dev.sh format       check clang-format (format-fix rewrites)
#   cpp/scripts/dev.sh golden | golden-infer | golden-e2e [generator args]   regenerate test data
#
# Run it with bash (the script is executable: ./cpp/scripts/dev.sh export). dev.ps1 is the
# Windows PowerShell twin and cannot be run from bash.
set -euo pipefail

task="${1:-}"
shift || true

repo="${SENTINEL_REPO:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"  # override only for odd setups
dev_image=sentinel-cpp-dev
tools_image=sentinel-cpp-tools
owner="$(id -u):$(id -g)"

command -v docker >/dev/null || { echo "docker is not installed or not on PATH" >&2; exit 1; }

# Containers run as root (pip installs, the build volume); files they write into the repo are
# handed back to the calling user afterwards.
container() { # container <command...>   (the dev image, repo at /src, build volume at /build)
  docker run --rm -v "$repo:/src" -v sentinel-cpp-build:/build -w /src/cpp "$dev_image" bash -ec "$1"
}
tools() { # tools <entrypoint> <args...>   (the Python tooling image)
  local entry="$1"; shift
  docker run --rm -e PYTHONHASHSEED=0 -v "$repo:/src" -w /tmp --entrypoint "$entry" "$tools_image" "$@"
}
chown_back() { docker run --rm -v "$repo:/src" --entrypoint chown "$tools_image" -R "$owner" "$@" 2>/dev/null || true; }

case "$task" in
  image)       docker build -t "$dev_image" -f "$repo/cpp/docker/Dockerfile.dev" "$repo/cpp" ;;
  tools-image) docker build -t "$tools_image" -f "$repo/cpp/tools/Dockerfile" "$repo/cpp/tools" ;;
  export)
    tools bash /src/cpp/scripts/export_models.sh
    chown_back /src/cpp/models
    ;;
  golden)
    tools python /src/cpp/tests/golden/gen_golden.py --source /src/cpp/tests/golden/reference/demo_paddle.py \
      --out /src/cpp/tests/golden/golden.json
    chown_back /src/cpp/tests/golden
    ;;
  golden-infer)
    tools python /src/cpp/tests/golden/gen_infer_golden.py
    chown_back /src/cpp/tests/golden /src/cpp/tests/fixtures
    ;;
  golden-e2e)
    tools python /src/cpp/tests/golden/gen_e2e_golden.py "$@"
    chown_back /src/cpp/tests/golden /src/cpp/tests/fixtures_e2e
    ;;
  test)
    container 'cmake -S . -B /build/release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /build/release && ctest --test-dir /build/release --output-on-failure'
    ;;
  sanitize)
    container 'cmake -S . -B /build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSENTINEL_SANITIZE=ON && cmake --build /build/asan && ctest --test-dir /build/asan --output-on-failure'
    ;;
  tsan)
    # TSan cannot start with a high ASLR entropy: run with ASLR off (needs a relaxed seccomp profile).
    docker run --rm --security-opt seccomp=unconfined -v "$repo:/src" -v sentinel-cpp-build:/build \
      -w /src/cpp "$dev_image" setarch x86_64 -R bash /src/cpp/scripts/tsan.sh
    ;;
  rknn)
    container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON && cmake --build /build/rknn && ctest --test-dir /build/rknn --output-on-failure'
    ;;
  tidy)
    container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null && clang-tidy -p /build/rknn --quiet $(find src -name "*.cpp")'
    ;;
  format)     container 'clang-format --dry-run --Werror $(find src tests -name "*.cpp" -o -name "*.hpp")' ;;
  format-fix)
    container 'clang-format -i $(find src tests -name "*.cpp" -o -name "*.hpp")'
    chown_back /src/cpp/src /src/cpp/tests
    ;;
  *)
    sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 2
    ;;
esac
