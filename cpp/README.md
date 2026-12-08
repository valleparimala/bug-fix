# sentinel_edge (C++ migration of the inference worker)

Branch: `cpp-on-pi-optimization`. Phase plan and standards: [docs/MIGRATION_PHASES.md](docs/MIGRATION_PHASES.md).

## Build and test (Docker, no local compiler needed)

**Linux / macOS** (bash). `dev.ps1` is the Windows twin and cannot run in bash (it fails with
"Permission denied" / syntax errors), so use `dev.sh`:
```bash
cpp/scripts/dev.sh image        # once: build the Ubuntu 24.04 toolchain image
cpp/scripts/dev.sh tools-image  # once: build the Paddle tooling image (export + test-data generators only)
cpp/scripts/dev.sh export       # Paddle weights (cpp/weights) -> cpp/models/*.onnx, needed by the ModelParity tests
cpp/scripts/dev.sh test         # build with -Werror and run all tests
cpp/scripts/dev.sh sanitize     # same under AddressSanitizer + UBSan (leaks, overflows, UB)
cpp/scripts/dev.sh tsan | rknn | tidy | format
```

**Windows** (PowerShell), from `cpp\scripts`: the same tasks as `.\dev.ps1 <task>`.

Prerequisites per OS, Apple Silicon notes, running the stack and troubleshooting:
**[docs/BUILDING.md](docs/BUILDING.md)**.

`export`, `golden`, `golden-infer` and `golden-e2e` run in the `sentinel-cpp-tools` image
(`cpp/tools/Dockerfile`: Python, Paddle, numpy, supervision). The golden file is produced by executing the original functions
from `cpp/tests/golden/reference/demo_paddle.py (the former Python worker)`, so C++ results are compared with Python's, not with
hand-written expectations.

## Layout
| Path | Phase | Contents |
|---|---|---|
| `src/core` | 1 | `AppConfig` (env-driven, validated) |
| `src/vision` | 1, 3 | box IoU, percent conversion; NMS, Hungarian assignment, Kalman filter, ByteTrack |
| `src/alpr` | 1-2 | plate text rules, plate selector, plate voter, vehicle registry (stable IDs) |
| `src/events` | 2 | publish gate |
| `src/infer` | 4 | inference backend interface + OpenVINO, detector engine, OCR engine |
| `tests` | all | GoogleTest + golden replay |
