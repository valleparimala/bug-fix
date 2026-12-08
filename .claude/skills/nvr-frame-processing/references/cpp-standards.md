# Mandatory C++ Standards

These rules apply to all C++ written or changed in this project. Target modern C++ (C++17 or newer unless the project pins a different standard).

## 1. SOLID principles

**S: Single Responsibility.** One reason to change per class. `Decoder` decodes; it does not filter motion or publish events.

**O: Open/Closed.** Add behavior by adding new types, not by editing working code. New detector backend = new class implementing `IDetector`, not another `if (backend == ...)` branch.

**L: Liskov Substitution.** Any implementation of an interface must work wherever the interface is used, with the same preconditions and guarantees. A `RknnDetector` must not throw on input an `OpenVinoDetector` accepts.

**I: Interface Segregation.** Keep interfaces small and focused. Do not force an event consumer to implement clip-archiving methods it does not need.

**D: Dependency Inversion.** High-level pipeline code depends on abstractions (`IDetector`, `IMotionFilter`, `IEventPublisher`), and concrete classes are injected (constructor injection preferred). No hard-coded `new ConcreteThing()` inside business logic.

```cpp
class IDetector {
public:
    virtual ~IDetector() = default;
    virtual std::vector<Detection> detect(const Frame& frame) = 0;
};

class Pipeline {
public:
    Pipeline(std::unique_ptr<IMotionFilter> filter,
             std::unique_ptr<IDetector> detector,
             std::shared_ptr<IEventPublisher> publisher)
        : filter_(std::move(filter)),
          detector_(std::move(detector)),
          publisher_(std::move(publisher)) {}
    // ...
private:
    std::unique_ptr<IMotionFilter> filter_;
    std::unique_ptr<IDetector> detector_;
    std::shared_ptr<IEventPublisher> publisher_;
};
```

## 2. RAII

Every resource has an owner object that acquires it in the constructor and releases it in the destructor.

Applies to: heap memory, file descriptors, sockets, RTSP and FFmpeg contexts, decoder and GPU buffers, MQTT connections, threads, mutex locks.

Rules:

- Never write paired acquire/release calls spread across a function. Wrap them in a class or a smart pointer with a custom deleter.
- Use `std::lock_guard` / `std::scoped_lock` / `std::unique_lock` for mutexes. Never call `lock()` and `unlock()` manually.
- Join or own threads through RAII (`std::jthread` in C++20, or a wrapper that joins in its destructor).
- Constructors must leave the object fully valid or throw. No two-phase `init()` for resources.
- Destructors must not throw.
- Wrap C APIs (FFmpeg, V4L2, vendor SDKs) once, at the boundary:

```cpp
struct AvFormatCtxDeleter {
    void operator()(AVFormatContext* ctx) const noexcept {
        if (ctx) avformat_close_input(&ctx);
    }
};
using AvFormatCtxPtr = std::unique_ptr<AVFormatContext, AvFormatCtxDeleter>;
```

## 3. Memory management

- **Ownership must be obvious from the type.**
  - `std::unique_ptr<T>`: sole owner (default choice).
  - `std::shared_ptr<T>`: genuinely shared ownership only. Break cycles with `std::weak_ptr`.
  - `T&` / `T*` / `std::span<T>` / `std::string_view`: non-owning observers. Must not outlive the owner.
- No raw owning pointers. No `new` / `delete` / `malloc` / `free` in application code. Use `std::make_unique` and `std::make_shared`.
- Prefer stack objects and standard containers (`std::vector`, `std::array`) over manual allocation.
- Follow the Rule of Zero. If a class must manage a resource directly, follow the Rule of Five (define or delete copy/move operations explicitly).
- Use move semantics for frames and large buffers. Avoid copying image data. Pass large objects by `const&` or move them.
- **Bound everything in a streaming pipeline.** Queues and buffer pools have a maximum size and a defined overflow policy (usually drop oldest). Unbounded growth is a bug. Prefer pre-allocated frame pools over per-frame allocation in hot paths.
- Check lifetimes carefully across threads. Never capture references to locals in a task that outlives them.
- Mark things `const` and `noexcept` where correct. Use `[[nodiscard]]` on functions whose result must be checked.
- Verify with tooling: build and test with AddressSanitizer and UndefinedBehaviorSanitizer, ThreadSanitizer for concurrent code, and run Valgrind or equivalent for leak checks where practical.

## 4. Design patterns

Use a pattern when it fits the problem. Name it in a comment or the PR description so reviewers know the intent. Prefer the simplest design that satisfies SOLID.

| Need in this project | Pattern | Notes |
|---|---|---|
| Swap motion filter algorithms (MOG2, pixel delta, SSIM) | **Strategy** | `IMotionFilter` with concrete implementations |
| Choose detector backend at startup from config (OpenVINO, RKNN, TensorRT, ONNX) | **Factory** (with Strategy) | Factory returns `std::unique_ptr<IDetector>` |
| Several consumers react to a detection event (MQTT, DB log, clip archiver) | **Observer** / publish-subscribe | Avoid tight coupling between the detector and its consumers |
| Stage-to-stage data flow with back-pressure | **Pipeline / Producer-Consumer** | Bounded queues between stages |
| Per-camera state (idle, motion, recording, cooldown) | **State** | One class per state, no giant switch |
| Wrapping FFmpeg or vendor SDK APIs | **Adapter / Facade** | Isolate the C API behind a clean interface |
| Single shared resource such as a config or logging service | Dependency injection first | Avoid Singleton. If you use one, justify it |
| Reusable frame buffers | **Object Pool** | Pre-allocated and recycled, bounded |

Avoid pattern overuse: do not introduce a pattern with only one implementation and no foreseeable second.

## 5. Concurrency and error handling (supporting rules)

- Protect shared state with RAII locks or use lock-free structures deliberately. Document which mutex guards which data.
- No detached threads. Every thread has an owner and a shutdown path (stop token or flag plus join).
- Use exceptions or `std::expected`-style results consistently within a module. Do not ignore error codes from C APIs.
- Log failures with enough context (camera id, stage) and keep going where safe. One failing camera must not take down the pipeline.

## Review checklist (run before finishing any C++ change)

- [ ] Each class has a single responsibility
- [ ] New behavior added via new types, not by editing stable ones
- [ ] Dependencies injected as abstractions, no hidden `new` of concrete types
- [ ] Every resource is owned by an RAII object, with no manual release calls
- [ ] No raw owning pointers, no `new`/`delete`/`malloc`/`free`
- [ ] Ownership and lifetimes are clear from the types and signatures
- [ ] Queues and buffers are bounded with a defined overflow policy
- [ ] Large data is moved or passed by reference, not copied in hot paths
- [ ] Threads are joined, locks use RAII, no detached threads
- [ ] Design pattern (if any) is named, and justified by a real need
- [ ] Sanitizer build (ASan/UBSan, plus TSan if concurrent) passes
- [ ] The reply states which of these rules the change relies on
