#!/usr/bin/env bash
# Build / test helper for Linux and macOS (Intel and Apple Silicon): the same tasks as dev.ps1
# (Windows PowerShell). Everything runs in Docker so the toolchain matches the Linux targets.
#
#   cpp/scripts/dev.sh image        build the dev image (once)
#   cpp/scripts/dev.sh tools-image  build the offline Python tooling image (paddle): export + golden only
#   cpp/scripts/dev.sh export       convert the Paddle weights to ONNX (cpp/models/*.onnx, git-ignored)
#   cpp/scripts/dev.sh test         configure + build + run tests (warnings are errors)
#   cpp/scripts/dev.sh sanitize     same, under AddressSanitizer + UBSan
#   cpp/scripts/dev.sh tsan         ThreadSanitizer on the worker / pipeline tests (x86 Linux only)
#   cpp/scripts/dev.sh rknn         RKNN backend against the runtime test double
#   cpp/scripts/dev.sh tidy         clang-tidy over src/
#   cpp/scripts/dev.sh format       check clang-format (format-fix rewrites)
#   cpp/scripts/dev.sh sca          static analysis: MISRA-oriented clang-tidy profile + forbidden constructs
#   cpp/scripts/dev.sh cppcheck     cppcheck warning/style/performance/portability checks (reports in cpp/reports)
#   cpp/scripts/dev.sh misra        cppcheck MISRA addon (MISRA C:2012 rules: an approximation, not compliance)
#   cpp/scripts/dev.sh coverage     line + branch coverage of the test suite (cpp/reports/coverage)
#   cpp/scripts/dev.sh golden | golden-infer | golden-e2e [generator args] | golden-e2e-pi   regenerate test data
#
# Environment: SENTINEL_PLATFORM=linux/amd64|linux/arm64|"" overrides the image platform (see below).
# Run it with bash: ./cpp/scripts/dev.sh export. dev.ps1 is the Windows PowerShell twin and cannot be
# run from bash.
set -euo pipefail

task="${1:-}"
shift || true

repo="${SENTINEL_REPO:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"
dev_image="${SENTINEL_DEV_IMAGE:-sentinel-cpp-dev}"
tools_image=sentinel-cpp-tools
owner="$(id -u):$(id -g)"

command -v docker >/dev/null || { echo "docker is not installed or not on PATH (install Docker Engine on Linux, Docker Desktop on macOS)" >&2; exit 1; }
docker info >/dev/null 2>&1 || { echo "the Docker daemon is not running (start Docker Desktop, or: sudo systemctl start docker)" >&2; exit 1; }

# The toolchain image bundles the x86_64 OpenVINO runtime and the recorded test data comes from x86, so on
# ARM hosts (Apple Silicon Macs, ARM Linux) the images run as linux/amd64 under emulation: slower, exact.
case "$(uname -m)" in
  arm64 | aarch64) default_platform=linux/amd64 ;;
  *) default_platform="" ;;
esac
platform="${SENTINEL_PLATFORM-$default_platform}"
PLATFORM=""  # kept as a plain string: an empty array is an error under `set -u` on the bash 3.2 macOS ships
[ -z "$platform" ] || PLATFORM="--platform $platform"

build() { docker build ${PLATFORM} "$@"; }
# SENTINEL_DOCKER_RUN_ARGS: extra `docker run` arguments (CI: the ccache volume, MISRA rule texts).
run() { docker run --rm ${PLATFORM} ${SENTINEL_DOCKER_RUN_ARGS:-} "$@"; }

# Containers run as root (pip installs, the build volume); files they write into the repo are
# handed back to the calling user afterwards.
container() { # container <command>   (the dev image, repo at /src, build volume at /build)
  run -v "$repo:/src" -v sentinel-cpp-build:/build -w /src/cpp "$dev_image" bash -ec "$1"
}
tools() { # tools <entrypoint> <args...>   (the Python tooling image)
  local entry="$1"; shift
  run -e PYTHONHASHSEED=0 -v "$repo:/src" -w /tmp --entrypoint "$entry" "$tools_image" "$@"
}
chown_back() { run -v "$repo:/src" --entrypoint chown "$tools_image" -R "$owner" "$@" 2>/dev/null || true; }

case "$task" in
  image)       build -t "$dev_image" -f "$repo/cpp/docker/Dockerfile.dev" "$repo/cpp" ;;
  tools-image) build -t "$tools_image" -f "$repo/cpp/tools/Dockerfile" "$repo/cpp/tools" ;;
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
  golden-e2e-pi)
    # The second end-to-end recording: the .env.example values plus every pi_optimization feature on.
    pi_args=(--reuse-frames --out-json /src/cpp/tests/golden/golden_e2e_pi.json)
    for setting in CONF_VEHICLE=0.40 CONF_PLATE=0.15 OCR_MIN_CONF=0.20 PLATE_LOCK_SCORE=0.8 \n      EVENT_HEARTBEAT_SECONDS=3.0 OCR_EVERY_N_FRAMES=2 OCR_AFTER_LOCK_EVERY_N=3 OCR_MAX_READS_PER_TRACK=12 \n      OCR_MIN_CROP_W=40 OCR_MIN_CROP_H=12 OCR_MIN_SHARPNESS=20 PLATE_MIN_AGREEING_READS=2 \n      PLATE_RELOCK_RATIO=1.0 PLATE_EDIT_PENALTY=0.9 PLATE_VALIDATE_STATE_CODE=true PLATE_ALLOW_BH=true \n      STITCH_EXCLUDE_LIVE=true STITCH_SPLIT_ON_PLATE_CONFLICT=true STITCH_MIN_SCORE=0.0 TARGET_FPS=4.5; do
      pi_args+=("--env=$setting")
    done
    tools python /src/cpp/tests/golden/gen_e2e_golden.py "${pi_args[@]}"
    chown_back /src/cpp/tests/golden
    ;;
  test)
    container 'cmake -S . -B /build/release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /build/release && ctest --test-dir /build/release --output-on-failure'
    ;;
  sanitize)
    # ModelParity loads the real OpenVINO runtime, whose TBB library is opened with RTLD_DEEPBIND, which
    # the sanitizer runtime refuses (google/sanitizers#611). Those 5 tests run in 'test' instead.
    container 'cmake -S . -B /build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSENTINEL_SANITIZE=ON && cmake --build /build/asan && ctest --test-dir /build/asan --output-on-failure -E ModelParity'
    ;;
  tsan)
    if [ -n "$platform" ]; then
      echo "tsan needs a native x86_64 Linux host (ThreadSanitizer cannot start under emulation)." >&2
      echo "Run it on an x86 Linux machine, or leave it to CI." >&2
      exit 2
    fi
    # TSan cannot start with a high ASLR entropy: run with ASLR off (needs a relaxed seccomp profile).
    run --security-opt seccomp=unconfined -v "$repo:/src" -v sentinel-cpp-build:/build \
      -w /src/cpp "$dev_image" setarch x86_64 -R bash /src/cpp/scripts/tsan.sh
    ;;
  rknn)
    container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON && cmake --build /build/rknn && ctest --test-dir /build/rknn --output-on-failure'
    ;;
  tidy)
    container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null && clang-tidy -p /build/rknn --quiet $(find src -name "*.cpp")'
    ;;
  sca)
    # Static analysis: the MISRA-oriented clang-tidy profile plus the forbidden-construct scan.
    container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null && clang-tidy -p /build/rknn --quiet --config-file=/src/cpp/.clang-tidy-misra $(find src -name "*.cpp") && bash scripts/forbidden_constructs.sh'
    ;;
  cppcheck)   container 'bash scripts/ci/cppcheck.sh general' ;;
  misra)      container 'bash scripts/ci/cppcheck.sh misra' ;;
  coverage)   container 'bash scripts/ci/coverage.sh' ;;
  format)     container 'clang-format --dry-run --Werror $(find src tests -name "*.cpp" -o -name "*.h")' ;;
  format-fix)
    container 'clang-format -i $(find src tests -name "*.cpp" -o -name "*.h")'
    chown_back /src/cpp/src /src/cpp/tests
    ;;
  *)
    sed -n '2,23p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
    exit 2
    ;;
esac
