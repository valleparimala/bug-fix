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
class_history_cache = {}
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

# ── LAYER 1: ALPR──
def process_license_plate(img, bbox, track_id):
    x1, y1, x2, y2 = bbox
    h, w, _ = img.shape
    
    box_w, box_h = x2 - x1, y2 - y1
    pad_w, pad_h = int(box_w * 0.15), int(box_h * 0.15)
    cx1, cy1 = max(0, x1 - pad_w), max(0, y1 - pad_h)
    cx2, cy2 = min(w, x2 + pad_w), min(h, y2 + pad_h)
    
    cropped_vehicle = img[cy1:cy2, cx1:cx2]
    if cropped_vehicle.size == 0: 
        return None

    try:
        alpr_results = alpr.predict(cropped_vehicle)
        if len(alpr_results) > 0:
            best_plate = alpr_results[0]
            
            raw_ocr_conf = getattr(best_plate.ocr, 'confidence', 0.0)
            if isinstance(raw_ocr_conf, (list, tuple, np.ndarray)):
                ocr_conf = float(raw_ocr_conf[0]) if len(raw_ocr_conf) > 0 else 0.0
            else:
                ocr_conf = float(raw_ocr_conf)
            
            # Print everything OCR sees so we know it's alive!
            raw_text = best_plate.ocr.text
            clean_text = ''.join(e for e in raw_text if e.isalnum()).upper()
            
            if len(clean_text) >= 3:
                print(f"👀 [OCR RAW] Track {track_id}: '{clean_text}' (Conf: {ocr_conf:.2f})", flush=True)

            # Drop terrible reads
            if ocr_conf < 0.25:
                return None  
            
            if len(clean_text) >= 3:
                return clean_text
    except Exception as e:
        print(f"ALPR Error: {e}", flush=True)
        
    return None

# ── LAYER 2: TO GET SMOOTHED PLATE ──
def get_smoothed_plate(camera_id, track_id, new_read):
    unique_id = f"{camera_id}_{track_id}" 
    
    if unique_id not in plate_history_cache:
        plate_history_cache[unique_id] = {'buffer': [], 'locked_plate': None}
    
    cache = plate_history_cache[unique_id]
    if new_read:
        cache['buffer'].append(new_read)
        
    if len(cache['buffer']) > 10:
        cache['buffer'].pop(0)

    # 1. If Locked, Keep it Locked!
    if cache['locked_plate'] is not None:
        return cache['locked_plate']
    
    # 2. Lock it if 3 reads agree perfectly!
    if len(cache['buffer']) >= 3:
        most_common = max(set(cache['buffer']), key=cache['buffer'].count)
        if cache['buffer'].count(most_common) >= 2:
            cache['locked_plate'] = most_common
            print(f" [LOCKED] Track {track_id} finalized as: {most_common}", flush=True)
            return most_common

    # 3. Snappy UI Bypass
    if new_read:
        return new_read
        
    if len(cache['buffer']) > 0:
         return max(set(cache['buffer']), key=cache['buffer'].count)

    return None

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
            tracker="custom_tracker.yaml", #MEMORY UPGRADE!
            agnostic_nms=True, 
            iou=0.4,
            verbose=False
        )[0]

        if results_base.boxes is not None:
            for box in results_base.boxes:
                raw_class_name = model_base.names[int(box.cls[0])]
                raw_category = get_category(raw_class_name)
                if not raw_category:
                    continue

                track_id = int(box.id[0]) if box.id is not None else None
                category = raw_category 
                plate_string = None

                x1, y1, x2, y2 = map(int, box.xyxy[0].tolist())
                pct_x, pct_y, pct_w, pct_h = to_percentage(img_h, img_w, x1, y1, x2, y2)

                # ── TRACKING, SMOOTHING & ALPR COMBINED ──
                if track_id is not None:
                    unique_id = f"{camera_id}_{track_id}"

                    # MEMORY LEAK PREVENTION (Garbage Collection)
                    if len(class_history_cache) > 1000:
                        class_history_cache.clear() # Reset if it gets insanely large

                    # CLASS SMOOTHING / VOTING
                    if unique_id not in class_history_cache:
                        class_history_cache[unique_id] = []
                        
                    # Keep a rolling memory of the last 15 frames
                    class_history_cache[unique_id].append(raw_category)
                    if len(class_history_cache[unique_id]) > 15:
                        class_history_cache[unique_id].pop(0)
                    
                    # The final category is whichever vehicle type won the most "votes"
                    category = max(set(class_history_cache[unique_id]), key=class_history_cache[unique_id].count)
                    
                    # FAST-ALPR LOGIC
                    # Only run heavy OCR if the car is close enough 
                    if pct_w >= 10 and pct_h >= 10:
                        raw_read = process_license_plate(img, (x1, y1, x2, y2), track_id)
                        if raw_read:
                            plate_string = get_smoothed_plate(camera_id, track_id, raw_read)

                    # Prevent UI flicker: Once a plate is confirmed, lock it in!
                    if not plate_string and unique_id in plate_history_cache:
                        cache = plate_history_cache[unique_id]
                        if len(cache['buffer']) >= 3:
                            plate_string = max(set(cache['buffer']), key=cache['buffer'].count)

                    if plate_string:
                        print(f" [PUBLISHING] {category.upper()}: {plate_string}", flush=True)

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