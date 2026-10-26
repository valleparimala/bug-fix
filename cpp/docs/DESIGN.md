# C++ design rules and how the code follows them

Standing rules for every change in `cpp/` (the project owner's requirement):

1. **SOLID** (below).
2. **Memory management:** RAII only. No `new` / `delete` / `malloc`, no owning raw pointers; containers,
   `std::unique_ptr`, `std::shared_ptr` and small RAII guards own every resource (threads, contexts,
   locks, files). Enforced by `clang-tidy` (`cppcoreguidelines-owning-memory`, `no-malloc`,
   `special-member-functions`, `modernize-*`, `misc-const-correctness`) with warnings as errors, and by
   ASan/UBSan + TSan runs.
3. **Standards:** C++17, `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`, clang-format, clang-tidy
   clean, behaviour proven against the original Python (golden vectors), mutation-checked tests, built and
   tested in Docker.
4. **The NVR brief** (4-stage decoupled pipeline, sub-streams, hardware decode, motion pre-filter, 2-5 fps,
   OpenVINO / RKNN).

## SOLID in this code

| Principle | How it shows | Where |
|---|---|---|
| **S**ingle responsibility | One class, one job: `VehicleTracker` (filter + track), `PlateReader` (crop, plate, OCR, vote), `VehicleRegistry` (identities), `PlateVoter` (votes), `PlateRules` (text correction), `FrameBudget`, `PipelineStats`, `MotionGate`, `CameraReader` (one camera thread), `EventPublisher` (build + deliver an event). `AlprPipeline` and `EdgeService` only orchestrate. | `pipeline/`, `alpr/`, `edge/`, `ingest/` |
| **O**pen / closed | New inference backends plug into `BackendRegistry` with a descriptor (name, extension, priority, loader); the loader, engines and pipeline do not change. New outputs implement `IEventSink`; new camera lists implement `ICameraDirectory`. The only place that knows which backends are compiled in is `default_backends()`. | `infer/InferenceModel.hpp`, `ModelLoader.cpp`, `edge/EventSink.hpp` |
| **L**iskov substitution | Every implementation honours its interface's contract, so tests swap in fakes: OpenVINO / RKNN / test models for `IInferenceModel`; real or fake `IObjectDetector`, `ITextRecognizer`, `IFrameAnalyzer`, `IFrameSource`, `IEventSink`, `ITransport`. | `tests/test_pipeline_parts.cpp`, `test_event_publisher.cpp`, `test_model_loader.cpp` |
| **I**nterface segregation | Small, role-shaped interfaces: `IInferenceModel` (run), `IObjectDetector` (predict), `ITextRecognizer` (recognize), `IEventSink` (publish), `ICameraDirectory` (list), `IFrameAnalyzer` (process), and the broker split into `IMessageConsumer` / `IMessagePublisher` (the RabbitMQ event sink depends on the publisher only). | `infer/Interfaces.hpp`, `worker/Transport.hpp`, `pipeline/FrameAnalyzer.hpp` |
| **D**ependency inversion | High-level code depends on interfaces and gets its collaborators injected: `AlprPipeline` takes `IObjectDetector` / `ITextRecognizer` / clock / id generator / stats; `EdgeService` takes `IFrameAnalyzer`, `ICameraDirectory`, source factory, `IEventSink`; `main()` is the composition root. Configuration is read through an injectable `EnvLookup`. | `apps/*/main.cpp` |

## Known, accepted compromises

* **Logging is a global facade** (`core::log_*`): a cross-cutting concern with a replaceable sink
  (`set_log_sink`), used in tests. Injecting a logger into every class was judged not worth the noise.
* **`AppConfig` is one struct**, mirroring the Python `AppConfig` and the environment variable names 1:1.
  Components read only the fields they need; splitting it would churn every call site and the golden tests.
* **`AlprPipeline` still builds** its `PlateReader`, `VehicleTracker` and `VehicleRegistry` itself (they are
  value-like helpers configured from `AppConfig`); the models and the clock, which are the real
  boundaries, are injected.

When adding code: write it against an interface, inject what it uses, give it one reason to change, and
let a smart pointer or a guard own everything it acquires.

## Static analysis and MISRA

The analysis profile, the rule mapping, the baseline (357 findings, now 0) and every accepted deviation are in
[MISRA_DEVIATIONS.md](MISRA_DEVIATIONS.md). Run `dev.sh sca` (Windows `dev.ps1 sca`) before committing changes to
`src/` or `apps/`.
