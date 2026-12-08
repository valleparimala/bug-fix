# Building, testing and running on Linux, macOS and Windows

Everything (compiler, OpenVINO, OpenCV, ffmpeg, the Python tooling) runs **inside Docker**, so the only
things you install on the host are Git and Docker. The helper script has one entry point per OS family:

| Your machine | Run | Notes |
|---|---|---|
| Linux (x86_64 or ARM64) | `cpp/scripts/dev.sh <task>` | needs Docker Engine and permission to use it |
| macOS (Intel or Apple Silicon) | `cpp/scripts/dev.sh <task>` | needs Docker Desktop |
| Windows | `cpp\scripts\dev.ps1 <task>` (PowerShell) | needs Docker Desktop |

`dev.ps1` is PowerShell: running it from bash fails with `Permission denied`. `dev.sh` is bash: on Windows use the `.ps1`.

## 1. Prerequisites

**Linux**
```bash
sudo apt-get install -y git docker.io          # or Docker's own repository / docker-ce
sudo usermod -aG docker "$USER"                 # then log out and in: run docker without sudo
docker run --rm hello-world                     # must work without sudo
```

**macOS**: install [Docker Desktop](https://www.docker.com/products/docker-desktop/) (and Git: `xcode-select --install`
or `brew install git`), start it, and give it enough memory (Settings, Resources: 8 GB or more).
macOS ships bash 3.2; `dev.sh` works with it, nothing to install.

**Windows**: Docker Desktop (WSL2 backend) and Git. Use PowerShell for `dev.ps1`.

## 2. First run (all systems)

```bash
git clone <repo> && cd EDGE-SENTINEL-AI
git checkout cpp-on-pi-optimization

# model weights: download the release assets into cpp/weights/stage1_vehicle and cpp/weights/stage2_plate
# (model.pdmodel + model.pdiparams); `export` checks them against cpp/weights/CHECKSUMS.sha256.

cpp/scripts/dev.sh image         # once: C++ toolchain image (Ubuntu 24.04, OpenVINO, OpenCV, ffmpeg)
cpp/scripts/dev.sh tools-image   # once: Python/Paddle image, used only to convert models
cpp/scripts/dev.sh export        # weights -> cpp/models/*.onnx and en_dict.txt
cpp/scripts/dev.sh test          # build with -Werror and run every test
```
Windows: the same four tasks as `.\dev.ps1 image | tools-image | export | test` from `cpp\scripts`.

More tasks: `sanitize` (AddressSanitizer + UBSan), `tsan`, `rknn` (Rockchip backend on a test double), `tidy`,
`format` / `format-fix`, and `golden`, `golden-infer`, `golden-e2e` (regenerate the recorded test data).
Run the script without arguments to list them.

## 3. Run the stack with the C++ edge service

```bash
docker compose -f infra/docker/docker-compose.yml up -d
```
Add cameras in the dashboard (RTSP or ONVIF), or set `SENTINEL_CAMERAS` on the `edge` service. `LOG_LEVEL=debug`
on the `edge` service shows per-frame detail. The model files must exist first (`export`).

## 4. Platform notes

* **Apple Silicon and other ARM hosts.** The toolchain image bundles the x86_64 OpenVINO runtime and the
  recorded test data comes from x86, so `dev.sh` runs the images as `linux/amd64` under emulation
  (Docker Desktop: Rosetta / QEMU). It is exact but slower: expect the first `image` and `test` to take
  several times longer. Override with `SENTINEL_PLATFORM=linux/arm64` (OpenVINO is then not available) or
  `SENTINEL_PLATFORM=` (no flag). `tsan` is not available under emulation; run it on x86 Linux or leave it to CI.
* **Building for an ARM64 board** (Rockchip RK3588, Raspberry Pi class): `docker buildx build --platform
  linux/arm64 -f cpp/docker/Dockerfile.edge.arm64 -t sentinel-edge:arm64 --load cpp`. This works from any host.
  It compiles only the production binary; the tests are not built for the device. The ARM configuration
  is tested on developer machines with `dev.sh rknn` (Windows: `dev.ps1 rknn`) and in CI. To also build
  and run the tests inside this image, add `--build-arg RUN_TESTS=ON`.
* **Files written by containers.** The containers run as root; `dev.sh` hands anything it writes into the repo
  (models, test data, formatted sources) back to your user. On Windows the question does not arise.
* **Line endings.** `.gitattributes` keeps `*.sh`, Dockerfiles and `models/en_dict.txt` as LF even on a Windows
  checkout. With CRLF the OCR dictionary silently breaks every plate read.

## 5. CI and releases

* **Pull requests to `main` or `cpp-migration`** (the working base until it is merged into `main`) run
  `.github/workflows/pr-check.yml`. Every C++ job runs the same `dev.sh`
  task you run locally, inside the same toolchain image: `format`, `test`, `rknn`, `sanitize`, `tsan`,
  `tidy`, `sca`, `cppcheck`, `misra`, `coverage`; plus Go (`go vet`, `go test -race`), a build of the
  release image and a Windows job. To reproduce a failure, run the job's task, e.g. `dev.sh cppcheck`
  (reports land in `cpp/reports`, git-ignored).
* **Actions minutes.** The C++ jobs run only when `cpp/`, `.github/`, `sonar-project.properties` or
  `.env.example` changed, and Go only when the Go code did (a dashboard-only PR runs neither; the
  `PR checks passed` status still reports). Pushes (merges) skip `sanitize`, `tsan`, `tidy` and `sca`,
  which the merged pull request already ran; a manual run (Run workflow) runs everything.
* **Windows job.** Builds only the platform-independent core (`-DSENTINEL_CORE_ONLY=ON`) with MSYS2's
  MinGW-w64 GCC and runs its logic tests. The service itself only ships as a Linux image, and its Linux
  dependencies (OpenVINO, libav, rabbitmq-c, paho-mqtt-cpp, OpenCV) are not worth building from source on
  Windows for every PR.
* **Coverage.** `dev.sh coverage` measures line + branch coverage of `src/` and `apps/`. The PR job also
  measures the lines the PR changes (diff-cover against the base branch) and fails below the repository
  variable `COVERAGE_THRESHOLD` (default 80 %).
* **MISRA.** `dev.sh misra` runs the cppcheck MISRA addon, which implements MISRA C:2012 rules; it and the
  `sca` clang-tidy profile approximate MISRA C++:2023 and do not show compliance. The copyrighted rule
  texts are never committed: CI reads them from the secret `MISRA_RULE_TEXTS`; locally, set
  `MISRA_RULE_TEXTS_FILE` (passed into the container through `SENTINEL_DOCKER_RUN_ARGS`).
* **Release.** `.github/workflows/release.yml` runs only when started by hand (Actions -> release -> Run
  workflow), once a tested state of the release branch should go to site. The branch is `RELEASE_BRANCH`
  in the workflow: `cpp-migration` for now, `main` once it is merged. Give a `version` (e.g. `v1.4.0`) or
  leave it empty for `vYYYY.MM.DD[.N]`. When the branch has new commits since the last release tag (or
  `force` is set)
  it pushes `ghcr.io/<owner>/sentinel-edge:<tag>` and `:latest` and creates the GitHub release with the
  change list. Build the same image locally with
  `docker buildx bake -f cpp/docker/docker-bake.hcl edge`.
* **QA automation.** `.github/workflows/qa-automation.yml` runs after every merge into `cpp-migration`
  (except changes to Markdown and docs only): it starts the whole product from the merged commit on the
  runner and runs the `smoke` and then the `sanity` suite of the black-box automation repository
  `Hanyaa-Technologies/EDGE-SENTINAL-AUTOMATION` against it (`sanity` only when `smoke` passed). Other
  suites run by hand (Actions -> qa-automation -> Run workflow, once the file is on the default branch).
  The job summary has a results table per suite; JUnit, Allure, screenshots, the suite's evidence and
  the product's container logs are attached to the run for 14 days. It needs, once:
  1. Secret `AUTOMATION_DEPLOY_KEY`: a read-only deploy key of `EDGE-SENTINAL-AUTOMATION` (it belongs
     to that repository, not to a person, and does not expire). Outside this repository's folder:
     `ssh-keygen -t ed25519 -C "sentinel-qa-ci deploy key" -f sentinel-qa-deploy -N ""` (in Windows
     PowerShell: `ssh-keygen --% -t ed25519 ... -N ""`, which keeps the empty passphrase). Add
     `sentinel-qa-deploy.pub` under EDGE-SENTINAL-AUTOMATION -> Settings -> Deploy keys with write
     access off; save the private key here with
     `gh secret set AUTOMATION_DEPLOY_KEY --repo Hanyaa-Technologies/EDGE-SENTINEL-AI < sentinel-qa-deploy`
     (PowerShell: `Get-Content -Raw sentinel-qa-deploy | gh secret set ...`), then delete the local
     private key.
  2. Release `models-onnx-v1` of this repository with the asset `sentinel-models-onnx.tar.gz`, holding
     `stage1_vehicle.onnx`, `stage2_plate.onnx`, `ocr_rec.onnx` and `en_dict.txt` at its top level
     (`tar -czf sentinel-models-onnx.tar.gz -C cpp/models stage1_vehicle.onnx stage2_plate.onnx ocr_rec.onnx en_dict.txt`,
     then `gh release create models-onnx-v1 sentinel-models-onnx.tar.gz --title "ONNX models (CI)" --notes "..."`).
     The repository is private, so the release is too. New models: a new release, then `MODELS_RELEASE`
     in the workflow.
  Without either, the run fails at its first step and says which one is missing. A run takes about
  20-30 minutes (stack build and start, suite install, both suites).

## 6. Troubleshooting

| Symptom | Cause and fix |
|---|---|
| `bash: cpp/scripts/dev.ps1: Permission denied` | `dev.ps1` is the PowerShell script. On Linux/macOS use `cpp/scripts/dev.sh`. |
| `dev.sh: Permission denied` | the executable bit was lost: `chmod +x cpp/scripts/dev.sh`. |
| `permission denied while trying to connect to the Docker daemon` (Linux) | add yourself to the docker group (section 1) and log in again. |
| `the Docker daemon is not running` | start Docker Desktop, or `sudo systemctl start docker`. |
| `export` prints `weights: ... FAILED` or `WARNING - these are not the files the tests were recorded with` | the weights differ from the release the tests were recorded with; re-download both models. A mismatched `.pdmodel` / `.pdiparams` pair gives a malformed export. |
| `export` ends with `the exported model is malformed` | it lists the offending tensors; see the weights line above and the versions printed under `versions:`. |
| Build is very slow or runs out of memory on macOS | give Docker Desktop more memory and CPUs; on Apple Silicon see the emulation note. |
| Files in `cpp/models` are owned by root | you ran the container by hand; `sudo chown -R "$USER" cpp/models`, or use `dev.sh`. |
