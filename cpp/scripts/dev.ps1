# Build / test helper. Everything runs in Docker so the toolchain matches the Linux targets.
#   .\dev.ps1 image      build the dev image (once)
#   .\dev.ps1 golden     regenerate tests/golden/golden.json from the Python reference
#   .\dev.ps1 test       configure + build + run tests (warnings are errors)
#   .\dev.ps1 sanitize   same, under AddressSanitizer + UBSan
#   .\dev.ps1 tsan       ThreadSanitizer on the worker / pipeline tests (needs a relaxed seccomp profile)
#   .\dev.ps1 golden-e2e run the REAL Python worker callback over frame sequences (e2e reference)
#   .\dev.ps1 tidy       clang-tidy over src/
#   .\dev.ps1 cppcheck   cppcheck checks; 'misra' = cppcheck MISRA addon (MISRA C:2012 rules, an
#                        approximation); 'coverage' = line + branch coverage (reports in cpp\reports)
#   .\dev.ps1 format     check clang-format (use 'format-fix' to rewrite)
#   .\dev.ps1 export       convert the Paddle weights to ONNX (cpp\models\*.onnx, git-ignored)
#   .\dev.ps1 golden-infer regenerate image fixtures + golden_infer.json from Paddle/PaddleOCR
param([Parameter(Mandatory = $true)][ValidateSet('image', 'tools-image', 'golden', 'golden-infer', 'golden-e2e', 'export', 'test', 'sanitize', 'tsan', 'rknn', 'tidy', 'sca', 'cppcheck', 'misra', 'coverage', 'format', 'format-fix')][string]$Task, [Parameter(ValueFromRemainingArguments = $true)][string[]]$Extra)

# 'Continue': Windows PowerShell 5.1 turns native stderr into errors under 'Stop'; exit codes
# are checked explicitly instead.
$ErrorActionPreference = 'Continue'
$docker = 'C:\Program Files\Docker\Docker\resources\bin\docker.exe'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$img = 'sentinel-cpp-dev'
# The named volume keeps build output off the Windows filesystem (fast, no stray files in git).
$run = @('run', '--rm', '-v', "${repo}:/src", '-v', 'sentinel-cpp-build:/build', '-w', '/src/cpp')

function Invoke-Container([string]$cmd) {
  & $docker @run $img bash -ec $cmd
  if ($LASTEXITCODE -ne 0) { throw "container command failed ($LASTEXITCODE)" }
}

switch ($Task) {
  'image' { & $docker build -t $img -f "$repo\cpp\docker\Dockerfile.dev" "$repo\cpp" }
  'tools-image' { & $docker build -t sentinel-cpp-tools -f "$repo\cpp\tools\Dockerfile" "$repo\cpp\tools" }
  'golden' {
    # Uses the already-built inference image: it has python + pydantic-settings + numpy.
    # PYTHONHASHSEED is pinned: Python breaks exact class-vote ties by set (hash) order, so the recorded
    # vectors would otherwise differ from run to run.
    & $docker run --rm -e PYTHONHASHSEED=0 -v "${repo}:/src" -w /tmp --entrypoint python sentinel-cpp-tools `
      /src/cpp/tests/golden/gen_golden.py --source /src/cpp/tests/golden/reference/demo_paddle.py `
      --out /src/cpp/tests/golden/golden.json
  }
  'golden-e2e' {
    # Runs the REAL worker callback on frame sequences (needs weights + the test video).
    & $docker run --rm -v "${repo}:/src" -w /tmp --entrypoint python sentinel-cpp-tools `
      /src/cpp/tests/golden/gen_e2e_golden.py @Extra
  }
  'export' {
    & $docker run --rm -v "${repo}:/src" -w /tmp --entrypoint bash sentinel-cpp-tools /src/cpp/scripts/export_models.sh
  }
  'golden-infer' {
    & $docker run --rm -v "${repo}:/src" -w /tmp --entrypoint python sentinel-cpp-tools `
      /src/cpp/tests/golden/gen_infer_golden.py
  }
  'test' {
    Invoke-Container 'cmake -S . -B /build/release -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build /build/release && ctest --test-dir /build/release --output-on-failure'
  }
  'sanitize' {
    # ModelParity loads the real OpenVINO runtime, whose TBB library is opened with RTLD_DEEPBIND, which
    # the sanitizer runtime refuses (google/sanitizers#611). Those 5 tests run in 'test' instead.
    Invoke-Container 'cmake -S . -B /build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSENTINEL_SANITIZE=ON && cmake --build /build/asan && ctest --test-dir /build/asan --output-on-failure -E ModelParity'
  }
  'tsan' {
    # TSan cannot start with this kernel's ASLR entropy; run with ASLR off (needs a relaxed seccomp
    # profile for the personality() call). Only the fake-broker/fake-model tests run: OpenVINO itself
    # cannot be loaded under any sanitizer.
    & $docker run --rm --security-opt seccomp=unconfined -v "${repo}:/src" -v sentinel-cpp-build:/build `
      -w /src/cpp $img setarch x86_64 -R bash /src/cpp/scripts/tsan.sh
    if ($LASTEXITCODE -ne 0) { throw "tsan run failed ($LASTEXITCODE)" }
  }
  'rknn' {
    # RKNN backend against the runtime test double (no NPU needed): full build + backend tests.
    Invoke-Container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON && cmake --build /build/rknn && ctest --test-dir /build/rknn --output-on-failure'
  }
  'tidy' {
    Invoke-Container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null && clang-tidy -p /build/rknn --quiet $(find src -name "*.cpp")'
  }
  'sca' {
    # Static analysis: the MISRA-oriented clang-tidy profile plus the forbidden-construct scan.
    Invoke-Container 'cmake -S . -B /build/rknn -G Ninja -DCMAKE_BUILD_TYPE=Release -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null && clang-tidy -p /build/rknn --quiet --config-file=/src/cpp/.clang-tidy-misra $(find src -name "*.cpp") && bash scripts/forbidden_constructs.sh'
  }
  'cppcheck' { Invoke-Container 'bash scripts/ci/cppcheck.sh general' }
  'misra' { Invoke-Container 'bash scripts/ci/cppcheck.sh misra' }
  'coverage' { Invoke-Container 'bash scripts/ci/coverage.sh' }
  'format' { Invoke-Container 'clang-format --dry-run --Werror $(find src tests -name "*.cpp" -o -name "*.h")' }
  'format-fix' { Invoke-Container 'clang-format -i $(find src tests -name "*.cpp" -o -name "*.h")' }
}
