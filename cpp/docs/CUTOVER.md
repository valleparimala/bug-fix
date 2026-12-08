# Cut-over checklist: Python worker -> C++ edge service

The Python worker is already removed from this branch (`cpp-on-pi-optimization`); it lives on in
`origin/pi_optimization`, which is the fallback and the reference. The boxes below are the live-camera
tests the team still has to tick on real hardware with real footage.

## 1. Shadow-mode comparison (real footage, this machine or the target)

The reference is the original Python worker callback; the candidate is the C++ pipeline.

1. Put 2-5 minutes of **real camera footage with legible plates** at `cpp/tests/fixtures_e2e/real.mp4`.
2. `.\cpp\scripts\dev.ps1 golden-e2e --real --video /src/cpp/tests/fixtures_e2e/real.mp4 --out-dir /src/cpp/tests/shadow/frames --out-json /src/cpp/tests/shadow/golden.json`
   (runs the real Python callback over frames of the footage, nothing drawn onto them, and records the events).
3. `SENTINEL_E2E_GOLDEN=cpp/tests/shadow/golden.json SENTINEL_E2E_FRAMES=cpp/tests/shadow/frames ctest -R EndToEnd`
   compares the C++ events with the recorded ones: same events, same plates, same order.
4. Acceptable: identical plate strings and event sequence. Report any difference with the frame index;
   do not loosen tolerances to make it pass.

## 2. Target hardware

| Item | How to verify | Done |
|---|---|---|
| Intel N100: VAAPI/QSV decode | `EDGE_HWACCEL=vaapi EDGE_HWACCEL_DEVICE=/dev/dri/renderD128`, check "hwaccel" in the camera start log and CPU use | [ ] |
| NVIDIA NVDEC decode (verified on RTX 5050) | `EDGE_HWACCEL=cuda` (or `auto`), container started with `--gpus all` and `NVIDIA_DRIVER_CAPABILITIES=compute,video,utility`; look for "hardware decoding enabled: cuda" | [x] |
| RK3588: build | `docker build -f cpp/docker/Dockerfile.edge.arm64 ...` (production binary only; `--build-arg RUN_TESTS=ON` also runs the tests) or native `-DSENTINEL_WITH_RKNN=ON -DSENTINEL_WITH_OPENVINO=OFF -DSENTINEL_BUILD_TESTS=OFF` | [ ] |
| RK3588: models | `python cpp/scripts/export_rknn.py` -> `cpp/models/*.rknn`; INT8 needs a calibration set of real frames | [ ] |
| RK3588: accuracy | RKNN vs ONNX comparison in `rknn_report.json`, then step 1 above on the board | [ ] |
| 24 h soak | `docker stats` / `/proc/<pid>/status` RSS every 5 min: flat memory, no restarts, queue drops stay near 0 | [ ] |

## 3. Switch over

1. `docker compose -f infra/docker/docker-compose.yml up -d`
   (the `edge` service replaces the ingestion AI path and the Python worker; archiver / API / dashboard unchanged).
   Cameras: add them in the dashboard, or set `SENTINEL_CAMERAS` on the `edge` service. `LOG_LEVEL=debug` for detail.
2. Watch the archiver for events for a day. To compare with Python, run the `pi_optimization` stack on the same
   cameras in parallel (shadow period).
3. The Python worker was already removed from this branch in its own commit (the compose files now start the
   C++ `edge` service by default). `origin/pi_optimization` still has the complete Python implementation: use it as
   the fallback and as the reference when a camera test looks different.

## 4. Rollback

Rollback = check out `origin/pi_optimization` and start its compose stack; the message contracts
(`events.detection`) are identical.
