#!/usr/bin/env bash
# Line + branch coverage of the production code (src/, apps/) from the whole test suite.
# Runs inside the dev image (cpp/scripts/dev.sh coverage, or CI). Needs third_party/rknn
# (scripts/fetch_rknn_sdk.sh) so the RKNN backend is measured against its runtime test double.
#
# Output (cpp/reports/coverage, git-ignored):
#   coverage.xml   Cobertura, file names relative to the repository root (diff-cover, SonarQube)
#   coverage.lcov  lcov tracefile
#   html/          browsable report with line + branch detail
#   summary.txt    line / branch totals
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."   # cpp/
repo="$(cd .. && pwd)"
build="${SENTINEL_COVERAGE_BUILD:-/build/coverage}"
out="reports/coverage"

cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSENTINEL_COVERAGE=ON \
  -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON
cmake --build "$build"
# Counters from an earlier run in the same build tree would inflate the numbers.
find "$build" -name '*.gcda' -delete
ctest --test-dir "$build" --output-on-failure

rm -rf "$out"
mkdir -p "$out/html"
out="$(pwd)/$out"
# Throw / unreachable branches are compiler-generated (exception landing pads) and not testable
# decisions; leaving them in would make branch coverage meaningless for C++.
# gcov writes its intermediate *.gcov files into the working directory: run from the build tree so
# nothing lands in the repository.
cd "$build"
gcovr --root "$repo" --object-directory "$build" -j "$(nproc)" . \
  --gcov-exclude '.*/usr/.*' --gcov-exclude '.*/opt/.*' \
  --filter "$repo/cpp/src/" --filter "$repo/cpp/apps/" \
  --exclude-throw-branches --exclude-unreachable-branches \
  --gcov-ignore-parse-errors=negative_hits.warn_once_per_file \
  --cobertura "$out/coverage.xml" \
  --lcov "$out/coverage.lcov" \
  --html-details "$out/html/index.html" \
  --txt "$out/summary.txt" \
  --print-summary | tee "$out/totals.txt"
