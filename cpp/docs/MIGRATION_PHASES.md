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
| 3 | Vision: NMS + size gate, Hungarian assignment, Kalman filter, ByteTrack | `with_nms`, `matching.linear_assignment`, `sv.ByteTrack` (supervision 0.22.0) | identical tracks on 40 scenarios / 4,221 frames; 11/11 mutants caught | done |
| 4 | Inference backend interface (OpenVINO); model export Paddle -> ONNX; detector preprocess + C++ multi-class NMS; OCR preprocess + CTC decode | `PaddleDetectionEngine`, PaddleOCR rec | 8 real frames: 100 vehicle boxes + 32 plate-detector crops identical to Paddle (0 px, conf diff 2e-6); 8/8 plate strings equal; 10/10 mutants caught | done |
| 5a | AlprPipeline: per-frame detect -> track -> ids -> plate -> OCR -> vote -> publish decision, event JSON | `callback`, `process_cascaded_alpr` | 140 real worker callbacks (2 cameras, GC, plates locked): publish decisions, event contents and full internal state identical; 12/12 non-equivalent mutants caught | done |
| 5b | Messaging + worker main (AMQP consume/publish, shutdown, reconnect), TSan | `start_worker` | C++ worker replaces Python in compose, same events | next |
| 6 | Ingest: sub-stream, HW decode, motion gate, bounded queues, MQTT | brief architecture | CPU/memory budget met; 24 h soak | |
| 7 | RKNN backend, arm64 image, shadow mode, cut-over | | zero regressions in shadow period | |

## Deliberate deviations from Python (documented, tested)
- Class vote tie-break: Python uses `max(set(buf), key=buf.count)`, whose tie order depends on
  hash randomization. C++ picks the highest count, ties to the earliest entry in the buffer.
- OCR text cleaning keeps ASCII letters/digits only (Python `str.isalnum` also accepts non-ASCII
  letters, which can never match the Indian plate pattern anyway).
- `.env` file loading is not reimplemented; Docker `env_file` already provides environment.
- Extra validation in `AppConfig` (ranges) that Python did not have.
- ByteTrack: new-track ids within one frame are assigned in ascending detection order (Python
  iterates a `set`, whose order is an implementation detail). Track-id counters are shared across
  trackers through one `TrackIdSource`, as in supervision where they are class-level globals.
- ByteTrack arithmetic is double precision with detection boxes rounded to float32 on entry;
  supervision mixes float32/float64 in a few places. No difference was observed on the golden set.
- Hungarian assignment may break exact cost ties differently from scipy (not observed).

## Phase 4 findings worth knowing
- The exported detectors keep their NMS inside the ONNX graph, ending in a `Squeeze` whose rank
  depends on the detection count; OpenVINO's CPU plugin refuses it (fails at opset 11 and 14, with
  or without fixed input shapes). Fix: the export cuts the graph before NMS (boxes `[1,N,4]`,
  scores `[1,C,N]`) and `vision/MulticlassNms` does the NMS (iou 0.7, score 0.01, 1000/class,
  top 300 - read from the graph and asserted by the export script). NPUs (RKNN) cannot run NMS
  either, so this is also the right shape for Phase 7.
- Paddle's native NMS lists survivors grouped by class (ascending), best score first inside a
  class - not globally by score. C++ reproduces that order; the first parity run failed on it.
- Under AddressSanitizer OpenVINO cannot run (TBB `dlopen`s with RTLD_DEEPBIND). Sanitizer runs
  therefore exclude the three `ModelParity` tests; the engines' own code is covered under ASan by
  fake-model tests (`test_engines_fake.cpp`).
- **The Python worker has a hidden fragility**: importing `paddle` before `cv2` breaks a native
  zlib and crashes (segfault / `zlib.error`). It works only because `demo_paddle.py` imports
  `cv2` first. The C++ worker has no such dependency.
- Models and weights are private and not in git (`cpp/models/*.onnx` is git-ignored). Regenerate with
  `dev.ps1 export`. CI cannot run the model parity tests; they skip there.

## CI
`.github/workflows/cpp-build.yml` builds and runs the tests on `ubuntu-24.04` (build purpose
only). Sanitizer, clang-tidy and golden regeneration stay local (`cpp/scripts/dev.ps1`).
