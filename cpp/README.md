# sentinel_edge (C++ migration of the inference worker)

Branch: `cpp-on-pi-optimization`. Phase plan and standards: [docs/MIGRATION_PHASES.md](docs/MIGRATION_PHASES.md).

## Build and test (Docker, no local compiler needed)
```powershell
cd cpp\scripts
.\dev.ps1 image      # once: build the Ubuntu 24.04 toolchain image
.\dev.ps1 golden     # regenerate tests/golden/golden.json from the Python reference
.\dev.ps1 export     # Paddle weights -> cpp/models/*.onnx (needed by the ModelParity tests)
.\dev.ps1 golden-infer  # regenerate image fixtures + golden_infer.json from Paddle / PaddleOCR
.\dev.ps1 test       # build with -Werror and run all tests
.\dev.ps1 sanitize   # same under AddressSanitizer + UBSan (leaks, overflows, UB)
.\dev.ps1 tidy       # clang-tidy
.\dev.ps1 format     # clang-format check
```
`golden` needs the `sentinel-ai-inference` image from the main compose build (it has Python,
numpy and pydantic-settings). The golden file is produced by executing the original functions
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
