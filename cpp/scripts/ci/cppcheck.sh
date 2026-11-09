#!/usr/bin/env bash
# cppcheck over the production code (src/, apps/), with the flags of the real build
# (compile_commands.json of the OpenVINO + RKNN-test-double configuration, so every backend is seen).
# Runs inside the dev image (cpp/scripts/dev.sh cppcheck | misra, or CI).
#
#   cppcheck.sh general   warning/style/performance/portability checks (code smells + defects)
#   cppcheck.sh misra     the cppcheck MISRA addon. It implements MISRA C:2012 rules; MISRA C++:2023 needs
#                         a MISRA-capable analyzer (Cppcheck Premium, ...). This is an approximation and
#                         passing it does NOT make the code MISRA compliant.
#                         The rule texts are copyrighted and never committed: set MISRA_RULE_TEXTS_FILE to
#                         a local copy to get the rule headlines in the messages; without it the addon
#                         reports rule numbers only.
#
# Findings fail the run (exit 1). A justified finding is suppressed in cpp/cppcheck-suppressions.txt with
# its reason, or at the line with `// cppcheck-suppress <id>` plus a reason (see docs/MISRA_DEVIATIONS.md).
# Output: cpp/reports/cppcheck/<mode>.txt (GitHub annotation lines when GITHUB_ACTIONS=true) and
# <mode>.xml (SonarQube / sonar-cxx).
set -euo pipefail
mode="${1:-general}"
cd "$(dirname "${BASH_SOURCE[0]}")/../.."   # cpp/
cpp_dir="$(pwd)"
build="${SENTINEL_ANALYSIS_BUILD:-/build/analysis}"
out="reports/cppcheck"
mkdir -p "$out" "$build/cppcheck-$mode"

cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSENTINEL_WITH_RKNN=ON -DSENTINEL_RKNN_FAKE=ON >/dev/null

common=(
  --project="$build/compile_commands.json"
  --file-filter="$cpp_dir/src/*" --file-filter="$cpp_dir/apps/*"
  --cppcheck-build-dir="$build/cppcheck-$mode"
  --std=c++17 --inline-suppr --suppressions-list="$cpp_dir/cppcheck-suppressions.txt"
  --library=googletest -j "$(nproc)" --quiet
  # Third-party headers (OpenCV, OpenVINO, libav, ...) are not ours to fix.
  --suppress="*:/usr/*" --suppress="*:/opt/*" --suppress="*:$cpp_dir/third_party/*"
  --suppress=missingIncludeSystem --suppress=unmatchedSuppression
)
case "$mode" in
  general)
    # shellcheck disable=SC2054  # the commas belong to the --enable value
    checks=(--enable=warning,style,performance,portability --suppress=checkersReport) ;;
  misra)
    cfg="$build/misra.json"
    if [ -n "${MISRA_RULE_TEXTS_FILE:-}" ] && [ -s "$MISRA_RULE_TEXTS_FILE" ]; then
      printf '{"script":"misra.py","args":["--rule-texts=%s"]}\n' "$MISRA_RULE_TEXTS_FILE" > "$cfg"
      echo "MISRA addon: with rule texts"
    else
      printf '{"script":"misra.py"}\n' > "$cfg"
      echo "MISRA addon: rule texts not provided (MISRA_RULE_TEXTS_FILE unset); rule numbers only"
    fi
    # On C++ sources the open-source addon applies only the 10 MISRA C:2012 rules that map to MISRA
    # C++:2008 rules (2.3, 4.2, 7.1, 7.2, 12.3, 12.4, 13.5, 17.2, 19.1; see is_cpp in misra.py). Its
    # misra-config reports ("Variable 'static_cast' / 'nullptr' / 'CV_8UC3' is unknown") are the C-only
    # addon not understanding C++ keywords and library macros: tool limitations, not code findings.
    # Its 12.3 (comma operator) misreads the commas between template arguments (std::array<T, N>,
    # std::map<K, V>): all 41 baseline reports were those. See docs/MISRA_DEVIATIONS.md section 5.
    # The addon reports at "style" severity, which cppcheck only prints with --enable=style; the general
    # style findings that brings along belong to the 'general' run and are filtered out below.
    checks=(--addon="$cfg" --enable=style --suppress=checkersReport --suppress=misra-config
            --suppress=misra-c2012-12.3) ;;
  *) echo "usage: cppcheck.sh general|misra" >&2; exit 2 ;;
esac

# Repository-relative paths, so the lines become clickable GitHub annotations.
repo_prefix="$(dirname "$cpp_dir")/"
if [ "${GITHUB_ACTIONS:-}" = "true" ]; then
  template="::error file={file},line={line},col={column},title=cppcheck {id}::{severity}: {message} [{id}]"
else
  template="{file}:{line}:{column}: {severity}: {message} [{id}]"
fi

status=0
cppcheck "${common[@]}" "${checks[@]}" --error-exitcode=1 --template="$template" \
  2> "$out/$mode.raw.txt" || status=$?
# Only the leading path is rewritten (the prefix, e.g. /src/, also occurs inside cpp/src/...).
sed -e "s#^$repo_prefix##" -e "s#file=$repo_prefix#file=#" "$out/$mode.raw.txt" > "$out/$mode.txt"
rm -f "$out/$mode.raw.txt"
if [ "$mode" = "misra" ]; then
  grep -E '\[(misra-|internalError|syntaxError)' "$out/$mode.txt" > "$out/$mode.filtered.txt" || true
  mv "$out/$mode.filtered.txt" "$out/$mode.txt"
  if [ -s "$out/$mode.txt" ]; then status=1; else status=0; fi
fi
# The same results as XML (reuses the build dir, so this is cheap) for SonarQube.
cppcheck "${common[@]}" "${checks[@]}" --xml --output-file="$out/$mode.xml" >/dev/null 2>&1 || true
sed -i -E "s#(file0?=\")$repo_prefix#\1#g" "$out/$mode.xml"

cat "$out/$mode.txt"
count="$(grep -c '' "$out/$mode.txt" || true)"
if [ "$status" -ne 0 ]; then
  echo "cppcheck ($mode): $count finding(s); see above" >&2
  exit 1
fi
echo "cppcheck ($mode): no findings"
