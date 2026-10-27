#!/usr/bin/env bash
# ThreadSanitizer run, executed inside the dev container by `dev.ps1 tsan`.
# Covers the code that owns threads / atomics (worker loop, stop flag, pipeline with fake models).
# The real-model tests are excluded: OpenVINO's TBB cannot be loaded under any sanitizer.
set -euo pipefail
cd /src/cpp
cmake -S . -B /build/tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSENTINEL_TSAN=ON
cmake --build /build/tsan
export TSAN_OPTIONS="suppressions=/src/cpp/tsan.supp"
ctest --test-dir /build/tsan -R "Worker|Base64|Uuid|AmqpTransport|EventJson|AlprPipelineFake|EdgeService|FrameSource|BoundedQueue|MotionGate|CameraDirectory|CompositeSink|EdgeConfig|FramePreview" \
      -E ModelParity --output-on-failure
