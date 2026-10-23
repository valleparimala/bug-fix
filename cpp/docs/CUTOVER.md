# Cut-over checklist: Python worker -> C++ edge service

Python is **not** removed until every box below is ticked on real hardware with real footage.
Nothing in this repository deletes it automatically.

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
| RK3588: build | `docker build -f cpp/docker/Dockerfile.edge.arm64 ...` or native `-DSENTINEL_WITH_RKNN=ON -DSENTINEL_WITH_OPENVINO=OFF` | [ ] |
| RK3588: models | `python cpp/scripts/export_rknn.py` -> `cpp/models/*.rknn`; INT8 needs a calibration set of real frames | [ ] |
| RK3588: accuracy | RKNN vs ONNX comparison in `rknn_report.json`, then step 1 above on the board | [ ] |
| 24 h soak | `docker stats` / `/proc/<pid>/status` RSS every 5 min: flat memory, no restarts, queue drops stay near 0 | [ ] |

## 3. Switch over

1. `docker compose -f infra/docker/docker-compose.yml -f infra/docker/docker-compose.edge.yml up -d`
   (edge service replaces ingestion AI path + Python worker; archiver / API / dashboard unchanged).
2. Watch the archiver for events for a day next to the Python stack (shadow period).
3. Only then, on explicit approval: remove `internal/inference/*.py`, the Python image and compose entries
   in a separate commit (easy to revert), and make the C++ images the defaults.

## 4. Rollback

Keep the Python image tag until the soak is done. Rollback = start the Python compose profile again;
the message contracts (`events.detection`) are identical.
