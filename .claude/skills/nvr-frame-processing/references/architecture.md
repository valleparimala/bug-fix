# NVR Architecture Reference

## Goal

Process NVR/IP camera feeds for event-driven frame analysis without hardware bottlenecks. Evaluating every full-resolution frame on a monolithic engine causes dropped frames and extreme compute load. The fix is a decoupled streaming pipeline that throws away as much work as possible before the expensive model runs.

## The 4-stage pipeline

| Stage | Responsibility | Technologies |
|---|---|---|
| 1. Ingestion and decoding | Pull RTSP/WebRTC streams, decode on hardware | FFmpeg, OpenCV (C++), NVDEC, VAAPI, Intel Quick Sync |
| 2. Motion filter | Pixel-change check; drop frames with no movement | Pixel delta, OpenCV MOG2, structural similarity, Frigate motion masks |
| 3. Object detection | Deep learning inference for people, cars, assets | YOLOv8 Nano/Small, MobileNet, EfficientNet via OpenVINO, RKNN, TensorRT, ONNX Runtime |
| 4. Event and storage logic | State, DB event log, push alerts, clip archiving | MQTT, webhooks, Home Assistant, cold/cloud storage |

Each stage is independent. Connect stages with **bounded queues** so back-pressure is explicit: if stage 3 is slow, drop the oldest analytics frames, never block ingestion and never grow memory without limit.

## Ingestion and decoding

- Cameras and NVRs expose streams over RTSP. Read them with FFmpeg (libav*) or OpenCV from C++.
- **Use sub-streams for analytics.** Take the low-resolution sub-stream (640x480 or 720p) for inference. Leave the high-resolution main stream for recording only.
- **Decode on hardware.** Intel Quick Sync/VAAPI, Nvidia NVDEC, or ARM hardware engines. Software decoding on the CPU starves the rest of the system.
- Handle reconnects: RTSP streams drop. Reconnect with backoff, and never let one bad camera stall the others.

## Frame filtering

- **Frame skipping:** cameras produce 25 to 30 FPS, but 2 to 5 FPS is enough to detect objects cleanly.
- **Pixel delta pre-filter:** run a compute-light background subtraction (OpenCV MOG2 or a simple structural similarity index). If change stays below the configured threshold, discard the frame before it reaches the model.
- Make the threshold configurable per camera, since lighting and scene noise differ.

## Inference acceleration

- Use lightweight edge backbones: YOLOv8 Nano/Small, MobileNet, EfficientNet.
- Compile models for the exact runtime hardware:
  - Intel OpenVINO: Intel CPUs and integrated Iris Xe / UHD graphics.
  - Rockchip RKNN: the RK3588 NPU.
  - Nvidia TensorRT: Nvidia GPUs (vendor claims up to 5x throughput; verify on your hardware).
  - ONNX Runtime: portable engine across architectures.
- Keep the detector behind an interface so the backend can be swapped without touching the rest of the pipeline.

## Frameworks to prefer over custom code

- **Frigate NVR:** dockerized local NVR focused on AI inference. Works with Google Coral and modern Nvidia cards, and uses motion masking so the object detector runs only when motion occurs. This is the project's primary orchestration engine.
- **Nvidia DeepStream:** GStreamer-native framework for commercial production on Nvidia GPUs. Keeps video buffers in GPU memory through decode, scaling, inference, tracking, and metadata output, avoiding CPU-GPU copies. Consider it when scaling GPU deployments beyond what Frigate comfortably handles.

Choose Frigate for fast delivery with less engineering. Choose DeepStream for maximum GPU throughput when the team is comfortable with GStreamer.

## Mapping stages to C++ components

When writing custom C++ components (custom detectors, filters, event consumers), keep one clear responsibility per class:

| Stage | Typical components | Suggested pattern |
|---|---|---|
| 1 | `StreamSource`, `Decoder`, `FrameBuffer` | Factory (per source type), RAII for stream and decoder handles |
| 2 | `MotionFilter` | Strategy (MOG2, pixel delta, SSIM) |
| 3 | `Detector` interface with `OpenVinoDetector`, `RknnDetector`, etc. | Strategy plus Factory (pick backend from config) |
| 4 | `EventPublisher`, `ClipArchiver` | Observer (subscribers react to detection events) |
| Between stages | Bounded thread-safe queue | Pipeline / producer-consumer |

See `cpp-standards.md` for the rules these components must follow.
