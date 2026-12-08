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
| **O**pen / closed | New inference backends plug into `BackendRegistry` with a descriptor (name, extension, priority, loader); the loader, engines and pipeline do not change. New outputs implement `IEventSink`; new camera lists implement `ICameraDirectory`. The only place that knows which backends are compiled in is `default_backends()`. | `infer/BackendRegistry.h`, `edge/sinks/`, `interfaces/` |
| **L**iskov substitution | Every implementation honours its interface's contract, so tests swap in fakes: OpenVINO / RKNN / test models for `IInferenceModel`; real or fake `IObjectDetector`, `ITextRecognizer`, `IFrameAnalyzer`, `IFrameSource`, `IEventSink`, `ITransport`. | `tests/test_pipeline_parts.cpp`, `test_event_publisher.cpp`, `test_model_loader.cpp` |
| **I**nterface segregation | Small, role-shaped interfaces: `IInferenceModel` (run), `IObjectDetector` (predict), `ITextRecognizer` (recognize), `IEventSink` (publish), `ICameraDirectory` (list), `IFrameAnalyzer` (process), and the broker split into `IMessageConsumer` / `IMessagePublisher` (the RabbitMQ event sink depends on the publisher only). | `src/interfaces/` (one file each) |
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

## Code layout (29 Oct 2026)

Every module is one folder under `src/` with its headers in `include/` and its sources in `src/`:

```
src/
  core/        include/  Log.h  Config.h  BoundedQueue.h  EnvReader.h  Shutdown.h  Uuid.h  Base64.h
               src/      Log.cpp  Config.cpp  Shutdown.cpp  Uuid.cpp  Base64.cpp
  interfaces/  include/  IFrameSource.h  IFrameAnalyzer.h  IObjectDetector.h  ITextRecognizer.h
                         IInferenceModel.h  IEventSink.h  IFramePreview.h  ICameraDirectory.h
                         IMessageConsumer.h  IMessagePublisher.h  ITransport.h        (no src/)
  ingest/      include/  FfmpegSource.h  MotionGate.h  FrameTypes.h          src/ ...
  edge/        include/  EdgeService.h  CameraReader.h  FramePreview.h  EventPublisher.h ...
                         directory/  ApiDirectory.h  StaticDirectory.h
                         sinks/      AmqpEventSink.h  MqttEventSink.h  CompositeSink.h  EventSinks.h
               src/      (same names, .cpp; directory/ and sinks/ mirrored)
  infer/       include/  BackendRegistry.h  DetectorEngine.h  OcrEngine.h ...  backends/ (OpenVinoModel, RknnModel)
               src/      (mirrored)
  pipeline/  alpr/  vision/  events/  worker/       include/ + src/ each
```

Rules:

* Headers are `.h`, sources `.cpp`. One class per `.h`/`.cpp` pair, named after the class, in
  `<module>/include/` and `<module>/src/` (sub-folders mirrored, e.g. `edge/include/sinks/` and
  `edge/src/sinks/`).
* Code includes a header by its name: `#include "Log.h"`, `#include "sinks/AmqpEventSink.h"`. CMake puts
  every module's `include/` folder on the path (`SENTINEL_INCLUDE_DIRS`), so header names must stay
  unique across modules.
* Header-only is allowed for interfaces, templates (`BoundedQueue`) and plain data types or constants
  (`FrameTypes.h`, `InferenceTypes.h`, `EdgeOptions.h`). A class's own option and result structs may
  live in its header (`MotionGateParams` next to `MotionGate`).
* Third-party headers (libav, OpenVINO, RKNN, rabbitmq-c, Paho MQTT, libcurl) are included only in the
  `.cpp` of the one class that wraps them. Classes that hold third-party state use pimpl (`class Impl`
  in the `.cpp`): `FfmpegSource`, `OpenVinoModel`, `RknnModel`, `AmqpTransport`, `MqttEventSink`.
* Small private helpers used by one `.cpp` only (RAII deleters for C handles, scope guards such as
  `StatsFlush`, local structs) stay in that `.cpp`'s anonymous namespace.
* Factories (`make_amqp_sink`, `make_api_directory`, `open_ffmpeg_source`, `make_amqp_preview`) stay
  next to the classes they create; `main()` is the composition root.
