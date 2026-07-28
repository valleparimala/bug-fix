import os
import base64
import json
import uuid
import time
import pika
import numpy as np
import cv2
import torch
from ultralytics import YOLO

NUM_PEOPLE_CROWD = os.getenv( "NUM_PEOPLE_CROWD", 5)
CONF_BASE = os.getenv( "CONF_BASE", 0.5)
CONF_PPE = os.getenv( "CONF_PPE", 0.4)
CONF_FIRESMOKE = os.getenv( "CONF_FIRESMOKE", 0.35)
CONF_FIGHT = os.getenv( "CONF_FIGHT", 0.5)

print( f"[!] Running on GPU: {torch.cuda.is_available()}")
DEVICE = 'cuda' if torch.cuda.is_available() else 'cpu'

# 1. Configuration
RABBITMQ_URL = "amqp://sentinel:sentinel_dev_password@localhost:5672/?heartbeat=0"
EXCHANGE = "sentinel"
CONSUME_QUEUE = "inference.frames"
PUBLISH_KEY = "events.detection"

# # 2. Load the Model
print("Loading YOLO model...")
model_base = YOLO("yolo11n.pt")

print("Warming up GPU context...")
dummy_img = np.zeros((640, 640, 3), dtype=np.uint8)
model_base(dummy_img, verbose=False)
print("GPU context warmed up and ready!")

def get_category(class_name):
    categories = {
        'car': 'vehicle', 'truck': 'vehicle', 'bus': 'vehicle', 'motorcycle': 'vehicle',
        'license_plate': 'license_plate'
    }
    return categories.get(class_name, None)

def to_percentage( img_h, img_w, x1, y1, x2, y2):
    pct_x = int((x1 / img_w) * 100)
    pct_y = int((y1 / img_h) * 100)
    pct_w = int(((x2 - x1) / img_w) * 100)
    pct_h = int(((y2 - y1) / img_h) * 100)
    return pct_x, pct_y, pct_w, pct_h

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
            print(f"🔴 RabbitMQ unavailable or disconnected ({e}). Retrying in 5 seconds...")
            time.sleep(5)
        except KeyboardInterrupt:
            print("Stopping consumer gracefully...")
            break
        except Exception as e:
            print(f"Unexpected error: {e}. Retrying in 5 seconds...")
            time.sleep(5)

def callback(ch, method, properties, body):
    
    try:
        msg = json.loads(body)

        if "CONF_BASE" in msg:
            global CONF_BASE, CONF_PPE, CONF_FIRESMOKE, CONF_FIGHT, NUM_PEOPLE_CROWD
            
            CONF_BASE = float(msg.get("CONF_BASE", CONF_BASE))
            CONF_PPE = float(msg.get("CONF_PPE", CONF_PPE))
            CONF_FIRESMOKE = float(msg.get("CONF_FIRESMOKE", CONF_FIRESMOKE))
            CONF_FIGHT = float(msg.get("CONF_FIGHT", CONF_FIGHT))
            NUM_PEOPLE_CROWD = int(msg.get("NUM_PEOPLE_CROWD", NUM_PEOPLE_CROWD))
            
            print(f"⚙️ Live AI Settings Applied!")
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return

        camera_id = msg.get("camera_id")
        timestamp = msg.get("timestamp", time.time())
        
        # Decode base64 frame bytes into OpenCV Image
        frame_bytes = base64.b64decode(msg["frame_data"])
        nparr = np.frombuffer(frame_bytes, np.uint8)
        img = cv2.imdecode(nparr, cv2.IMREAD_COLOR)

        if img is None:
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return
        
        img_h, img_w, _ = img.shape

        detections = []
        person_count = 0
        situations = set()

        # Run inference
        results_base = model_base.track(
            img,
            persist=True, # Persist tracks across frame sequences
            conf=CONF_BASE,
            classes=[
                    0, # Person
                    1, 2, 3, 5, 7 , # Vehicle   
                    14, 15, 16, 17, 18, 19, 20, 21, 22, 23 # Animal
                ],
            device=DEVICE,
            tracker="botsort.yaml",
            verbose=False
        )[0]

        # Parse detected bounding boxes
        if results_base.boxes is not None:
            for box in results_base.boxes:
                class_name = model_base.names[int(box.cls[0])]
                
                # Check if this class is one of our target categories (Person, Vehicle, Animal)
                category = get_category(class_name)
                if not category:
                    continue # Ignore classes outside target categories

                # Grab track ID if tracker assigned one
                track_id = int(box.id[0]) if box.id is not None else None
                
                x1, y1, x2, y2 = map(int, box.xyxy[0].tolist())
                # w, h = x2 - x1, y2 - y1
                # conf = float(box.conf[0])

                pct_x, pct_y, pct_w, pct_h = to_percentage( img_h, img_w, x1, y1, x2, y2)

                # Pseudo-code for your new demo_yolo.py
                detections.append({
                    "class_name": "vehicle",
                    "confidence": float(box.conf[0]),
                    "bbox": {"x": pct_x, "y": pct_y, "w": pct_w, "h": pct_h},
                    "track_id": track_id,
                    "license_plate": plate_text # e.g., "MH 12 AB 1234"
                })
                                
        if not detections:
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return
        
        ALERT_TRIGGERS = [ "vehicle"]
        is_alert = any( s in ALERT_TRIGGERS for s in situations)
        
        event = {
            "event_id": str(uuid.uuid4()),
            "camera_id": camera_id,
            "timestamp": timestamp,
            "detections": detections,
            "situations": list(situations),
            "is_alert": is_alert,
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
        
        # print(f"Processed frame {img_w}x{img_h} from {camera_id}: found {len(detections)} objects, Detection: {detections}, Situations: {situations}")
        
    except Exception as e:
        print(f"Failed to process frame: {e}")
    
    ch.basic_ack(delivery_tag=method.delivery_tag)

if __name__ == "__main__":
    start_worker()