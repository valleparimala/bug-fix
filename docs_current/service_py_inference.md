# 2.7 Inference Service Architecture

This document details the configuration, PyTorch multi-model pipeline cascade, real-time settings configuration, coordinate normalization, and crowd clustering logic implemented within the Python Inference Engine (`internal/inference/demo_yolo.py`).

---

## 1. Architectural Role of Inference

The Inference Engine consumes downsampled frame JPEGs, executes deep learning models, classifies operational alerts, and returns structured spatial coordinate arrays. 

Running this engine as a dedicated, host-native script (r**ather than inside a virtualized Docker container**) provides:
* **Direct Hardware Acceleration:** Eliminates container-to-host driver translation layers, allowing PyTorch to communicate directly with host NVIDIA CUDA runtimes.
* **Shared Memory Access:** Minimizes VRAM allocation latencies when swapping frame buffers.
* **Isolated Resource Bounds:** Keeps high-utilization GPU tasks separate from the transactional, Go-based REST API and microservice layers.

```
                  [ Ingestion: frames.sampled.* ]
                                │
                                ▼
                  ┌─────────────────────────────┐
                  │    Inference Callback       │
                  └─────────────┬───────────────┘
                                │
                  ┌─────────────┴─────────────┐
                  ▼                           ▼
        (Decode JPEG to CV2)       (Listen Settings Update)
                  │                           │
                  ▼                           ▼
      ┌───────────────────────┐   ┌───────────────────────┐
      │  Multi-Model Cascade  │   │  Dynamically Adjust   │
      │    Processing Loop    │   │  In-Memory Thresholds │
      └───────────┬───────────┘   └───────────────────────┘
                  │
                  ▼
      ┌───────────────────────┐
      │   BBox Normalization  │
      │   (0-100 Percentages) │
      └───────────┬───────────┘
                  │
                  ▼
      ┌───────────────────────┐
      │   Crowd Clustering    │
      │   (Spatial Headcount) │
      └───────────┬───────────┘
                  │
                  ▼
         [ RabbitMQ: events.detection ]
```

---

## 2. Multi-Model Pipeline Cascade

To detect specialized safety situations without maintaining an overly complex, massive neural network, Sentinel-AI uses a **Multi-Model Pipeline Cascade**. The frame payload is routed through four lightweight, specialized YOLO models:

```
                              [ Input Frame ]
                                     │
                                     │
                                     ▼
                        ┌─────────────┐ ┌──────────────┐ 
                        │  yolo11n.pt │ │ model_ppe.pt │ 
                        └─────────────┘ └──────────────┘ 
                ┌────────────────────┐ ┌────────────────┐
                │ model_fire_smoke.pt│ │ model_fight.pt │
                └────────────────────┘ └────────────────┘
                                     │
                                     ▼
                            [ Dynamic Merging ]
```

1. **`yolo11n.pt` (Base Model):** Tracks target baseline categories: `person`, `vehicle` (cars, trucks, buses, motorcycles, bicycles), and `animal` (birds, cats, dogs, etc.).
2. **`model_ppe.pt` (Personal Protective Equipment Model):** Specifically tuned to detect safety compliance items (`NO-Safety Vest`, `NO-Mask`, `NO-Hardhat`).
3. **`model_fire_smoke.pt` (Safety Model):** Specifically tuned to detect combustion anomalies (`fire`, `smoke`).
4. **`model_fight.pt` (Violence Classifier):** Specifically tuned to classify physical altercations (`violence`).

### 2.1 GPU Memory Warmup
To prevent startup lag caused by lazy memory allocation inside PyTorch, the script runs a **warmup routine** on initialization. It feeds dummy zero-arrays through all loaded models to pre-allocate CUDA execution paths and warm up the GPU context before real video processing begins.

---

## 3. Real-Time Settings Update Propagation

The Python worker binds to the `inference.frames` queue, which is listening to both camera frame streams and the system-wide exchange `settings.update`.

When an administrator adjusts parameters from the dashboard Settings Panel:
1. The Go API writes the updated parameters to the database and broadcasts the change payload over RabbitMQ.
2. The Python callback intercepts the message, checks for configuration keys, and dynamically updates its in-memory thresholds without requiring a script reboot.

```python
if "CONF_BASE" in msg:
    global CONF_BASE, CONF_PPE, CONF_FIRESMOKE, CONF_FIGHT, NUM_PEOPLE_CROWD
    CONF_BASE = float(msg.get("CONF_BASE", CONF_BASE))
    CONF_PPE = float(msg.get("CONF_PPE", CONF_PPE))
    CONF_FIRESMOKE = float(msg.get("CONF_FIRESMOKE", CONF_FIRESMOKE))
    CONF_FIGHT = float(msg.get("CONF_FIGHT", CONF_FIGHT))
    NUM_PEOPLE_CROWD = int(msg.get("NUM_PEOPLE_CROWD", NUM_PEOPLE_CROWD))
    return
```

---

## 4. Bounding Box Normalization

Raw coordinates returned by standard object detection frameworks are formatted in absolute pixel bounding boxes: $(x_{\min}, y_{\min}, x_{\max}, y_{\max})$. 

If these absolute pixel coordinates were saved directly, the client-side dashboard would need to constantly recompute bounding box positions whenever a user resized the browser window, changed the live grid layout (e.g., switching from 4 to 12 columns), or accessed the app from a mobile screen.

To solve this, the Python service converts all absolute pixel values into **percentage values relative to the frame's total height and width**:

```python
def to_percentage(img_h, img_w, x1, y1, x2, y2):
    pct_x = int((x1 / img_w) * 100)
    pct_y = int((y1 / img_h) * 100)
    pct_w = int(((x2 - x1) / img_w) * 100)
    pct_h = int(((y2 - y1) / img_h) * 100)
    return pct_x, pct_y, pct_w, pct_h
```

By storing bounding boxes as percentage coordinates (`0-100%`), the frontend can use standard CSS absolute positioning (`top: Y%, left: X%, width: W%, height: H%`) to render responsive canvas overlays automatically, regardless of screen resolution or viewport layout.

---

## 5. Stateful Crowd Clustering Analytics

To detect crowd formations, the Python script executes a spatial clustering routine on standard `person` detections:

```python
# Evaluate Crowd Situation
if person_count >= NUM_PEOPLE_CROWD:
    situations.add("crowd")
    people = [d for d in detections if d["class_name"] == "person"]
    
    if len(people) > 0:
        # 1. Calculate average confidence of the crowd
        avg_conf = sum(p["confidence"] for p in people) / len(people)
        
        # 2. Find the bounding box limits that encompass everyone
        min_x = min(p["bbox"]["x"] for p in people)
        min_y = min(p["bbox"]["y"] for p in people)
        max_x = max(p["bbox"]["x"] + p["bbox"]["w"] for p in people)
        max_y = max(p["bbox"]["y"] + p["bbox"]["h"] for p in people)
        
        # 3. Append the master Crowd Box
        detections.append({
            "class_name": "crowd",
            "confidence": float(avg_conf),
            "bbox": {
                "x": min_x,
                "y": min_y,
                "w": max_x - min_x,
                "h": max_y - min_y
            },
            "track_id": None
        })
```

### Clustering Logic
1. **Headcount Threshold:** If the count of standard `person` classes in a single frame is greater than or equal to `NUM_PEOPLE_CROWD`, a  `crowd` situation is added to the active event state.
2. **Confidence Interpolation:** Computes the average confidence of all identified person objects to assign a composite confidence score to the crowd.
3. **Envelope Calculation:** Finds the minimum and maximum spatial limits of all individual person boxes. It then constructs a **Master Envelope Bounding Box** that encompasses all individuals within the crowd, providing a single visual cluster on the dashboard.

---

## 6. Output Queue Publishing

Once the cascade processing is complete, the results are formatted into a JSON message:
* **Empty Frame Dropping:** If the frame has zero target classifications, it is discarded silently. This prevents the database from filling up with empty, non-incident records.
* **Payload Generation:** The script encodes the metadata, normalized bounding boxes, and raw Base64 image payload into a standard `DetectionEvent` schema and publishes it to the exchange (`sentinel`) under the routing key `events.detection`.