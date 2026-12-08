# MISRA C++ and Coding Standards

These rules apply to all C++ written or changed in this project, together with `cpp-standards.md` (SOLID, RAII, memory management, design patterns).

## Which standards apply

| Standard | Role |
|---|---|
| **MISRA C++:2023** | Primary safety and reliability ruleset. Assumes C++17. |
| **C++ Core Guidelines** | Supplementary guidance where MISRA is silent. |
| **C++17** | Pinned language standard. Do not use features from newer standards unless the team agrees. |

Order of precedence when they conflict: MISRA first, then the C++ Core Guidelines, then style preferences.

**Confirm the MISRA version with your team.** MISRA C++:2008 targets C++03 and conflicts with this project's required use of smart pointers and other C++11/17 features. If your organization is contractually bound to 2008, tell Claude and update this file.

**Source of truth:** the licensed MISRA document your team owns. MISRA is a paid, copyrighted standard, so this file describes the themes in our own words and does not reproduce rule text. Claude must not invent rule numbers: cite a rule ID only if it is given in the project's documents or the user provides it.

## Rules to follow when implementing

### Behavior and types
- Never rely on undefined, unspecified, or implementation-defined behavior.
- Use fixed-width integer types (`std::uint8_t`, `std::int32_t`) where size matters.
- Make every conversion explicit and safe. No implicit narrowing. No C-style casts. Use `static_cast`. Avoid `reinterpret_cast` and `const_cast`, and when unavoidable, isolate and comment them.
- Do not compare or mix signed and unsigned values carelessly.
- Initialize every variable and every member at declaration.

### Control flow
- Always use braces, even for one-line bodies.
- Every `switch` handles all cases deliberately, has a `default`, and has no accidental fall-through (use `[[fallthrough]]` when intended).
- No `goto`. No unreachable or dead code.
- Avoid recursion. Prefer bounded loops with provable termination.
- Keep functions short and low in cyclomatic complexity.

### Functions and interfaces
- Check and handle every return value or error code (use `[[nodiscard]]`).
- No C-style variadic functions.
- Mark overrides with `override`, base destructors `virtual`, and avoid object slicing.
- Do not shadow names. No unused parameters or variables.
- One declaration per line. No magic numbers: use named `constexpr` constants.

### Preprocessor
- Avoid macros. Use `constexpr`, `inline`, `enum class`, and templates instead.
- No function-like macros. Keep `#include` guards or `#pragma once` consistent with the project.

### Memory and resources
- Dynamic memory must be managed automatically through RAII (`std::unique_ptr`, containers). No raw `new`/`delete`, no `malloc`/`free`.
- In the real-time frame path, allocate at startup and reuse (buffer pools). Do not allocate per frame in hot loops.
- No pointer arithmetic on raw pointers. Use `std::array`, `std::span`, `std::vector`, and iterators. Do not let arrays decay to pointers.
- Do not use `memcpy`/`memset` on non-trivially-copyable types.

### Standard library
- Do not use unsafe C library functions (`strcpy`, `sprintf`, `gets`, `atoi`, and similar). Use `std::string`, `std::string_view`, `std::from_chars`, and safe formatting.
- Do not call `abort`, `exit`, or `system` from library code. Use clean shutdown paths.
- Prefer `<chrono>`, `<atomic>`, `<thread>`, and `<mutex>` over platform-specific calls, except in an isolated platform layer.

### Exceptions and errors
- Destructors and `noexcept` functions never throw.
- Exceptions must not cross thread, callback, or C API boundaries. Catch at the boundary and convert to an error result.
- Every thread entry point catches all exceptions and reports them.

## Third-party code and deviations

FFmpeg, Frigate-adjacent SDKs, OpenVINO, RKNN, and other vendor APIs are often C-style and will not follow MISRA. Handle them like this:

1. Wrap each third-party API once behind an adapter class in its own module. Keep the unavoidable violations inside that wrapper.
2. Application code uses only the wrapper, and that code stays fully compliant.
3. Record every deviation in `docs/deviations.md` with: rule ID, location, reason, risk, and who approved it. Mark it in code with a `// DEVIATION:` comment that points to the entry.
4. Never deviate silently or "just this once". If a rule seems impossible to follow, say so and propose a compliant alternative.

## Tooling (enforced in CI)

- Compiler: GCC or Clang with `-std=c++17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`.
- Static analysis: a MISRA-capable analyzer (for example Cppcheck Premium, Polyspace, Parasoft, Coverity, or PC-lint Plus). Check which MISRA C++ version each tool supports.
- `clang-tidy` with the `bugprone-*`, `cppcoreguidelines-*`, `cert-*`, and `modernize-*` checks as extra coverage.
- `clang-format` with a committed `.clang-format` file.
- Sanitizers (ASan, UBSan, and TSan for concurrent code) in test builds.

Treat analyzer warnings as build failures. Do not suppress a warning without a recorded deviation.

## How Claude must behave

- Write code that follows these rules from the first draft, not as a cleanup step afterward.
- If a request or a library API would break a rule, say so, propose a compliant approach, or propose a documented deviation. Do not comply silently.
- Do not claim code is "MISRA compliant". Compliance can only be shown by a MISRA-capable analyzer plus review. Say instead that it was written to follow the MISRA C++ guidelines and still needs tool verification.
- In the reply, name which rules shaped the design (for example "fixed-width types, no per-frame allocation, deviation logged for the FFmpeg wrapper").

## Review checklist (run with the `cpp-standards.md` checklist)

- [ ] No undefined or implementation-defined behavior relied upon
- [ ] Fixed-width types where size matters, with explicit and safe conversions only
- [ ] No C-style casts, with `reinterpret_cast`/`const_cast` isolated and justified
- [ ] All variables and members initialized
- [ ] Braces everywhere, `switch` complete, no `goto`, no dead code, no recursion
- [ ] All return values and error codes handled
- [ ] No macros where `constexpr`/templates work, no magic numbers
- [ ] No raw pointer arithmetic, no unsafe C library calls
- [ ] No per-frame heap allocation in hot paths
- [ ] No exceptions escaping threads or crossing C boundaries
- [ ] Third-party APIs wrapped, with every deviation logged in `docs/deviations.md`
- [ ] Compiles clean with the project warning flags and passes the static analyzer
