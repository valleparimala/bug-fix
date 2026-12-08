> **Current state:** RabbitMQ runs as `rabbitmq:3.13-alpine` without the management plugin (no UI on 15672). Use `docker compose exec rabbitmq rabbitmqctl list_queues` to inspect queues. The `frames.sampled.*` and `settings.update` routes, the Go ingestion service and the Python worker no longer exist; the only producer is `sentinel_edge`, and the consumers are the archiver (`events.detection`) and the API (live view `frames.full.*`).

# 2.1 Message Broker Architecture & Routing Topology

This document details the RabbitMQ broker configurations, Topic Exchange design, queue bindings, consumer group mappings, and canonical JSON message schemas implemented in Sentinel-AI.

---

## 1. Architectural Role of the Broker

RabbitMQ serves as the central asynchronous communication bus for Sentinel-AI. It decouples the C++ edge service (publisher) from the Go archiver and the Go API (consumers).

Using an asynchronous broker provides:
* **Isolation:** If the archiver or database slows down, events buffer in the `archiver.events` queue instead of being lost. Live-view queues are bounded (`x-max-length=3`, drop-head) so a slow viewer never builds a backlog.
* **Topic-Based Event Fan-Out:** A single AI incident can be distributed concurrently to multiple consumers (e.g., database archivers and WebSocket broadcasters) using a single exchange publication.
* **Dynamic Stream Routing:** Supports dynamic creation of high-throughput queues to serve on-demand live video requests directly inside the browser.

---

## 2. Topic Exchange Routing Topology

Sentinel-AI configures a single durable **Topic Exchange** named `sentinel`. Topic exchanges route messages using dot-separated routing key paths (e.g., `frames.sampled.cam01`). Consumers subscribe selectively using wildcard placeholders (`*` matches a single word, `#` matches zero or more words).

```
                             [ C++ edge service ]
                              /                 \
        (Publish Full Rate)  /                   \ (Publish Downsampled)
                            ▼                     ▼
              [ frames.full.cam01 ]          [ frames.sampled.cam01 ]
                            │                     │
                            ▼                     ▼
                    ┌───────────────────────────────┐
                    │     sentinel (Topic Ex)       │
                    └───────────────┬───────────────┘
                                    │
         ┌──────────────────────────┼──────────────────────────┐
         │ (Routing Match)          │ (Routing Match)          │ (Routing Match)
         ▼ (frames.full.*)          ▼ (frames.sampled.*)       ▼ (events.detection)
┌──────────────────┐       ┌──────────────────┐       ┌──────────────────┐
│ stream-cam01-xyz │       │ inference.frames │       │ archiver.events  │
│ (Temp Live Q)    │       │ (C++ edge, pub)│       │ (Redis/Postgres)│
└──────────────────┘       └──────────────────┘       └──────────────────┘
                                                               │ (Broadcasting)
                                                               ▼
                                                      ┌──────────────────┐
                                                      │    api.events    │
                                                      │ (Websocket Hub)  │
                                                      └──────────────────┘
```

---

## 3. Queue Definitions & Bindings Matrix

| Queue Name | Bound Routing Key | Exchange | Primary Consumer | Operational Role |
| :--- | :--- | :--- | :--- | :--- |
| **`archiver.events`** | `events.detection` | `sentinel` | Go Archiver (`cmd/archiver`) | Captures alerts to trigger temporary disk buffering, DB hypertable entries, and S3 video compilation |
| **`api.events`** | `events.detection` | `sentinel` | Go API Server (`cmd/api`) | Captures alerts to broadcast them immediately across all active WebSocket clients |
| **`stream-{id}-{rand}`**| `frames.full.{id}` | `sentinel` | Go API Handler (`Stream`) | Dynamic, exclusive queue built on-the-fly per active browser client to stream live MJPEG |

---

## 4. Dynamic Stream-Queue Lifecycles

Live MJPEG streaming on the dashboard does not use static, permanent queues. To avoid saturating the broker's memory when no operators are actively viewing the dashboard, the system uses **Transient, Auto-Deleting queues**:

1. **Instantiation:** When an operator opens a live camera view on the UI, the Go API handler calls `QueueDeclare` with parameters `durable = false` and `autoDelete = true`. This generates a temporary queue bound exclusively to the camera's full-frame channel (`frames.full.{camera_id}`).
2. **Streaming:** The edge publishes a downscaled live-view picture (default 10 fps, 640 px wide) to `frames.full.{camera_id}`. The dynamic queue consumes these frames and pipes them down the client's HTTP response.
3. **Automatic Garbage Collection:** When the browser tab is closed, the API handler detects the context closure, shuts down the channel, and disconnects. Because the queue was declared with the `autoDelete` flag, **RabbitMQ automatically deletes the queue and clears all buffered frames from system memory**, preventing data leaks.

---

## 5. Canonical JSON Message Schemas

To maintain integration between the C++ and Go runtimes, all messages are serialized into standard JSON payloads.

### 5.1 `FrameMessage` (Published to `frames.*.*`)
Published by the C++ edge service: JPEG-encoded live-view pictures.

```json
{
  "camera_id": "00-00-00-01",
  "timestamp": 1715351520.421,
  "frame_data": "/9j/4AAQSkZJRg...",  // Raw binary JPEG payload bytes
  "width": 1280,
  "height": 720,
  "frame_seq": 452
}
```

### 5.2 `DetectionEvent` (Published to `events.detection`)
Published by the C++ edge service to notify the system of identified anomalies and active situations.

```json
{
  "event_id": "8b5123d4-c921-4f11-923f-90e8c751239c",
  "camera_id": "00-00-00-01",
  "timestamp": 1715351520.421,
  "detections": [
    {
      "class_name": "NO-Hardhat",
      "confidence": 0.8842,
      "bbox": { "x": 12, "y": 24, "w": 8, "h": 14 },
      "track_id": 4
    },
    {
      "class_name": "person",
      "confidence": 0.9412,
      "bbox": { "x": 10, "y": 20, "w": 12, "h": 40 },
      "track_id": 4
    },
    ...
  ],
  "situations": ["ppe-violation"],
  "is_alert": true,
  "frame_data": "/9j/4AAQSkZJRg..."  // Raw JPEG base64 string
}
```

