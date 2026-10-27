# 2.7 Inference Service (C++ edge service)

Inference is a single C++ program, `sentinel_edge` (source in `cpp/`). It replaces the former Python worker
and the JPEG-over-RabbitMQ frame path.

```
 camera RTSP / file ──► libav decode (optional HW) ──► motion gate ──► bounded queue (drop-oldest)
                                                                              │
        vehicle detector ──► NMS + size gate ──► ByteTrack ──► stable vehicle ids
                                                                              │
              plate detector ──► plate choice ──► OCR ──► plate rules + weighted vote + lock
                                                                              │
                         event gate ──► RabbitMQ  events.detection  (+ optional MQTT sentinel/<camera>/events)
```

* **Cameras:** from the API (`GET /api/cameras/`, polled; dashboard / ONVIF) or `SENTINEL_CAMERAS` (JSON).
  The AI reads the camera's sub-stream (`EDGE_AI_SUBSTREAM`, or an explicit `ai_rtsp_url`).
* **Backends:** OpenVINO (Intel CPU/iGPU, ONNX models) or RKNN (Rockchip NPU, `.rknn` models), chosen with
  `INFERENCE_BACKEND=auto|openvino|rknn`.
* **Queue-based variant:** `sentinel_worker` consumes frames published to RabbitMQ by an external producer (the Go ingestion was removed)
  (`docker-compose.cpp.yml`); same pipeline, same events.
* **Events:** identical to the former worker (`events.detection`, same JSON), so the archiver, API and
  dashboard are unchanged.
* **Configuration:** environment variables (names unchanged from the Python worker, plus the
  `pi_optimization` settings: OCR budget, plate validation, relock, stitch gates, frame budget). The full
  effective configuration is logged at start-up.
* **Logs:** JSON lines on stderr with `camera` / `vehicle` / `track` / `plate` fields. `LOG_LEVEL=debug`
  adds per-frame detail, every OCR read and every drop. Camera URLs are logged with credentials removed.
* **Memory/CPU (laptop, CPU only, same 1080p clip, 4 threads):** Python worker 746 MiB at ~400% CPU
  and falling behind; C++ edge service ~350 MiB at ~190% CPU and real time. Re-measure on the target.

Details, test method and measurements: `cpp/docs/MIGRATION_PHASES.md`. Hand-over checklist for live camera
testing: `cpp/docs/CUTOVER.md`.
