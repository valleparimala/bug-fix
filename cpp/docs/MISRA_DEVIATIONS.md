# MISRA / static-analysis compliance and deviations

Target: **MISRA C++:2023** (the C++17 edition), read together with AUTOSAR C++14 and CERT C++.

## 1. What this is and what it is not

There is no licensed MISRA checker (Parasoft, Helix QAC, Polyspace, Coverity) in this project yet. What
runs instead is the strictest free analysis available, mapped to MISRA topics, with every exception
written down. **That is not a MISRA compliance claim.** A licensed run is still needed for a formal
statement; this document is the starting point for it (the justified exceptions below are the deviation
records that run would need). Rule numbers below are given only where they are well established and
should be checked against the purchased standard.

How it is checked (`cpp/scripts/dev.sh sca`, Windows `dev.ps1 sca`; zero findings are required):

| Tool | What it covers | Where |
|---|---|---|
| clang-tidy, profile `cpp/.clang-tidy-misra` | CERT, HIC++, CppCoreGuidelines, bugprone, clang static analyzer, concurrency, braces, implicit bool conversion, modernize, performance | `src/` |
| `scripts/forbidden_constructs.sh` | `goto`, `reinterpret_cast`, `const_cast`, C allocation, `new`/`delete`, `union`, `setjmp`, unsafe C string functions, function-like macros, using-directives, `rand`, `abort`/`exit`/`system`, `getenv`, `<csignal>`, catch-all handlers | `src/`, `apps/` |
| clang-tidy, standard profile (`dev.sh tidy`) | ownership (`owning-memory`, `no-malloc`), special members, member init, const-correctness, modernize | `src/` |
| Compiler | `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wold-style-cast -Wnull-dereference -Wdouble-promotion -Wformat=2 -Werror` | all |
| Sanitizers | AddressSanitizer, UBSan, ThreadSanitizer on the tests | all |
| cppcheck 2.13 (run by hand) | extra warnings: moved-from access, identifier hiding, declaration/definition name mismatch, const/static members | `src/`, `apps/` |

## 2. Baseline and what was done

A baseline of the broad profile found **357 findings in 6,617 lines**. After this pass the profile reports
**0**, the forbidden-construct scan **0**, and cppcheck's warning-level findings are fixed (its remaining
output is style suggestions such as "use std::transform").

| Topic (MISRA C++:2023 reference where established) | Findings | Action |
|---|---|---|
| Body of `if`/`else`/loops must be a compound statement (9.3.1) | 242 | braces added everywhere |
| Return value of a function shall be used (0.1.2); no variadic functions (`<cstdarg>` family, 21.10.1) | 13 | `snprintf`/`fprintf`/`fflush` replaced by typed C++ (`std::string`, `ostringstream`, `std::cerr`); `strftime` result used |
| A cast shall not remove `const` (8.2.3) | 3 | removed: the RKNN and RabbitMQ calls now receive a private copy instead of a cast of the caller's data |
| Pointer arithmetic / array indexing without bounds | 81 | converted to index access (NMS, OCR, detector pre-processing, base64 table, RKNN outputs, OpenVINO outputs); the remainder are deviations D1, D2 below |
| Identifier hiding | 2 | renamed (`BoundedQueue::push` local, `PlateReader` local) |
| Declaration and definition use the same parameter names | 7 | aligned |
| Member functions that can be `const` / `static` | 4 | `PlateReader::submit` is `const`; the Kalman filter functions are `static` |
| Moved-from object accessed | 1 | `PlateVoter::detach_stitched` uses `swap` |
| Using-directives | 4 | removed (namespace aliases; chrono literals avoided) |
| `getenv`, `<csignal>` spread over the code | 5 | one `getenv` (Config) and one signal module (`core/Shutdown`) remain, see D3, D4 |
| Over-complex functions I wrote (cognitive complexity 27 to 30) | 3 | split: `AlprPipeline::process_frame`, `CameraReader::run`, `VehicleRegistry::resolve` |

All of it was verified by the 164 tests (including the Python-parity and end-to-end replays), the RKNN
build (172 tests) and the sanitizer runs: behaviour is unchanged.

## 3. Deviations (accepted, each with its reason)

Each site carries a `// NOLINT...` comment naming the check and the reason.

| ID | Where | Rule topic | Why it is needed | Mitigation |
|---|---|---|---|---|
| D1 | `vision/src/KalmanFilter.cpp` (whole file) | `std::array` subscript with a non-constant index | 8x8 and 4x4 filter matrices indexed by loop counters, a line-for-line port of the verified reference algorithm | every loop is bounded by the array extent; results pinned by the ByteTrack parity tests (identical track IDs on 4,004 frames) and clean ASan/UBSan |
| D2 | `ingest/src/FfmpegSource.cpp` (2 lines), `core/include/EnvReader.h` (1 line) | pointer arithmetic | libav hands over C arrays (`streams[i]`, a NONE-terminated format list) and `std::from_chars` takes a `[first, last)` pointer range | index from `av_find_best_stream`; range from `std::string::size()` |
| D3 | `worker/src/AmqpTransport.cpp` | union member access, variadic call | `amqp_frame_t` is a C tagged union (the frame type is checked first) and `amqp_login` is a variadic C function | confined to this one adapter; the rest of the code sees `ITransport` |
| D4 | `core/src/Config.cpp` | `getenv` | configuration by environment variable is a requirement (same names as the Python worker, Docker) | the only call; everything else reads through the injectable `EnvLookup` |
| D5 | `core/src/Shutdown.cpp` | `<csignal>` | `docker stop` delivers SIGTERM; there is no other way to shut down gracefully | the only module that uses signals; handler only stores into a lock-free `std::atomic<bool>` |
| D6 | `infer/src/backends/RknnModel.cpp`, `worker/src/AmqpTransport.cpp` | catch-all handler | two constructors release a C handle and rethrow | every use is `catch (...) { clean up; throw; }` |

Language and library features used on purpose, which stricter older rule sets (MISRA C++:2008 18-4-1,
15-x) restrict and the C++17 era standards permit with discipline: **exceptions** (errors cross module
boundaries as typed exceptions and are caught at the thread and service boundaries), **heap-allocating
standard containers and smart pointers** (RAII only, no `new`/`delete`/`malloc`; enforced), **`std::regex`**
(plate patterns), **iostream** for the log line. A project that needs the 2008 set would have to review these.

Policy exclusions in `.clang-tidy-misra` (not defects): reference data members (injected, non-owning
dependencies in non-copyable, non-movable classes), `do-while` (kept in the verified Hungarian algorithm),
padding of `AppConfig` (mirrors the Python field order, created once), magic numbers (numeric kernels
mirror their references), cognitive-complexity metric (the remaining over-threshold functions are ports of
verified algorithms: the Hungarian solver, ByteTrack association, the Kalman update; refactoring them would
risk the exact-parity guarantee for no safety gain).

Known compromise from `DESIGN.md`: the logger is a global facade with a replaceable sink.

## 4. Working with it

* Run `cpp/scripts/dev.sh sca` before a commit that touches `src/` or `apps/`; CI should run it too.
* A new finding is fixed, or suppressed at the line with the check name and a reason, and listed in the
  table above. A suppression without a reason is rejected in review.
* For a formal MISRA claim: run a licensed checker over `src/` and `apps/`, compare with this list, and
  record the deviations through the checker's deviation mechanism.

## 5. cppcheck and its MISRA addon (CI: `dev.sh cppcheck`, `dev.sh misra`)

* `dev.sh cppcheck` runs cppcheck's own checks; its suppressions (each with a reason) are in
  `cpp/cppcheck-suppressions.txt`.
* `dev.sh misra` runs the open-source cppcheck MISRA addon. It implements MISRA C:2012, and on C++ files it
  applies only the rules that map to MISRA C++:2008 (2.3, 4.2, 7.1, 7.2, 12.3, 12.4, 13.5, 17.2, 19.1).
  Passing it is not a MISRA C++:2023 claim. Two of its outputs are tool limitations, not findings, and are
  suppressed in `scripts/ci/cppcheck.sh`:
  * `misra-config` ("Variable 'static_cast' / 'nullptr' / 'CV_8UC3' is unknown"): the C addon does not know
    C++ keywords or library macros.
  * `misra-c2012-12.3` (comma operator): all 41 reports on the November 2026 baseline were commas between
    template arguments (`std::array<double, 64>`, `std::map<std::string, int>`), which the C addon parses
    as comma operators. A real comma operator is still caught by the `sca` clang-tidy profile and review.
