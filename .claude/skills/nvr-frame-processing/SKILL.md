---
name: nvr-frame-processing
description: Team standards for the NVR event-driven frame processing project (Frigate NVR, RTSP ingestion, motion pre-filtering, YOLO inference with OpenVINO/RKNN, MQTT events). Use whenever working on this project, designing or reviewing its pipeline, choosing hardware, writing deployment config, or implementing any C++ code. Enforces mandatory C++ rules (SOLID, RAII, memory management, design patterns, MISRA C++:2023, C++ Core Guidelines) on all implementation work.
---

# NVR Frame Processing: Team Skill

Follow this skill for all work on the NVR project. It has two parts: the **architecture standards** (what we build) and the **mandatory C++ implementation rules** (how we write code).

## Language

All custom code in this project is written in **C++**. Do not write or suggest Python code, scripts, or Python libraries. If a task seems to call for Python, give the C++ equivalent or use configuration (for example Frigate YAML) instead.

## Mandatory rules for any implementation

These apply every time you write, modify, or review code in this project. They are not optional and not "nice to have".

1. **SOLID principles.** Every class and module must respect them. See `references/cpp-standards.md`.
2. **RAII.** Every resource (memory, file handles, sockets, RTSP/decoder contexts, GPU buffers, threads, locks) is owned by an object whose destructor releases it. No manual cleanup paths.
3. **Memory management.** Smart pointers by default, no raw owning pointers, no `new`/`delete` in application code, no leaks, no dangling references, bounded buffers and queues.
4. **Design patterns.** Choose a pattern deliberately when it fits the problem (Strategy, Observer, Factory, Pipeline, etc.) and name it in the code or PR. Do not force patterns where simple code is enough.
5. **MISRA C++:2023.** Write code to follow MISRA C++ guidelines from the first draft: explicit and safe types, no undefined behavior, no dead code, no unsafe C library calls, no per-frame heap allocation. Wrap third-party C APIs in adapters and log any deviation. See `references/misra-and-coding-standards.md`.
6. **C++ Core Guidelines and tooling.** C++17, strict compiler warnings, static analysis, and clang-tidy/clang-format as listed in the same file. MISRA takes precedence if the two conflict.

Before writing any C++, read `references/cpp-standards.md` and `references/misra-and-coding-standards.md`. Before finishing, run the checklists at the end of both files and state in your reply which rules the change relies on (for example "uses RAII for the decoder handle, Strategy for the detector backend").

If a user request would require breaking one of these rules, say so and propose a compliant alternative instead of silently complying.

## Architecture standards

Video acquisition must stay isolated from heavy AI computation. Use the 4-stage decoupled pipeline:

1. **Ingestion and decoding:** pull RTSP streams, decode on hardware (Intel Quick Sync / VAAPI, NVDEC, or ARM hardware engines).
2. **Motion filter:** cheap pixel-delta or MOG2 check; drop static frames immediately.
3. **Object detection:** edge-optimized model (YOLOv8 Nano/Small) compiled for the target runtime.
4. **Event and storage logic:** state, event logs, alerts, clip archiving.

Non-negotiable design rules:

- Run analytics on the camera **sub-stream** (about 720p). The main high-resolution stream is for recording only.
- Throttle analytics to **2 to 5 FPS**. Do not analyze every frame at 25 to 30 FPS.
- Never decode in software on the CPU when a hardware decoder is available.
- Each stage is independent and communicates through bounded queues, so a slow stage cannot starve or crash an earlier one.
- Prefer existing frameworks (Frigate NVR; Nvidia DeepStream for large GPU deployments) over writing decoding and threading from scratch.

Details, the stage-by-stage design guidance, and how each stage maps to C++ components are in `references/architecture.md`.

## Hardware and deployment

Two vetted hardware paths (Intel N100 with OpenVINO, or Radxa ROCK 5B with RKNN), plus the Docker stack (Frigate and Eclipse Mosquitto). Specs, capacity estimates, and a deployment template are in `references/hardware-and-deployment.md`. Read it when the task involves hardware choice, sizing, Docker Compose, or Frigate configuration.

## How to work

- If the task is about architecture or performance, start from `references/architecture.md`.
- If the task is hardware, Docker, Frigate, or MQTT, start from `references/hardware-and-deployment.md`.
- If the task writes or changes any C++, `references/cpp-standards.md` and `references/misra-and-coding-standards.md` are required reading every time.
- Never claim code is "MISRA compliant". Say it was written to follow the guidelines and still needs verification by a MISRA-capable analyzer.
- Treat performance figures in the references (such as stream capacity per device or "up to 5x with TensorRT") as vendor or planning estimates. Recommend benchmarking on the real hardware before committing to a design.
- If something here conflicts with what the user asks for, flag the conflict and ask which to follow.
