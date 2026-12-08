# What changed on 26-27 Oct 2026, and how to build it (Windows, Linux, macOS)

Branch: `cpp-on-pi-optimization`. Audience: the team testing the C++ edge service.
Commits are listed oldest first. Starting point: the teammate's report that `cpp/scripts/dev.ps1` gave
`Permission denied` on Linux, and that `export` failed with `cannot reshape array of size 17 into shape (1,1,1,1)`.

## 1. Changes, commit by commit

| Commit | Time | What changed | Why it matters |
|---|---|---|---|
| `f581241` | 26 Oct 17:10 | SOLID refactor: the pipeline is split into `VehicleTracker`, `PlateReader`, `VehicleRegistry`; `EdgeService` is split into `CameraReader` and `EventPublisher`; small interfaces (`IFrameAnalyzer`, `IEventSink`, `ICameraDirectory`); a `BackendRegistry` for inference backends | New backends and outputs plug in without touching the pipeline; tests use fakes |
| `3e75730` | 26 Oct 17:10 | `export_models.sh` no longer dies on a malformed constant in the Stage 1 model; it checks the weights against `weights/CHECKSUMS.sha256` and prints diagnostics | Fixes the `cannot reshape array of size 17` export failure |
| `4f37652` | 26 Oct 17:17 | `dev.sh` added, the Linux/macOS twin of `dev.ps1` | `dev.ps1` is PowerShell; running it from bash gave `Permission denied` |
| `de7b950`, `0ae8a83` | 26 Oct 17:17 | READMEs: build instructions for Linux and Windows; fixed a wrong Windows path | Docs |
| `c157a27` | 26 Oct 17:20 | `dev.sh` supports Linux and macOS (Apple Silicon runs the images as `linux/amd64`); new `cpp/docs/BUILDING.md` | macOS and Linux users can build with one command |
| `c14b445` | 26 Oct 17:24 | Every shell script marked executable; `dev.sh golden-e2e-pi` added | Removes the second `Permission denied` |
| `983d618` | 26 Oct 18:03 | The `[STATS]` log line showed `in=0.0fps` for the edge service; now counts frames in and processed | Correct live numbers when debugging |
| `240eb43` | 26 Oct 23:51 | Braces around every `if`/`else`/loop body | MISRA C++:2023 rule 9.3.1 |
| `b6a161a` | 27 Oct 00:33 | MISRA-oriented static-analysis fixes: 357 findings down to 0 under our profile (typed output instead of `snprintf`, no const-removing casts, no pointer-arithmetic where avoidable, no using-directives, one signal module, over-complex functions split) | Safer code, behaviour unchanged (all tests, sanitizers pass) |
| `296a521` | 27 Oct 00:33 | `dev.sh sca` / `dev.ps1 sca` task, `.clang-tidy-misra`, `forbidden_constructs.sh`, `docs/MISRA_DEVIATIONS.md` | Repeatable static analysis; every accepted exception is written down. **This is not a MISRA compliance claim**: no licensed checker has been run |
| `5030d59` | 27 Oct 00:36 | Added the team skill `.claude/skills/nvr-frame-processing` | The rules every change must follow (SOLID, RAII, MISRA, the 4-stage pipeline) |
| `1830b35` | 27 Oct 00:45 | `EDGE_HWACCEL=auto` added (cuda, vaapi, qsv, then software; later `11ca658` made software the default); the motion gate reuses its scratch images instead of allocating five per frame | Follows the skill's hardware-decode rule; less per-frame allocation |
| `4c506f5` | 27 Oct 09:31 | Hardware frames are copied from the GPU only when delivered (about 5 a second, not 30); new `infra/docker/docker-compose.gpu.yml` | Opt-in NVIDIA GPU decode for the edge service |
| `11ca658` | 27 Oct | The edge service publishes the dashboard live view (`frames.full.*`, `EDGE_PREVIEW_FPS`, default 2); software decode is the default; `off`/`false`/`none` mean software | One language on the video path; no second decode |
| `d8b784a` | 27 Oct | Go ingestion service removed (`cmd/ingestion`, `internal/ingestion`); compose files and docs updated | Every camera is pulled and decoded once, by the C++ edge service |
| `f5e778c`, reverted by `abdc453` | 28 Oct | A live view at its own rate (10 fps, 640 px) was added and then rolled back because the dashboard lagged on the test machine; the live view is back to `EDGE_PREVIEW_FPS=2` | Rolled back; the cause of the lag is still being investigated |
| (28 Oct, re-applied) | 28 Oct | The live view at its own rate is back, at 720p: `EDGE_PREVIEW_FPS=10`, `EDGE_PREVIEW_WIDTH=1280`, quality 80. Measured on `car2.mp4`: 10.0 fps, 100 ms between pictures, 6 ms from capture to the broker. An A/B run showed the AI frame drops on the test laptop come from CPU sharing, not from the preview (54 dropped with it off, 50 with it on) | Smooth dashboard feed like the Go ingestion, from one decode |

### Measured results (RTX 5050 laptop, Docker, one 1080p 30 fps camera, CPU inference)
* Decoding alone: NVDEC used 0.79 s of CPU against 5.1 s per minute of video.
* Whole edge service (repeated runs): 1 camera about 160% of a core with cuda vs about 170% software; 3 cameras
  about 300% vs about 335%. A saving of about 10%: the detector, not the decoder, uses most of the CPU. An earlier
  single run that showed the opposite could not be reproduced.
* Static analysis: 164 tests pass (166 with the new frame-source tests), RKNN-fake build 172 tests, ThreadSanitizer 64/64.
  Under AddressSanitizer the 5 `ModelParity` tests cannot load OpenVINO and are skipped by design.

### Not verified yet
Live RTSP cameras, Intel N100 VAAPI/QSV decode, RK3588 NPU, a 24-hour soak, real plate footage.

## 2. Build with Docker

Install only Git and Docker (Docker Desktop on Windows/macOS, Docker Engine on Linux). Then:

```bash
git clone <repo> && cd EDGE-SENTINEL-AI
git checkout cpp-on-pi-optimization
# put the model weights in cpp/weights/stage1_vehicle and cpp/weights/stage2_plate (see cpp/docs/BUILDING.md)
```

### Windows (PowerShell, Docker Desktop with WSL2)
```powershell
cd cpp\scripts
.\dev.ps1 image          # build the C++ toolchain image (once)
.\dev.ps1 tools-image    # build the Python/Paddle image used only to convert the models (once)
.\dev.ps1 export         # weights -> cpp\models\*.onnx
.\dev.ps1 test           # build with -Werror and run all tests
.\dev.ps1 sca            # static analysis
```

### Linux (x86_64 or ARM64) and macOS (Intel or Apple Silicon)
```bash
# Linux only, once: let your user run Docker without sudo, then log out and in
sudo usermod -aG docker "$USER"

cpp/scripts/dev.sh image
cpp/scripts/dev.sh tools-image
cpp/scripts/dev.sh export
cpp/scripts/dev.sh test
cpp/scripts/dev.sh sca
```
Apple Silicon and other ARM hosts run the images as `linux/amd64` under emulation: correct but slower, and `tsan` is not available there.
If you get `Permission denied` on `dev.sh`: `chmod +x cpp/scripts/dev.sh`. Never run `dev.ps1` from bash.

### Plain `docker` commands (identical on every OS; no helper script)
```bash
docker build -t sentinel-cpp-dev   -f cpp/docker/Dockerfile.dev cpp
docker build -t sentinel-cpp-tools -f cpp/tools/Dockerfile cpp/tools

# build and test (Linux/macOS shell; in PowerShell use ${PWD}, in cmd use %cd%)
docker run --rm -v "$PWD:/src" -v sentinel-cpp-build:/build -w /src/cpp sentinel-cpp-dev bash -ec \
  'cmake -S . -B /build/release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /build/release && ctest --test-dir /build/release --output-on-failure'
```
On Windows with Git Bash, set `MSYS_NO_PATHCONV=1` before the `docker run` or it rewrites `/src` into a Windows path.

### Build the service image and run the stack
```bash
docker build -f cpp/docker/Dockerfile.edge -t sentinel-edge cpp                   # x86_64
docker buildx build --platform linux/arm64 -f cpp/docker/Dockerfile.edge.arm64 \
  -t sentinel-edge:arm64 --load cpp                                               # RK3588 / Raspberry Pi class

docker compose -f infra/docker/docker-compose.yml up -d                           # whole stack, CPU decode
```
Dashboard: http://localhost:5173. Add cameras there (RTSP/ONVIF) or set `SENTINEL_CAMERAS` on the `edge` service.
`LOG_LEVEL=debug` on `edge` shows per-frame detail; `docker logs -f sentinel-ai-edge`.

### Optional: NVIDIA GPU decode
Needs an NVIDIA driver and the NVIDIA Container Toolkit (Docker Desktop on Windows: WSL2 plus the driver).
```bash
docker compose -f infra/docker/docker-compose.yml -f infra/docker/docker-compose.gpu.yml up -d
docker logs sentinel-ai-edge | grep "hardware decoding enabled"     # expect: cuda
```
Measured saving: about 10% of total CPU (see above); software decode stays the default because it needs no GPU driver.

### Troubleshooting quick list
| Symptom | Fix |
|---|---|
| `Permission denied` on `dev.ps1` in bash | use `dev.sh` |
| `Permission denied` on `dev.sh` | `chmod +x cpp/scripts/dev.sh` |
| `permission denied ... Docker daemon` (Linux) | add your user to the `docker` group, log in again |
| `the Docker daemon is not running` | start Docker Desktop / `sudo systemctl start docker` |
| `export` reports a checksum mismatch or a malformed model | re-download both weight sets; see `cpp/docs/BUILDING.md` |
| OCR reads nothing after a Windows checkout | CRLF in `models/en_dict.txt`; `.gitattributes` keeps it LF, re-checkout |

More detail: `cpp/docs/BUILDING.md`, `cpp/docs/DESIGN.md`, `cpp/docs/MISRA_DEVIATIONS.md`, `cpp/docs/CUTOVER.md`.
