# Hardware and Deployment Reference

Frigate NVR is the orchestration engine. The whole software footprint deploys in Docker.

Frigate repository: https://github.com/blakeblackshear/frigate

## Shared design rules (both hardware paths)

- Ingest low-resolution sub-streams (for example 720p at 2 to 5 FPS) for AI inference only. Reserve main high-resolution streams for disk storage.
- Decode fully on hardware (Intel Quick Sync or ARM hardware engines) to keep frame-processing load off the CPU.
- Run a lightweight motion mask or pixel-delta check first. Static frames are dropped before the deep learning layer.
- Use edge-optimized models (such as YOLOv8 nano) compiled into hardware-specific engines (Intel OpenVINO or Rockchip RKNN).

## Option A: Intel OpenVINO path (recommended for stability and ease)

- **Machine:** MSI Cubi N ADL S-213BIN barebone mini PC
- **Processor:** 12th Gen Intel Celeron N100 with Quick Sync Video
- **Accelerator framework:** Intel OpenVINO. Decoding and inference run inside the integrated UHD Graphics, so no separate TPU card is needed.
- **Estimated capacity:** 4 to 8 camera streams
- **Sizing:** barebone kit. Buy DDR4 SO-DIMM laptop RAM (minimum 8 GB, 16 GB recommended) and an M.2 NVMe SSD separately.

## Option B: ARM single board computer path (recommended for energy efficiency)

- **Machine:** Radxa ROCK 5B (8 GB RAM)
- **Processor:** Rockchip RK3588 octa-core ARM
- **Accelerator framework:** built-in 6 TOPS NPU using Rockchip RKNN models
- **Estimated capacity:** 6 to 8 camera streams
- **Sizing:** sourced through robotics suppliers in India. Needs a dedicated, stable USB-C power supply (5V/4A) and a passive aluminum heatsink or fan package.

Both options were noted as in stock with domestic shipping in India at the time of the source brief. Availability and prices change, so re-check before ordering. Capacity numbers are estimates: benchmark with your real cameras, resolutions, and models.

## Software stack

| Component | Role |
|---|---|
| Frigate NVR | Stream routing, clip recording, motion detection, object detection, event triggering |
| Eclipse Mosquitto (MQTT broker) | Lightweight event distribution; publishes detection notifications to webhooks or Home Assistant |
| Docker / Docker Compose | Deployment packaging for everything above |

## Deployment template (starting point, not production-ready)

This is a skeleton to adapt. Device paths, detector settings, and model files differ per hardware, so verify every key against the current Frigate documentation before use, and keep credentials out of the repo.

```yaml
# docker-compose.yml
services:
  mosquitto:
    image: eclipse-mosquitto:2
    restart: unless-stopped
    ports:
      - "1883:1883"
    volumes:
      - ./mosquitto/config:/mosquitto/config
      - ./mosquitto/data:/mosquitto/data

  frigate:
    image: ghcr.io/blakeblackshear/frigate:stable
    restart: unless-stopped
    shm_size: "256mb"          # size according to camera count and resolution
    devices:
      - /dev/dri/renderD128    # Option A (Intel iGPU). Option B uses different device mappings.
    volumes:
      - ./frigate/config:/config
      - ./frigate/media:/media/frigate
    ports:
      - "5000:5000"            # Frigate UI
      - "8554:8554"            # RTSP restream
    depends_on:
      - mosquitto
```

```yaml
# frigate/config/config.yml (outline only)
mqtt:
  host: mosquitto

detectors:
  # Option A: use the OpenVINO detector on the iGPU
  # Option B: use the RKNN detector for the RK3588 NPU
  # Fill in per the Frigate docs for your chosen hardware and model.

cameras:
  front_door:
    ffmpeg:
      inputs:
        - path: rtsp://<user>:<password>@<camera-ip>/<substream-path>
          roles: [detect]        # sub-stream for analytics
        - path: rtsp://<user>:<password>@<camera-ip>/<mainstream-path>
          roles: [record]        # main stream for recording only
    detect:
      fps: 5                     # keep within 2 to 5
```

## Checklist before deploying

- Sub-stream used for `detect`, main stream used for `record` only
- Detect FPS between 2 and 5
- Hardware decoding confirmed working (check CPU use while streams run)
- Detector backend matches the hardware (OpenVINO for N100, RKNN for ROCK 5B)
- Mosquitto has authentication configured and is not exposed to the internet
- Camera credentials stored outside version control
- Cooling and power supply meet the requirements (especially on ROCK 5B)
