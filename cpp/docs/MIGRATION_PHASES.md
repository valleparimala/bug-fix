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
| 5b | Messaging + worker main: RabbitMQ transport (confirms, reconnect, graceful stop), `sentinel_worker` app, worker image + compose override, TSan | `start_worker`, `callback` message part | C++ worker runs in the real compose stack in place of Python; events reach the Go archiver/DB; memory 284 vs 746 MiB, ~1.8x throughput (see below); 83 tests, ASan 79, TSan 23 | done |
| 6 | Edge service: libav ingestion (optional HW decode), motion gate, bounded drop-oldest queues, camera directory via the Go API, RabbitMQ + MQTT sinks | brief architecture | runs in the real stack: real-time at 5 fps, ~350 MiB; gate skips 65% of frames on an idle-then-traffic clip; 119 tests, ASan 115, TSan 59 clean | done (HW decode unverified, no soak) |
| 7 | RKNN backend (`IInferenceModel` + `INFERENCE_BACKEND`), arm64 image, AI sub-stream selection, shadow-mode tooling, cut-over checklist | backend interface, `docs/CUTOVER.md` | 129 tests (134 with RKNN on a runtime test double); arm64 image builds and passes 137 tests under emulation, links the real librknnrt; mutants caught; ASan clean (ModelParity excluded). **Not yet verified:** RKNN conversion accuracy, NPU on a real RK3588, N100 HW decode, 24 h soak, real-footage shadow run | code done, hardware validation open |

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

## Phase 5b measured result (this laptop, CPU only, 1 camera, same video, 4 threads, 5 min each)
| | Python worker | C++ worker |
|---|---|---|
| Memory (docker stats) | 746 MiB | 284 MiB (-62%) |
| Peak RSS | 959 MB | 368 MB |
| CPU | ~400% | ~300-380% |
| Frame backlog growth | ~160 / min | ~45 / min (about 1.8x frames processed) |
| Start-up | > 1 min (OCR download at first start) | ~4 s |
| Image size | 2.22 GB | 788 MB |

Single run each, not a benchmark suite: the numbers show direction and rough size. Both workers
still cannot keep up with a 5 fps 720p feed on this CPU: the remaining gains are the Phase 6 items
(sub-stream, motion gate, hardware decode). Run it yourself: `docker compose -f docker-compose.yml
-f docker-compose.cpp.yml up -d` in infra/docker (after `dev.ps1 image` and `dev.ps1 export`).

## Phase 6 measured results (same laptop, CPU only, 1 camera, same video, 4 threads)

**AI path, 6 minutes, busy traffic video (5 fps target):**

| | Python worker | C++ worker (Phase 5) | C++ edge service (Phase 6) |
|---|---|---|---|
| Frames come from | Go ingestion via RabbitMQ (JPEG + base64) | same | read and decoded in-process (libav) |
| Process memory | 746 MiB | 284 MiB | ~350 MiB, includes ingestion + decoding |
| Plus Go ingestion + broker buffering | ~365 + ~190 MiB | same | not needed for the AI path |
| CPU of the worker | ~400% (saturated) | 300-380% (saturated) | ~190% average (135-280%) |
| Keeps up with 5 fps | no (backlog +160 frames/min) | no (backlog +45/min) | **yes: 1,793 of 1,799 frames processed, 5 dropped at start-up** |

**Motion gate, 40 s clip (20 s frozen scene, then traffic), gate on vs off:**

| | Gate on | Gate off |
|---|---|---|
| Frames read | 303 | 302 |
| Sent to inference | 105 (65% skipped) | 302 |
| Dropped from the full queue | 0 | 71 |
| CPU while the scene is frozen | 0-4% | ~350% |

The busy-crossroads clip itself rarely triggers the gate (gated=0 over 6 minutes): savings appear on
idle scenes, which is exactly what real cameras have most of the day. MQTT output was verified against a
real Mosquitto broker (topic `sentinel/<camera_id>/events`, JSON without the frame image).
Run: `docker compose -f docker-compose.yml -f docker-compose.edge.yml up -d` (add `-f docker-compose.mqtt.yml`
for MQTT) in infra/docker, after `dev.ps1 image` and `dev.ps1 export`.

## Phase 6 findings and honest gaps
- Hardware decoding (`EDGE_HWACCEL=vaapi|qsv|...`) is implemented with automatic software fallback, but
  this laptop/container has no GPU video device, so only the fallback path was exercised. It must be
  validated on the real N100 (QSV/VAAPI) and RK3588 (RKMPP needs a Rockchip FFmpeg build).
- Sub-stream: the edge service reads whatever URL the `cameras` table holds. The Go ONVIF helper still
  rewrites sub-stream URLs to the main stream (`subtype=0`); that one-line Go change (use the sub-stream
  for AI) is outside the C++ tree and still to be made.
- The main-stream recorder from the brief is not built; clips are still compiled by the Go archiver from
  event frames. The Go ingestion keeps running for the dashboard live grid only.
- Only ~7 minutes of continuous running were observed (memory flat); a 24 h soak is still to do.
- Mutation testing found two weak tests, one real bug (an interrupted source still returned its pending
  frame) and a redundant blur in the motion gate (removed).

## Phase 5b findings
- rabbitmq-c reports an empty vhost for `amqp://host/`; pika (Python) maps it to "/". Handled in
  `effective_vhost` (caught by running the real stack, not by unit tests alone).
- Delivery semantics differ on purpose: a broker failure while publishing leaves the message
  un-acked so it is redelivered after reconnect (Python acked and lost it). Malformed messages are
  acked and dropped, as before.
- `amqps://` (TLS) is not supported yet.
- The system OpenCV image-codec module pulls in libgdal, which inflates the runtime image and shows
  up in ThreadSanitizer. Decoding JPEG directly with libjpeg-turbo is a planned slimming step.
- ThreadSanitizer needs ASLR off on this WSL2 kernel (`dev.ps1 tsan` does it) and suppresses two
  third-party libraries only (`tsan.supp`: libgdal, libtbb). Our own code is not suppressed.

## CI
`.github/workflows/cpp-build.yml` builds and runs the tests on `ubuntu-24.04` (build purpose
only). Sanitizer, clang-tidy and golden regeneration stay local (`cpp/scripts/dev.ps1`).
