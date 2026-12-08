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
  The AI reads the camera's main stream (`rtsp_url`). `EDGE_AI_SUBSTREAM` is off in the compose file; `ai_rtsp_url` is cleared by the API at start-up and ignored on create/update.
* **Plate pixels:** vehicles are found on a 1280x720 picture, but the plate is located there and then cropped for the OCR
  from the camera's own picture (`EDGE_DETAIL_MAX_WIDTH`, default 2560), so a 1440p main stream keeps twice the pixels on
  the characters. The decoder converts that larger picture only for the frames the AI takes (about 5 per second).
  The crop is the plate box plus `PLATE_CROP_PADDING` of its width on each side and `PLATE_CROP_PADDING_Y` of its height
  above and below (`0.05` / `0`): the rows above and below a plate are not plate, and the OCR read them into the text.
* **OCR budget:** locks are permanent, so after a lock the vehicle is neither re-detected nor re-read
  (`OCR_AFTER_LOCK_EVERY_N=0`). A plate crop below `OCR_MIN_CROP_W` x `OCR_MIN_CROP_H` camera pixels or `OCR_MIN_SHARPNESS`
  (Laplacian variance at the OCR's 48 px height) is not read; `skip(lock= small= blur=)` in the `[STATS]` line counts them.
  With `OCR_GATE_CROP_PADDING` set (e.g. `0.15`, the padding the gates were calibrated on) the gates judge the plate box
  padded that much each way instead of the OCR's own, tighter crop; unset, they judge the OCR crop.
* **Backends:** OpenVINO (Intel CPU/iGPU, ONNX models) or RKNN (Rockchip NPU, `.rknn` models), chosen with
  `INFERENCE_BACKEND=auto|openvino|rknn`.
* **Events:** identical to the former worker (`events.detection`, same JSON), so the archiver, API and
  dashboard are unchanged.
* **Configuration:** environment variables (names unchanged from the Python worker, plus the
  `pi_optimization` settings: OCR budget, plate validation, relock, stitch gates, frame budget). The full
  effective configuration is logged at start-up.
* **Logs:** lines on stderr (readable text, or JSON with `LOG_FORMAT=json`) with `camera` / `vehicle` /
  `track` / `plate` / `plate_status` fields. At `info`, each vehicle's plate is visible when its vote starts
  (`plate status`), when it locks (`plate locked`), in every delivered event (`event published`) and when the
  vehicle is forgotten (`vehicle left`); see the README. `LOG_LEVEL=debug` adds per-frame detail, every OCR
  read and every drop. Camera URLs are logged with credentials removed.
* **Memory/CPU (laptop, CPU only, same 1080p clip, 4 threads):** Python worker 746 MiB at ~400% CPU
  and falling behind; C++ edge service ~350 MiB at ~190% CPU and real time. Re-measure on the target.

Details, test method and measurements: `cpp/docs/MIGRATION_PHASES.md`. Hand-over checklist for live camera
testing: `cpp/docs/CUTOVER.md`.
