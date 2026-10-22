# Sentinel AI: Python -> C++ migration phases

Source of truth for behaviour: `internal/inference/demo_paddle.py` (Python reference worker).
Each phase must build, pass its tests (including parity against Python output) and pass the
sanitizer build before the next phase starts. The Python worker stays untouched until cut-over.

## Standards applied to every phase
- C++17, RAII only: no owning raw pointers, no `new`/`delete`, no `malloc`; containers and
  `std::unique_ptr` own memory. Rule of zero where possible.
- `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`; clang-format; clang-tidy clean.
- Tests run normally and under AddressSanitizer + UBSan (`dev.ps1 sanitize`); ThreadSanitizer is
  added when threads appear (Phase 5).
- Config by environment variable with the same names as the Python worker.
- Behaviour parity is proven with golden vectors produced by the *Python code itself*
  (`tests/golden/gen_golden.py`), not hand-written expectations.
- Build runs in Docker (`docker/Dockerfile.dev`, Ubuntu 24.04) so it matches the Linux targets.

## Phases
| # | Scope | Python source | Exit criteria | Status |
|---|---|---|---|---|
| 0 | Golden reference from Python | whole worker | `golden.json` generated from Python functions | done |
| 1 | Skeleton, `Config`, `Geometry`, `PlateText` | `AppConfig`, `bbox_iou`, `to_percentage`, `sanitize_plate_text`, plate regex | builds warning-free, parity tests + ASan/UBSan pass | done |
| 2 | ALPR logic: `PlateSelector`, `PlateVoter`, `VehicleRegistry` (stable IDs), `EventGate` | `choose_plate_candidate`, `get_smoothed_plate`, `get_stable_vehicle_id`, publish gate | parity on randomized + scripted scenarios | done |
| 3 | Vision: NMS + size gate, ByteTrack | supervision NMS / ByteTrack | tracks match Python on golden clips within agreed tolerance | next |
| 4 | Inference backend interface; model export (Paddle -> ONNX -> OpenVINO); preprocess/decode; OCR CTC | `PaddleDetectionEngine`, PaddleOCR | boxes IoU >= 0.9 and plate strings equal on golden clips | |
| 5 | Messaging + worker main (AMQP consume/publish, shutdown, reconnect), TSan | `callback`, `start_worker` | C++ worker replaces Python in compose, same events | |
| 6 | Ingest: sub-stream, HW decode, motion gate, bounded queues, MQTT | brief architecture | CPU/memory budget met; 24 h soak | |
| 7 | RKNN backend, arm64 image, shadow mode, cut-over | | zero regressions in shadow period | |

## Deliberate deviations from Python (documented, tested)
- Class vote tie-break: Python uses `max(set(buf), key=buf.count)`, whose tie order depends on
  hash randomization. C++ picks the highest count, ties to the earliest entry in the buffer.
- OCR text cleaning keeps ASCII letters/digits only (Python `str.isalnum` also accepts non-ASCII
  letters, which can never match the Indian plate pattern anyway).
- `.env` file loading is not reimplemented; Docker `env_file` already provides environment.
- Extra validation in `AppConfig` (ranges) that Python did not have.
