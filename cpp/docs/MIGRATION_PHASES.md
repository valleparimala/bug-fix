# Sentinel AI: Python -> C++ migration phases

Source of truth for behaviour: the original Python worker, frozen in `cpp/tests/golden/reference/demo_paddle.py` (the `pi_optimization` version).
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
- Hardware decoding: `EDGE_HWACCEL=auto` tries cuda, vaapi, qsv and falls back to software (the default is software);
  a name (`vaapi`, `qsv`, `cuda`, ...) forces one device, empty forces software. NVIDIA NVDEC is verified on
  an RTX 5050 laptop (Docker `--gpus all`, `NVIDIA_DRIVER_CAPABILITIES=compute,video,utility`): about 85%
  less CPU time decoding alone (0.79 s vs 5.1 s per minute of 1080p H.264). In the full service (CPU inference,
  1080p30 cameras) it saved about 10%: ~160% vs ~170% of a core with one camera, ~300% vs ~335% with three.
  An earlier single run that showed the opposite was not reproducible. Software stays the default (no driver
  needed); enable `auto`/`cuda` where a supported GPU exists. VAAPI/QSV (N100) and RK3588 (RKMPP
  needs a Rockchip FFmpeg build) still need the real hardware.
- Sub-stream: the edge service reads whatever URL the `cameras` table holds. The Go ONVIF helper still
  rewrites sub-stream URLs to the main stream (`subtype=0`); that one-line Go change (use the sub-stream
  for AI) is outside the C++ tree and still to be made.
- The main-stream recorder from the brief is not built; clips are still compiled by the Go archiver from
  event frames. (Superseded: the Go ingestion was removed on 27 Oct 2026; the edge service now publishes the
  dashboard live view itself, EDGE_PREVIEW_FPS.)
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
`.github/workflows/pr-check.yml` gates pull requests to `main` (build, tests, sanitizers, clang-tidy,
cppcheck, coverage, Windows core build; see BUILDING.md section 5). Golden regeneration stays local.

## Sync with `pi_optimization` (branch `cpp-on-pi-optimization`)

The C++ branch is based on `origin/pi_optimization` (the team's current Python worker), not on `main`.
That branch changes `demo_paddle.py` substantially; every behaviour was ported and checked against the
real Python (same method as before: golden vectors from the original functions, plus the full worker
callback replayed end to end).

| pi_optimization feature | C++ | Verified by |
|---|---|---|
| Layout-aware plate correction `normalize_plate` (O/0, I/1 ... per slot, trims stray characters, BH series, state-code check, `PLATE_REGEX`, `PLATE_EDIT_PENALTY`) | `alpr/PlateText` `PlateRules` | 1,600 random reads under 10 configurations |
| Weighted votes, `PLATE_MIN_AGREEING_READS`, `PLATE_RELOCK_RATIO`, re-verification after a stitch | `alpr/PlateVoter` | 320 op sequences under 8 configurations |
| Stitch gates `STITCH_EXCLUDE_LIVE`, `STITCH_MIN_SCORE`, split of a stitched track whose plate disagrees | `alpr/VehicleRegistry` | 120 multi-vehicle scenarios, 5 configs, ~13k observations, 14+ splits |
| OCR budget (`OCR_EVERY_N_FRAMES`, `OCR_AFTER_LOCK_EVERY_N`, `OCR_MAX_READS_PER_TRACK`, crop size and Laplacian sharpness gates) | `alpr/OcrBudget`, `pipeline/AlprPipeline` | same scenarios; gates through the e2e run |
| Frame budget before decode (`MAX_FRAME_LAG_SEC`, `DETECT_EVERY_N_FRAMES`, `TARGET_FPS`) | `pipeline/FrameBudget`, used by `worker/Worker` | 5 configs x 80 frames; Worker tests; 70 drops in the e2e run |
| `[STATS]` log line (rates, drops, skips, stage timings) | `pipeline/PipelineStats` | unit tests |
| `STAGE1/2_TARGET_SIZE`, `OCR_CPU_THREADS`, new defaults (`MIN_BOX 20`, `MIN_PLATE_PCT 1`) | `core/Config`, `infer/ModelSet` | config defaults compared with the Python `AppConfig` |

End to end, the C++ pipeline reproduces the real Python worker callback on 140 frames of two cameras,
twice: with default settings and with the `.env.example` values plus every new feature switched on
(`scripts/golden_e2e_pi.ps1`): publish decisions, event contents, vehicle states, vote tables and tracker
ownership all match.

Notes:
- Python's `max(set(...), key=count)` breaks exact class-vote ties by hash order (it changes with
  `PYTHONHASHSEED`), so no port can reproduce it; the golden scenarios avoid exact ties, the C++ keeps the
  first-seen class.
- `PipelineStats` starts its first window at the first frame; the frame budget lives in the Worker (the
  edge service has its own `EDGE_TARGET_FPS`, motion gate and drop-oldest queue).
- `models/en_dict.txt` must keep LF line endings (`cpp/.gitattributes`): with CRLF every OCR character
  gets a stray `\r` and recognition silently fails.

## RKNN conversion result (RK3588 target, float16, PC simulator vs ONNX)

`scripts/export_rknn.py` (run by `scripts/rknn_convert_in_container.sh`) converts the three models with
rknn-toolkit2 2.3.0 and compares the RKNN *simulator* with ONNX Runtime on the same real inputs
(`models/rknn_report.json`):

| Model | Size | Result |
|---|---|---|
| stage1_vehicle | 17.9 MB | all confident cells match (56/56, 33/33, 48/48); max score difference 0.004; max box difference 8.7 px on the 640x640 input |
| stage2_plate | 17.7 MB | max score difference 0.0015, box difference up to 3.6 px; **no cell was above the confidence threshold in the fixtures, so detections were not exercised** |
| ocr_rec | 5.1 MB | argmax agreement 100% on 3 fixtures and 97.5% on 1 (one time-step of 40 differs); max abs difference 0.11 |

Read this honestly: it shows the conversion is sound and float16 stays close to FP32, not that the NPU
behaves the same. The simulator is not the chip: accuracy on the RK3588 itself, INT8 quantisation (needs a
calibration set of real frames) and the plate detector on plate-rich images are still to be checked on a
board. The `.rknn` files derive from the private weights and are git-ignored.

## Logging for live debugging

All logs are one JSON object per line on stderr (same shape as the Go services' slog output), with
millisecond UTC timestamps and searchable fields (`camera`, `vehicle`, `track`, `plate`, ...).
`LOG_LEVEL=debug|info|warn|error` (default `info`) selects the detail; `debug` costs nothing when off
(messages are only built when the level is enabled).

| Level | What you see |
|---|---|
| info | startup (service, backends compiled in, full configuration), every model load (file, backend, threads, load ms), camera connect / stop / reconnect, `plate locked` / `relocked` / `re-confirmed`, `track split`, periodic `[STATS]` and `stats:` lines (rates, drops, skips, stage timings) |
| warn | undecodable frames, malformed messages, OCR failures (with a running count), RabbitMQ reconnects |
| error | camera source errors, inference failures, undelivered events, fatal start-up errors (each tagged with the camera) |
| debug | `track stitched`, every frame (`raw_detections`, `tracked`, `active_vehicles`, `publish`), new vehicles, each OCR read / rejection (text, plate, confidence, edits, sharpness), frames dropped by the budget, each published event |

Camera and broker URLs are logged through `redact_url` (`rtsp://***@host/...`): credentials never reach the
logs, including libav error messages.

## Python removal

The Python worker (`internal/inference/`) was removed in one separate commit at the end of the
migration. `origin/pi_optimization` keeps the full Python implementation, so it stays available as the
fallback and as the reference for the golden tests (`cpp/tests/golden/gen_*.py` read `demo_paddle.py`
from that branch; the recorded vectors in `golden*.json` are committed and do not need it to run).

## Re-measurement on the final build (branch `cpp-on-pi-optimization`)

Same laptop (CPU only, 4 threads), same busy-traffic video (`india_crossroads_test.mp4`, one camera, 5 fps
sampling), the branch's own `.env.example` settings (lower detection thresholds than the old defaults), 1 min
warm-up then 5 min of `docker stats`. The Python worker is the `pi_optimization` version
(`cpp/tests/golden/reference/demo_paddle.py`), run from its tooling image. One run per setup.

| Setup | Memory avg (peak) | CPU avg | Keeps up with 5 fps? |
|---|---|---|---|
| Python worker (pi_optimization) | 1,088 MiB (1,091), still growing | 396% | No: queue backlog 1,148 frames after 6 min |
| C++ queue worker (`sentinel_worker`) | 312 MiB (312) | 291% | No, but slower: backlog 341 frames |
| C++ edge service (`sentinel_edge`) | 379 MiB (397) | 336% | Almost: 1,659 of 1,799 frames inferred, 132 dropped (7%) |

The Go ingestion next to each used ~365 MiB and 60-70% CPU in every setup (it is not part of the comparison).

* Memory: edge service -65%, queue worker -71% versus Python (Python also grew from 979 to 1,091 MiB during the run).
* CPU: edge service -15%, queue worker -27% versus Python, while processing more frames (edge ~4.6 fps vs
  Python 1.6-4 fps).
* The earlier measurement (Phase 6: ~190% CPU, 1,793 of 1,799 frames) used the old default thresholds
  (`CONF_VEHICLE 0.5`, `CONF_PLATE 0.2`); this branch's `.env.example` lowers them (0.4 / 0.15), which means more
  boxes to track and more plate / OCR work per frame. That is the likely cause of the higher CPU and the 7% drops;
  it was not isolated with a separate run.
* Caveats: laptop CPU, single run each, sampled with `docker stats`; the sample count of the queue-worker run is
  low (20). Re-measure on the target board. `OCR_EVERY_N_FRAMES`, `OCR_AFTER_LOCK_EVERY_N`, `TARGET_FPS` and
  the other budget settings (all off in `.env.example`) are the knobs to bring CPU down further.

## Live view rate (28 Oct 2026): tried and rolled back
The live view sits behind the AI throttle, so it delivers at most `EDGE_TARGET_FPS` (5) and by default 1.7 fps (a picture
every ~600 ms, measured on a screen recording), where the Go ingestion sent every frame. A change that delivered
preview frames at their own rate (default 10 fps, 640 px wide, `f5e778c`) was rolled back (`abdc453`) after the dashboard
lagged on the test machine; the cause has not been identified. The measurements from before the rollback: on the sample
video a setting of 10 delivered 10.0 fps with 100 ms gaps and 3 ms from capture to the broker.

Re-applied (28 Oct 2026) at 720p: `EDGE_PREVIEW_FPS=10`, `EDGE_PREVIEW_WIDTH=1280`. On `videos/car2.mp4` it delivered
10.0 fps with 100 ms gaps, 1280x720 pictures of about 184 KB, 6 ms from capture to the broker, `stream_lag_ms=0`.
Under the same CPU load the AI dropped 54 of 222 frames with the preview off and 50 with it on, so the preview is not
what costs AI frames; the drops came from two edge services sharing the laptop. Watch `dropped=` in the `stats:` line.
