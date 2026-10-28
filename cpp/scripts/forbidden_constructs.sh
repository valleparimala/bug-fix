#!/usr/bin/env bash
# Greps the production code (src/, apps/) for constructs the MISRA C++:2023 / AUTOSAR C++14 / CERT rule
# sets forbid and that clang-tidy does not report. Each rule may be allowed in the one file that owns
# the unavoidable use (the deviation is documented in docs/MISRA_DEVIATIONS.md). Exit 1 on any finding.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

fail=0
# check <description> <extended regex> [allowed file regex]
check() {
  local what="$1" pattern="$2" allowed="${3:-^$}"
  local hits
  hits=$(grep -rnE "$pattern" src apps --include='*.cpp' --include='*.h' \
           | grep -vE '^[^:]+:[0-9]+:\s*//' | grep -vE '= *delete' || true)
  if [ -n "$allowed" ]; then
    hits=$(printf '%s\n' "$hits" | grep -vE "$allowed" || true)
  fi
  hits=$(printf '%s\n' "$hits" | sed '/^$/d')
  if [ -n "$hits" ]; then
    echo "FORBIDDEN: $what"
    printf '%s\n' "$hits" | sed 's/^/    /'
    fail=1
  fi
}

check "goto"                                         '\bgoto\b'
check "reinterpret_cast"                             'reinterpret_cast'
check "const_cast (casting away const)"              'const_cast'
check "C allocation (malloc/calloc/realloc/free)"    '\b(malloc|calloc|realloc)\(|[^_a-zA-Z]free\('
check "new / delete expressions (use RAII)"          '(^|[^_a-zA-Z.>:])(new|delete)\b[^;]*[;(]'
check "union"                                        '\bunion\b'
check "setjmp / longjmp"                             '\b(setjmp|longjmp)\b'
check "unsafe C string / conversion functions"       '\b(atoi|atol|atoll|atof|strcpy|strcat|sprintf|gets)\('
check "function-like macros"                         '^\s*#\s*define\s+[A-Za-z_0-9]+\('
check "using-directives (using namespace ...)"       '\busing +namespace\b'
check "rand / srand"                                 '\b(rand|srand)\('
check "abort / exit / system"                        '(^|[^_a-zA-Z])(abort|exit|_Exit|quick_exit|system)\('
check "getenv (configuration goes through EnvLookup)" '\bgetenv\(' '^src/core/src/Config.cpp'
check "signal handling (<csignal>)"                  '\b(signal|sigaction)\b' '^src/core/src/Shutdown.cpp'
check "catch-all handler (two constructors clean up, then rethrow)" 'catch *\( *\.\.\. *\)' '^src/(infer/src/backends/RknnModel|worker/src/AmqpTransport)\.cpp'

if [ "$fail" -ne 0 ]; then
  echo "forbidden constructs found (see above)"; exit 1
fi
echo "forbidden constructs: none outside the documented exceptions"
