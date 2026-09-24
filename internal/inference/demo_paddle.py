import os
import base64
import json
import uuid
import time
import pika
import numpy as np
import cv2
import paddle.inference as paddle_infer
from paddleocr import PaddleOCR
import supervision as sv
import re
# Strict Indian ALPR Pattern: 2 Letters -> 1-2 Digits -> 1-2 Letters -> 4 Digits
INDIAN_PLATE_PATTERN = re.compile(r"^[A-Z]{2}[0-9]{2}[A-Z]{2}[0-9]{4}$")
# ── 1. CONFIGURATION & ENVIRONMENT ──
CONF_VEHICLE = float(os.getenv("CONF_VEHICLE", 0.50))
CONF_PLATE = float(os.getenv("CONF_PLATE", 0.20))
RABBITMQ_URL = os.getenv("RABBITMQ_URL", "amqp://sentinel:sentinel_dev_password@rabbitmq:5672/?heartbeat=0")
EXCHANGE = "sentinel"
CONSUME_QUEUE = "inference.frames"
PUBLISH_KEY = "events.detection"

DEVICE = "GPU" if os.getenv("USE_GPU", "1") == "1" else "CPU"

# ── 2. UNIFIED PADDLE INFERENCE ENGINE ──
class PaddleDetectionEngine:
    def __init__(self, model_dir, device="GPU"):
        model_file = os.path.join(model_dir, "model.pdmodel")
        params_file = os.path.join(model_dir, "model.pdiparams")
        
        config = paddle_infer.Config(model_file, params_file)
        if device == "GPU":
            config.enable_use_gpu(1000, 0)
            config.enable_memory_optim()
        else:
            config.disable_gpu()
            config.set_cpu_math_library_num_threads(4)
            config.enable_mkldnn()        
            config.enable_memory_optim() 
            
        self.predictor = paddle_infer.create_predictor(config)
        self.input_names = self.predictor.get_input_names()
        self.output_names = self.predictor.get_output_names()

    def preprocess(self, img, target_size=640):
        h, w, _ = img.shape
        scale_x = target_size / w
        scale_y = target_size / h

        rgb_img = cv2.cvtColor(img, cv2.COLOR_BGR2RGB)
        
        resized = cv2.resize(rgb_img, (target_size, target_size))
        normalized = (resized.astype(np.float32) / 255.0 - np.array([0.485, 0.456, 0.406])) / np.array([0.229, 0.224, 0.225])
        transposed = np.transpose(normalized, (2, 0, 1)).astype(np.float32)
        tensor = np.expand_dims(transposed, axis=0)
        
        scale_factor = np.array([[scale_y, scale_x]], dtype=np.float32)
        return tensor, scale_factor, (h, w)

    def predict(self, crop_img, threshold=0.20):
        if crop_img.size == 0 or crop_img.shape[0] < 10 or crop_img.shape[1] < 10:
            return []

        orig_h, orig_w = crop_img.shape[:2]
        tensor, scale_factor, _ = self.preprocess(crop_img)

        for name in self.input_names:
            handle = self.predictor.get_input_handle(name)
            if "scale" in name or "factor" in name:
                handle.copy_from_cpu(scale_factor)
            else:
                handle.copy_from_cpu(tensor)

        self.predictor.run()
        
        bbox_handle = self.predictor.get_output_handle(self.output_names[0])
        boxes = bbox_handle.copy_to_cpu()

        results = []
        if boxes is None or len(boxes) == 0:
            return results

        for box in boxes:
            if len(box) < 6:
                continue
            cls_id, conf, x1, y1, x2, y2 = box
            if conf >= threshold:
                cx1 = max(0, min(int(x1), orig_w))
                cy1 = max(0, min(int(y1), orig_h))
                cx2 = max(0, min(int(x2), orig_w))
                cy2 = max(0, min(int(y2), orig_h))
                if (cx2 - cx1) > 5 and (cy2 - cy1) > 5:
                    results.append((cx1, cy1, cx2, cy2, float(conf), int(cls_id)))
        return results

# ── 3. PURE PADDLE MODEL INITIALIZATION ──
print("[!] Initializing Stage 1 Vehicle Detector (PP-YOLOE)...")
stage1_model = PaddleDetectionEngine("weights/stage1_vehicle", device=DEVICE)

print("[!] Initializing Stage 2 License Plate Detector (PP-YOLOE Fine-Tuned)...")
stage2_model = PaddleDetectionEngine("weights/stage2_plate", device=DEVICE)

print("[!] Initializing Stage 3 PaddleOCR (Recognition-Only CRNN)...")
ocr_engine = PaddleOCR(use_angle_cls=False, lang="en", det=False, rec=True, show_log=False)

print("[!] Initializing Standalone ByteTrack Tracker...")
camera_trackers = {}
print("🟢 All Native Paddle Engine Nodes Active!")

# ── 4. VOTING & SMOOTHING CACHES ──
plate_history_cache = {}
class_history_cache = {}
published_events_cache = {}
track_motion_cache = {} 

# COCO Class mapping for PaddleDetection models
COCO_CLASSES = {1: 'bicycle', 2: 'car', 3: 'motorcycle', 5: 'bus', 7: 'truck'}

def get_category(cls_id):
    return COCO_CLASSES.get(cls_id, None)

def to_percentage(img_h, img_w, x1, y1, x2, y2):
    pct_x = int((x1 / img_w) * 100)
    pct_y = int((y1 / img_h) * 100)
    pct_w = int(((x2 - x1) / img_w) * 100)
    pct_h = int(((y2 - y1) / img_h) * 100)
    return pct_x, pct_y, pct_w, pct_h

def get_smoothed_plate(camera_id, track_id, new_read, ocr_conf):
    unique_id = f"{camera_id}_{track_id}"
    
    # 1. Initialize the new Scoring Cache
    if unique_id not in plate_history_cache:
        plate_history_cache[unique_id] = {'scores': {}, 'locked_plate': None, 'last_seen': time.time()}
    cache = plate_history_cache[unique_id]
    cache['last_seen'] = time.time()

    # 2. If we already locked a clear plate, ignore all new blurry typos!
    if cache['locked_plate']:
        return cache['locked_plate']
    
    # 3. Add Confidence Score to the dictionary 
    if new_read and ocr_conf >= 0.35:
        if INDIAN_PLATE_PATTERN.match(new_read):
            current_score = cache['scores'].get(new_read, 0.0)
            cache['scores'][new_read] = current_score + ocr_conf

    # 4. Find the Highest Scoring Plate
    if cache['scores']:
        best_plate = max(cache['scores'], key=cache['scores'].get)
        best_score = cache['scores'][best_plate]
        
        # 5.  If accumulated confidence > 2.0 (approx. 3 solid reads)
        if best_score >= 2.0:
            cache['locked_plate'] = best_plate
            print(f" [PLATE LOCKED] Track {track_id} permanently locked to {best_plate} (Score: {best_score:.2f})", flush=True)
            
        return best_plate
        
    return None

# ── 5. PIPELINE EXECUTION ENGINE ──
def process_cascaded_alpr(img, vehicle_bbox, camera_id, track_id):
    x1, y1, x2, y2 = vehicle_bbox
    h, w, _ = img.shape

    # 10% bounding expansion around vehicle
    pad_w, pad_h = int((x2 - x1) * 0.10), int((y2 - y1) * 0.10)
    vx1, vy1 = max(0, x1 - pad_w), max(0, y1 - pad_h)
    vx2, vy2 = min(w, x2 + pad_w), min(h, y2 + pad_h)

    vehicle_crop = img[vy1:vy2, vx1:vx2]
    if vehicle_crop.size == 0:
        return None

    # STAGE 2: Plate Localization
    plates = stage2_model.predict(vehicle_crop, threshold=CONF_PLATE)
    if not plates:
        return None

    plates.sort(key=lambda x: x[4], reverse=True)
    px1, py1, px2, py2, pconf, _ = plates[0]
    
    # ── INDUSTRY FIX: Add 15% Padding to the Plate Crop! ──
    plate_pad_w = int((px2 - px1) * 0.15)
    plate_pad_h = int((py2 - py1) * 0.15)
    
    cx1 = max(0, px1 - plate_pad_w)
    cy1 = max(0, py1 - plate_pad_h)
    cx2 = min(vehicle_crop.shape[1], px2 + plate_pad_w)
    cy2 = min(vehicle_crop.shape[0], py2 + plate_pad_h)

    plate_crop = vehicle_crop[cy1:cy2, cx1:cx2]

    if plate_crop.size == 0:
        return None

    # STAGE 3: PaddleOCR CRNN Text Extraction
    try:
        ocr_result = ocr_engine.ocr(plate_crop, det=False, rec=True, cls=False)
    
        if ocr_result:
            data = ocr_result
            while isinstance(data, (list, tuple)) and len(data) == 1:
                data = data[0]
            
        # Ensure we reached the actual text and confidence pair
        if isinstance(data, (list, tuple)) and len(data) == 2:
            raw_text = data[0]
            ocr_conf = float(data[1])
            
            clean_text = ''.join(e for e in str(raw_text) if e.isalnum()).upper()
            
            # Confidence Gate
            if len(clean_text) >= 3 and ocr_conf >= 0.30:
                print(f"👀 [OCR READ] Track {track_id}: '{clean_text}' (OCR Conf: {ocr_conf:.2f})", flush=True)
                return get_smoothed_plate(camera_id, track_id, clean_text, ocr_conf)
        else:
            print(f"[!] Unrecognized OCR structure: {data}", flush=True)           
    except Exception as e:
        print(f"[!] OCR Exception for Track {track_id}: {e}", flush=True)

    return get_smoothed_plate(camera_id, track_id, None,0.0)

# ── 6. RABBITMQ CONSUMER & WORKER ──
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

        # STAGE 1: Pure PP-YOLOE Vehicle Detection
        raw_boxes = stage1_model.predict(img, threshold=CONF_VEHICLE)

       #  TTL CACHE GARBAGE COLLECTION ──
        current_time = time.time()
        
        # Evict class tracks not seen in 5 seconds
        dead_classes = [k for k, v in class_history_cache.items() if current_time - v.get('last_seen', current_time) > 5.0]
        for k in dead_classes:
            del class_history_cache[k]
            
        # Evict plate tracks not seen in 5 seconds
        dead_plates = [k for k, v in plate_history_cache.items() if current_time - v.get('last_seen', current_time) > 5.0]
        for k in dead_plates:
            del plate_history_cache[k]
  
        dead_states = [k for k, v in published_events_cache.items() if current_time - v.get('last_seen', current_time) > 5.0]
        for k in dead_states: 
            del published_events_cache[k]

        dead_motions = [k for k, v in track_motion_cache.items() if current_time - v.get('last_seen', current_time) > 5.0]
        for k in dead_motions: del track_motion_cache[k]    


        if raw_boxes:
            # Filter to COCO Vehicle IDs (1, 2, 3, 5, 7) before tracking
            filtered_boxes = [b for b in raw_boxes if b[5] in COCO_CLASSES]
            
            if filtered_boxes:
                # Convert to Supervision format for ByteTrack
                sv_detections = sv.Detections(
                    xyxy=np.array([[b[0], b[1], b[2], b[3]] for b in filtered_boxes]),
                    confidence=np.array([b[4] for b in filtered_boxes]),
                    class_id=np.array([b[5] for b in filtered_boxes])
                )
                
                # 1. NMS Filter to Suppress Overlapping Boxes 
                sv_detections = sv_detections.with_nms(threshold=0.3)

                # 2. Bounding Box Size Gate (Drops tiny background noise)
                valid_indices = []
                for idx in range(len(sv_detections.xyxy)):
                    x1_box, y1_box, x2_box, y2_box = sv_detections.xyxy[idx]
                    if (x2_box - x1_box) >= 40 and (y2_box - y1_box) >= 40:
                        valid_indices.append(idx)
                
                if valid_indices:
                    sv_detections = sv_detections[valid_indices]
                else:
                    # If all boxes were noise, skip tracking for this frame
                    ch.basic_ack(delivery_tag=method.delivery_tag)
                    return
                
                # 3. Apply Tracking to Cleaned Boxes
                # If this camera doesn't have a tracker yet, create one
                if camera_id not in camera_trackers:
                    camera_trackers[camera_id] = sv.ByteTrack(
                        track_activation_threshold=CONF_VEHICLE, 
                        lost_track_buffer=90, 
                        minimum_matching_threshold=0.4, 
                        frame_rate=5
                    )
                
                # Fetch the specific tracker for this video stream and update it
                tracker = camera_trackers[camera_id]
                tracked_detections = tracker.update_with_detections(sv_detections)

                for i in range(len(tracked_detections.xyxy)):
                    x1, y1, x2, y2 = map(int, tracked_detections.xyxy[i])
                    conf = float(tracked_detections.confidence[i])
                    cls_id = int(tracked_detections.class_id[i])
                    tid_raw = tracked_detections.tracker_id[i]
                    track_id = int(tid_raw) if tid_raw is not None else None

                    if track_id is None:
                        continue  

                    raw_category = get_category(cls_id)
                    pct_x, pct_y, pct_w, pct_h = to_percentage(img_h, img_w, x1, y1, x2, y2)

                    # ── SPATIAL DISPLACEMENT ENGINE (STATIC OBJECT KILLER) ──
                    cx = (x1 + x2) / 2.0
                    cy = (y1 + y2) / 2.0
                    
                    unique_id = f"{camera_id}_{track_id}"
                    
                    if unique_id not in track_motion_cache:
                        track_motion_cache[unique_id] = {'origin_cx': cx, 'origin_cy': cy, 'max_disp': 0.0, 'hits': 0, 'last_seen': current_time}
                    
                    motion = track_motion_cache[unique_id]
                    motion['last_seen'] = current_time
                    motion['hits'] += 1
                    
                    # Calculate how far the center has moved from its spawn point
                    displacement = np.hypot(cx - motion['origin_cx'], cy - motion['origin_cy'])
                    if displacement > motion['max_disp']:
                        motion['max_disp'] = displacement

                    #  If it's been on screen for 5 frames but moved less than 30 pixels,
                    # it is NOT a driving car. It is a toll booth or a parked car. DROP IT.
                    if motion['hits'] >= 5 and motion['max_disp'] < 30.0:
                        continue 

                    # Class Voting Logic
                    category = raw_category
                    if track_id is not None:
                        unique_id = f"{camera_id}_{track_id}"
                        if unique_id not in class_history_cache:
                            class_history_cache[unique_id] = {'buffer': [], 'last_seen': current_time}                            
                        # Update the timestamp so the TTL collector knows it is alive
                        class_history_cache[unique_id]['last_seen'] = current_time                       
                        # Append the new vote to the buffer
                        class_history_cache[unique_id]['buffer'].append(raw_category)                        
                        # Maintain the 15-frame sliding window
                        if len(class_history_cache[unique_id]['buffer']) > 15:
                            class_history_cache[unique_id]['buffer'].pop(0)                            
                        # Calculate the mode (most frequent class)
                        category = max(set(class_history_cache[unique_id]['buffer']), key=class_history_cache[unique_id]['buffer'].count)

                    plate_string = None
                    if pct_w >= 8 and pct_h >= 8:
                        plate_string = process_cascaded_alpr(img, (x1, y1, x2, y2), camera_id, track_id)

                    det_obj = {
                        "class_name": category,
                        "confidence": conf,
                        "bbox": {"x": pct_x, "y": pct_y, "w": pct_w, "h": pct_h},
                        "track_id": track_id
                    }
                    if plate_string:
                        det_obj["license_plate"] = plate_string

                    detections.append(det_obj)
                    situations.add(category)

        #  DEBOUNCED EVENT PUBLISHING GATE 
        if detections:
            should_publish = False
            
            # Loop through ALL vehicles in the frame to check their states
            for det in detections:
                tid = det.get("track_id", "unknown")
                if tid == "unknown":
                    continue
                    
                has_plate = "license_plate" in det
                cache_key = f"{camera_id}_{tid}"
                
                if cache_key not in published_events_cache:
                    published_events_cache[cache_key] = {
                        'first_seen': current_time, 
                        'published_initial': False, 
                        'has_plate': False,
                        'last_published': 0.0,
                        'last_seen': current_time
                    }
                    
                metadata = published_events_cache[cache_key]
                metadata['last_seen'] = current_time # Keep alive for GC
                time_alive = current_time - metadata['first_seen']

                # 1.5-Second Grace Period Gate
                if time_alive >= 1.5:
                    # Case A: Grace period ended, publish initial state
                    if not metadata['published_initial']:
                        metadata['published_initial'] = True
                        metadata['has_plate'] = has_plate
                        metadata['last_published'] = current_time
                        should_publish = True
                        print(f"[NEW TRACK] {tid} matured past 1.5s. Triggering Publish.", flush=True)
                        
                    # Case B: Plate newly discovered!
                    elif has_plate and not metadata['has_plate']:
                        metadata['has_plate'] = True
                        metadata['last_published'] = current_time
                        should_publish = True
                        print(f"[PLATE FOUND] {tid} got a plate. Triggering Publish.", flush=True)
                        
                    # Case C: Heartbeat every 3 seconds to keep UI alive
                    elif current_time - metadata['last_published'] > 3.0:
                        metadata['last_published'] = current_time
                        should_publish = True
                        print(f"[HEARTBEAT] {tid} keeping UI alive.", flush=True)

            # If ANY vehicle triggered a condition, send the whole frame payload
            if should_publish:
                message_envelope_id = str(uuid.uuid4())

                event = {
                    "event_id": message_envelope_id,
                    "camera_id": camera_id,
                    "timestamp": timestamp,
                    "detections": detections,  
                    "situations": list(situations),
                    "is_alert": True,
                    "frame_data": msg["frame_data"],
                    "frame_path": ""
                }
                
                ch.basic_publish(exchange=EXCHANGE, routing_key=PUBLISH_KEY, body=json.dumps(event))
    except Exception as e:
        print(f"Error processing frame: {e}")

    ch.basic_ack(delivery_tag=method.delivery_tag)

def start_worker():
    while True:
        try:
            print("Connecting to RabbitMQ...")
            params = pika.URLParameters(RABBITMQ_URL)
            connection = pika.BlockingConnection(params)
            channel = connection.channel()

            channel.queue_declare(queue=CONSUME_QUEUE, durable=True)
            channel.queue_bind(queue=CONSUME_QUEUE, exchange=EXCHANGE, routing_key="frames.sampled.*")
            channel.queue_bind(queue=CONSUME_QUEUE, exchange=EXCHANGE, routing_key="settings.update")

            print("🟢 Native Paddle Inference Service Running...")
            channel.basic_qos(prefetch_count=1)
            channel.basic_consume(queue=CONSUME_QUEUE, on_message_callback=callback)
            channel.start_consuming()

        except (pika.exceptions.AMQPConnectionError, pika.exceptions.ConnectionClosedByBroker):
            print("🔴 RabbitMQ connection error. Retrying in 5s...")
            time.sleep(5)
        except KeyboardInterrupt:
            print("Shutting down worker...")
            break
        except Exception as e:
            print(f"Unexpected worker crash: {e}. Retrying in 5s...")
            time.sleep(5)

if __name__ == "__main__":
    start_worker()