import os
import base64
import json
import uuid
import time
import pika
import numpy as np
import cv2
import torch
from fast_alpr import ALPR 
from ultralytics import RTDETR  # Commercial-friendly Apache 2.0 Transformer model

CONF_BASE = float(os.getenv("CONF_BASE", 0.5))

print(f"[!] Running on GPU: {torch.cuda.is_available()}")
DEVICE = 'cuda' if torch.cuda.is_available() else 'cpu'

# 1. Configuration
RABBITMQ_URL = os.getenv("RABBITMQ_URL", "amqp://sentinel:sentinel_dev_password@localhost:5672/?heartbeat=0")
EXCHANGE = "sentinel"
CONSUME_QUEUE = "inference.frames"
PUBLISH_KEY = "events.detection"

# 2. Load Models
print("Loading RT-DETR model for Vehicle Sub-Types...")
model_base = RTDETR("rtdetr-l.pt")  # Fast, commercial-friendly detection model

print("Loading Fast-ALPR...")
alpr = ALPR()
print("Models loaded successfully!")

print("Warming up GPU context...")
dummy_img = np.zeros((640, 640, 3), dtype=np.uint8)
model_base(dummy_img, verbose=False)
print("GPU context warmed up and ready!")

# Temporal Vote Smoothing Cache for License Plates
plate_history_cache = {}

def get_category(class_name):
    # Preserves exact vehicle sub-types!
    vehicle_types = {'car', 'truck', 'bus', 'motorcycle', 'bicycle'}
    if class_name in vehicle_types:
        return class_name  # Returns 'car', 'truck', 'bus', 'motorcycle', etc.
    return None

def to_percentage(img_h, img_w, x1, y1, x2, y2):
    pct_x = int((x1 / img_w) * 100)
    pct_y = int((y1 / img_h) * 100)
    pct_w = int(((x2 - x1) / img_w) * 100)
    pct_h = int(((y2 - y1) / img_h) * 100)
    return pct_x, pct_y, pct_w, pct_h

# ── FAST-ALPR HELPER FUNCTIONS ──
def process_license_plate(img, bbox, track_id):
    """2-Stage Pipeline: Crop vehicle, let Fast-ALPR find and read the plate"""
    x1, y1, x2, y2 = bbox
    h, w, _ = img.shape
    x1, y1 = max(0, x1), max(0, y1)
    x2, y2 = min(w, x2), min(h, y2)
    
    cropped_vehicle = img[y1:y2, x1:x2]
    if cropped_vehicle.size == 0: return None

    try:
        alpr_results = alpr.predict(cropped_vehicle)
        if len(alpr_results) > 0:
            best_plate = alpr_results[0]
            raw_text = best_plate.ocr.text
            
            # Clean string (keep only alphanumeric)
            clean_text = ''.join(e for e in raw_text if e.isalnum()).upper()
            
            if len(clean_text) >= 4:
                return clean_text
    except Exception as e:
        pass
        
    return None

def get_smoothed_plate(track_id, new_read):
    """10-frame majority vote smoothing to eliminate OCR jitter"""
    if track_id not in plate_history_cache:
        plate_history_cache[track_id] = []
    
    plate_history_cache[track_id].append(new_read)
    if len(plate_history_cache[track_id]) > 10:
        plate_history_cache[track_id].pop(0)
    
    most_common = max(set(plate_history_cache[track_id]), key=plate_history_cache[track_id].count)
    return most_common

# 3. Connect to RabbitMQ
def start_worker():
    while True:
        try:
            print("Connecting to RabbitMQ...")
            params = pika.URLParameters(RABBITMQ_URL)
            connection = pika.BlockingConnection(params)
            channel = connection.channel()

            # Declare queues and bindings
            channel.queue_declare(queue=CONSUME_QUEUE, durable=True)
            channel.queue_bind(queue=CONSUME_QUEUE, exchange=EXCHANGE, routing_key="frames.sampled.*")
            channel.queue_bind(queue=CONSUME_QUEUE, exchange=EXCHANGE, routing_key="settings.update") # Also listen for settings updates on the same queue!

            print("🟢 Python Inference Service Connected")
            
            # Set prefetch limit and start consuming
            channel.basic_qos(prefetch_count=1)
            channel.basic_consume(queue=CONSUME_QUEUE, on_message_callback=callback)
            channel.start_consuming()

        except (pika.exceptions.AMQPConnectionError, pika.exceptions.ConnectionClosedByBroker) as e:
            print(f"🔴 RabbitMQ unavailable. Retrying in 5 seconds...")
            time.sleep(5)
        except KeyboardInterrupt:
            print("Stopping consumer gracefully...")
            break
        except Exception as e:
            print(f"Unexpected error: {e}. Retrying...")
            time.sleep(5)

def callback(ch, method, properties, body):
    try:
        msg = json.loads(body)
        camera_id = msg.get("camera_id")
        timestamp = msg.get("timestamp", time.time())
        
        frame_bytes = base64.b64decode(msg["frame_data"])
        nparr = np.frombuffer(frame_bytes, np.uint8)
        img = cv2.imdecode(nparr, cv2.IMREAD_COLOR)

        if img is None:
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return
        
        img_h, img_w, _ = img.shape
        detections = []
        situations = set()

        # Run RT-DETR inference on VEHICLES (COCO indices: 1=bicycle, 2=car, 3=motorcycle, 5=bus, 7=truck)
        results_base = model_base.track(
            img,
            persist=True,
            conf=CONF_BASE,
            classes=[1, 2, 3, 5, 7],  # Vehicle sub-types
            device=DEVICE,
            tracker="botsort.yaml",
            verbose=False
        )[0]

        if results_base.boxes is not None:
            for box in results_base.boxes:
                class_name = model_base.names[int(box.cls[0])]
                category = get_category(class_name)
                if not category:
                    continue

                track_id = int(box.id[0]) if box.id is not None else None
                x1, y1, x2, y2 = map(int, box.xyxy[0].tolist())
                pct_x, pct_y, pct_w, pct_h = to_percentage(img_h, img_w, x1, y1, x2, y2)

                # ── FAST-ALPR LOGIC ──
                plate_string = None
                if track_id is not None:
                    raw_read = process_license_plate(img, (x1, y1, x2, y2), track_id)
                    if raw_read:
                        plate_string = get_smoothed_plate(track_id, raw_read)
                        print(f"🚘 [FINAL ALPR] {category.upper()} Plate Captured: {plate_string}")

                det_obj = {
                    "class_name": category,  # 'car', 'truck', 'bus', 'motorcycle'
                    "confidence": float(box.conf[0]),
                    "bbox": {"x": pct_x, "y": pct_y, "w": pct_w, "h": pct_h},
                    "track_id": track_id
                }
                
                if plate_string:
                    det_obj["license_plate"] = plate_string

                detections.append(det_obj)
                situations.add(category)

        if not detections:
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return
        
        event = {
            "event_id": str(uuid.uuid4()),
            "camera_id": camera_id,
            "timestamp": timestamp,
            "detections": detections,
            "situations": list(situations),
            "is_alert": True,
            "frame_data": msg["frame_data"],
            "frame_path": ""
        }

        # Publish back to RabbitMQ
        # if len(detections) > 0:
        ch.basic_publish(
            exchange=EXCHANGE,
            routing_key=PUBLISH_KEY,
            body=json.dumps(event)
        )
        
    except Exception as e:
        print(f"Failed to process frame: {e}")
    
    ch.basic_ack(delivery_tag=method.delivery_tag)

if __name__ == "__main__":
    start_worker()