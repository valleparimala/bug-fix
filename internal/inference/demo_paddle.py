import os
import base64
import json
import uuid
import time
import signal
import traceback
import pika
import numpy as np
import cv2
import paddle.inference as paddle_infer
from paddleocr import PaddleOCR
import supervision as sv
import re
from dataclasses import dataclass, field
from typing import Dict, List, Optional
from pydantic import ValidationError
from pydantic_settings import BaseSettings, SettingsConfigDict

# Strict Indian ALPR Pattern: 2 Letters -> 1-2 Digits -> 1-2 Letters -> 4 Digits
INDIAN_PLATE_PATTERN = re.compile(r"^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$")

PUBLISH_KEY = "events.detection"
# DEVICE = "GPU" if os.getenv("USE_GPU", "1") == "1" else "CPU"

class AppConfig(BaseSettings):

    model_config = SettingsConfigDict(env_file=(".env", "../.env"), env_file_encoding="utf-8", case_sensitive=False)
    rabbitmq_url: str
    rabbitmq_exchange: str = "sentinel"
    rabbitmq_frames_queue: str = "inference.frames"

    # Model confidence thresholds
    use_gpu: bool = False
    conf_vehicle: float = 0.50
    conf_plate: float = 0.20
    ocr_min_conf: float = 0.30
    min_ocr_text_len: int = 3

    # Inference engine
    gpu_memory_mb: int = 1000
    cpu_threads: int = 4
    preprocess_target_size: int = 640
    stage1_model_dir: str = "weights/stage1_vehicle"
    stage2_model_dir: str = "weights/stage2_plate"

    # Detection post-processing
    nms_threshold: float = 0.3
    min_box_w: int = 40
    min_box_h: int = 40

    # Vehicle/plate cropping
    vehicle_crop_padding: float = 0.10
    plate_crop_padding: float = 0.15
    tall_vehicle_area_threshold: float = 0.35
    tall_vehicle_slice_ratio: float = 0.50

    # Plate candidate geometry gates
    plate_min_aspect: float = 1.20
    plate_max_aspect: float = 8.0
    plate_max_area_ratio: float = 0.20
    plate_suspicious_area_ratio: float = 0.08

    # ALPR trigger + plate voting
    min_plate_pct_w: int = 3
    min_plate_pct_h: int = 3
    plate_lock_score: float = 2.0
    category_buffer_size: int = 15

    # Stable-ID stitching (track ID changed but likely same vehicle)
    track_grace_sec: float = 10.0
    stitch_min_iou: float = 0.30
    stitch_max_center_dist: float = 0.15  # normalized by frame diagonal

    # ByteTrack
    bytetrack_lost_buffer: int = 90
    bytetrack_min_matching_threshold: float = 0.4
    bytetrack_frame_rate: int = 5

    # Event publishing
    new_track_maturity_sec: float = 1.5
    event_heartbeat_seconds: float = 0 # 0 = disabled
try:
    app_config = AppConfig()
    DEVICE = "GPU" if app_config.use_gpu else "CPU"
except ValidationError as e:
    print(f"🔴 CRITICAL: invalid configuration:\n{e}", flush=True)
    raise SystemExit(1)

print("── Effective configuration ──", flush=True)
for _name in AppConfig.model_fields:
    _value = "<redacted>" if _name == "rabbitmq_url" else getattr(app_config, _name)
    _source = "env/.env" if os.getenv(_name.upper()) is not None else "default"
    print(f"  {_name.upper()} = {_value}  [{_source}]", flush=True)

EXCHANGE = app_config.rabbitmq_exchange
CONSUME_QUEUE = app_config.rabbitmq_frames_queue

# UNIFIED VEHICLE STATE ─
@dataclass
class VehicleState:
    stable_id: str
    camera_id: str
    track_id: int
    first_seen: float
    last_seen: float

    bbox_x1: int = 0
    bbox_y1: int = 0
    bbox_x2: int = 0
    bbox_y2: int = 0

    # Class Voting
    category_buffer: List[str] = field(default_factory=list)
    final_category: str = "unknown"

    # Plate Voting
    plate_candidates: Dict[str, dict] = field(default_factory=dict)
    locked_plate: Optional[str] = None

    # Publish State
    published_initial: bool = False
    has_plate: bool = False
    last_published: float = 0.0


active_vehicles: Dict[str, VehicleState] = {}

# UNIFIED PADDLE INFERENCE ENGINE
class PaddleDetectionEngine:
    def __init__(self, model_dir, device="GPU", gpu_memory_mb=1000, cpu_threads=4, target_size=640):
        model_file = os.path.join(model_dir, "model.pdmodel")
        params_file = os.path.join(model_dir, "model.pdiparams")

        config = paddle_infer.Config(model_file, params_file)
        if device == "GPU":
            config.enable_use_gpu(gpu_memory_mb, 0)
            config.enable_memory_optim()
        else:
            config.disable_gpu()
            config.set_cpu_math_library_num_threads(cpu_threads)
            config.enable_mkldnn()
            config.enable_memory_optim()

        self.predictor = paddle_infer.create_predictor(config)
        self.input_names = self.predictor.get_input_names()
        self.output_names = self.predictor.get_output_names()
        self.target_size = target_size

    def preprocess(self, img, target_size=None):
        target_size = target_size or self.target_size
        h, w, _ = img.shape
        scale_x = target_size / w
        scale_y = target_size / h

        rgb_img = cv2.cvtColor(img, cv2.COLOR_BGR2RGB)

        resized = cv2.resize(rgb_img, (target_size, target_size))
        normalized = resized.astype(np.float32) / 255.0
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
stage1_model = PaddleDetectionEngine(
    app_config.stage1_model_dir, device=DEVICE,
    gpu_memory_mb=app_config.gpu_memory_mb, cpu_threads=app_config.cpu_threads,
    target_size=app_config.preprocess_target_size,
)

print("[!] Initializing Stage 2 License Plate Detector (PP-YOLOE Fine-Tuned)...")
stage2_model = PaddleDetectionEngine(
    app_config.stage2_model_dir, device=DEVICE,
    gpu_memory_mb=app_config.gpu_memory_mb, cpu_threads=app_config.cpu_threads,
    target_size=app_config.preprocess_target_size,
)

print("[!] Initializing Stage 3 PaddleOCR (Recognition-Only CRNN)...")
ocr_engine = PaddleOCR(use_angle_cls=False, lang="en", det=False, rec=True, show_log=False)

print("[!] Initializing Standalone ByteTrack Tracker...")
camera_trackers = {}
print("🟢 All Native Paddle Engine Nodes Active!")


VEHICLE_CLASSES = {
    1: 'car', 2: 'suv', 3: 'van', 4: 'bus', 5: 'motorcycle', 6: 'truck',
    7: 'pickup_truck', 8: 'machinery_vehicle', 9: 'sports_car', 10: 'scooter',
    11: 'tricycle', 12: 'fire_truck', 13: 'heavy_truck', 14: 'ambulance', 15: 'rickshaw'
}

# Vehicles tall enough that a low, bumper-mounted plate loses resolution when
TALL_VEHICLE_CATEGORIES = {'bus', 'truck', 'heavy_truck', 'fire_truck'}

# ── 2. Coarse groupings used only for stable-ID stitching sanity checks.
VEHICLE_SIZE_GROUP = {
    'car': 'small', 'suv': 'small', 'sports_car': 'small', 'van': 'small',
    'motorcycle': 'two_wheeler', 'scooter': 'two_wheeler', 'tricycle': 'two_wheeler', 'rickshaw': 'two_wheeler',
    'bus': 'large', 'truck': 'large', 'heavy_truck': 'large', 'fire_truck': 'large',
    'pickup_truck': 'large', 'machinery_vehicle': 'large', 'ambulance': 'large',
}

def compatible_class(a, b):
    if a is None or b is None or a == "unknown" or b == "unknown":
        return True  # not enough info to say they're incompatible — don't block the stitch on this alone
    return VEHICLE_SIZE_GROUP.get(a) == VEHICLE_SIZE_GROUP.get(b)

# STABLE ID TRACKING MATH ──
def bbox_iou(a, b):
    ax1, ay1, ax2, ay2 = a
    bx1, by1, bx2, by2 = b
    ix1, iy1 = max(ax1, bx1), max(ay1, by1)
    ix2, iy2 = min(ax2, bx2), min(ay2, by2)
    iw, ih = max(0.0, ix2 - ix1), max(0.0, iy2 - iy1)
    inter = iw * ih
    if inter <= 0: return 0.0
    union = max(0.0, ax2 - ax1) * max(0.0, ay2 - ay1) + max(0.0, bx2 - bx1) * max(0.0, by2 - by1) - inter
    return inter / union if union > 0 else 0.0

# GEOMETRIC PLATE VALIDATION ──
def _plate_candidate_info(vehicle_crop, plate):
    vehicle_h, vehicle_w = vehicle_crop.shape[:2]
    px1, py1, px2, py2, pconf, cls_id = plate
    pw, ph = px2 - px1, py2 - py1
    if pw < 10 or ph < 5: return None
    aspect_ratio = pw / float(ph)
    if aspect_ratio < app_config.plate_min_aspect or aspect_ratio > app_config.plate_max_aspect: return None
    area_ratio = (pw * ph) / (vehicle_w * vehicle_h) if vehicle_w * vehicle_h else 1.0
    if area_ratio > app_config.plate_max_area_ratio: return None
    aspect_distance = abs(np.log(max(aspect_ratio, 1e-6) / 3.0))
    return {
        "box": plate,
        "aspect_distance": aspect_distance,
        "suspicious": area_ratio >= app_config.plate_suspicious_area_ratio
    }

def choose_plate_candidate(vehicle_crop, plates):
    """Evaluates all plates and chooses the most rectangular, high-confidence one."""
    valid_candidates = []
    for p in plates:
        info = _plate_candidate_info(vehicle_crop, p)
        if info is not None:
            valid_candidates.append(info)

    if not valid_candidates: return None
    top_conf = max(item["box"][4] for item in valid_candidates)
    shortlist = [item for item in valid_candidates if item["box"][4] >= top_conf - 0.05]
    normal_shortlist = [item for item in shortlist if not item["suspicious"]]
    if normal_shortlist: shortlist = normal_shortlist
    if len(shortlist) == 1:
        return shortlist[0]["box"]
    else:
        selected_info = min(shortlist, key=lambda item: (item["aspect_distance"], -item["box"][4]))
        return selected_info["box"]

# ── 2 & 3. Stable ID matching — tracker ID first, then a same-camera / recent /
def get_stable_vehicle_id(camera_id, track_id, bbox, category, now, frame_w, frame_h):
    # 1. Exact tracker ID match — cheapest and most reliable signal available.
    for sid, state in active_vehicles.items():
        if state.camera_id == camera_id and state.track_id == track_id:
            return sid
    # 2. Tracker ID changed (lost & reassigned) but this is likely the same
    # physical vehicle reappearing.
    bx1, by1, bx2, by2 = bbox
    b_cx, b_cy = (bx1 + bx2) / 2.0, (by1 + by2) / 2.0
    frame_diag = ((frame_w ** 2) + (frame_h ** 2)) ** 0.5

    best_sid, best_score = None, -1.0
    for sid, state in active_vehicles.items():
        if state.camera_id != camera_id:
            continue
        if now - state.last_seen > app_config.track_grace_sec:
            continue
        if not compatible_class(category, state.final_category):
            continue

        iou = bbox_iou(bbox, (state.bbox_x1, state.bbox_y1, state.bbox_x2, state.bbox_y2))
        if iou < app_config.stitch_min_iou:
            continue

        s_cx = (state.bbox_x1 + state.bbox_x2) / 2.0
        s_cy = (state.bbox_y1 + state.bbox_y2) / 2.0
        center_dist = (((b_cx - s_cx) ** 2) + ((b_cy - s_cy) ** 2)) ** 0.5
        norm_center_dist = (center_dist / frame_diag) if frame_diag > 0 else 1.0
        if norm_center_dist > app_config.stitch_max_center_dist:
            continue

        score = iou - norm_center_dist  # reward overlap, penalize distance between centers
        if score > best_score:
            best_score, best_sid = score, sid

    if best_sid is not None:
        print(f"[ID CONTINUITY] Track {track_id} stitched to stable vehicle {best_sid} (score: {best_score:.2f})", flush=True)
        return best_sid

    # 3. No match — genuinely new vehicle. Camera-prefixed purely for readable
    return f"{camera_id}_{uuid.uuid4().hex[:8]}"

def get_category(cls_id):
    return VEHICLE_CLASSES.get(cls_id, None)

def to_percentage(img_h, img_w, x1, y1, x2, y2):
    pct_x = int((x1 / img_w) * 100)
    pct_y = int((y1 / img_h) * 100)
    pct_w = int(((x2 - x1) / img_w) * 100)
    pct_h = int(((y2 - y1) / img_h) * 100)
    return pct_x, pct_y, pct_w, pct_h

# ── 5. Full position-aware OCR sanitizer. Scoped to the standard 10-character
_DIGIT_POSITIONS = {2, 3, 6, 7, 8, 9}
_LETTER_POSITIONS = {0, 1, 4, 5}
_TO_DIGIT = {'O': '0', 'I': '1', 'B': '8', 'S': '5', 'Z': '2', 'G': '6'}
_TO_LETTER = {'0': 'O', '1': 'I', '5': 'S', '8': 'B', '2': 'Z', '6': 'G'}

def sanitize_plate_text(text):
    if len(text) != 10:
        return text
    chars = list(text)
    for i, ch in enumerate(chars):
        if i in _DIGIT_POSITIONS and ch in _TO_DIGIT:
            chars[i] = _TO_DIGIT[ch]
        elif i in _LETTER_POSITIONS and ch in _TO_LETTER:
            chars[i] = _TO_LETTER[ch]
    return ''.join(chars)

# ── 4. Only ever return a plate once it's actually locked. Previously this
def get_smoothed_plate(state: VehicleState, new_read: str, ocr_conf: float):
    if state.locked_plate:
        return state.locked_plate

    if new_read and ocr_conf >= app_config.ocr_min_conf:
        if INDIAN_PLATE_PATTERN.match(new_read):
            plate_data = state.plate_candidates.setdefault(new_read, {"score": 0.0})
            plate_data["score"] += ocr_conf

    if state.plate_candidates:
        best_plate = max(state.plate_candidates.keys(), key=lambda k: state.plate_candidates[k]["score"])
        best_score = state.plate_candidates[best_plate]["score"]

        if best_score >= app_config.plate_lock_score:
            state.locked_plate = best_plate
            print(f" [PLATE LOCKED] Track {state.track_id} permanently locked to {best_plate} (Score: {best_score:.2f})", flush=True)
            return state.locked_plate

    return None

#  PIPELINE EXECUTION ENGINE ──
def process_cascaded_alpr(img, vehicle_bbox, state: VehicleState):
    x1, y1, x2, y2 = vehicle_bbox
    h, w, _ = img.shape

    pad_w = int((x2 - x1) * app_config.vehicle_crop_padding)
    pad_h = int((y2 - y1) * app_config.vehicle_crop_padding)
    vx1, vy1 = max(0, x1 - pad_w), max(0, y1 - pad_h)
    vx2, vy2 = min(w, x2 + pad_w), min(h, y2 + pad_h)

    # ── 6. Large-vehicle crop: class AND area, both required. Class alone
    vh = vy2 - vy1
    vw = vx2 - vx1
    area_ratio = (vw * vh) / (w * h) if (w * h) else 0.0
    if state.final_category in TALL_VEHICLE_CATEGORIES and area_ratio > app_config.tall_vehicle_area_threshold:
        vy1 = vy1 + int(vh * app_config.tall_vehicle_slice_ratio)

    vehicle_crop = img[vy1:vy2, vx1:vx2]
    if vehicle_crop.size == 0:
        return None

    # STAGE 2: Plate Localization
    plates = stage2_model.predict(vehicle_crop, threshold=app_config.conf_plate)
    if not plates:
        return None

    selected_plate = choose_plate_candidate(vehicle_crop, plates)
    if selected_plate is None:
        return None
    px1, py1, px2, py2, pconf, _ = selected_plate

    plate_pad_w = int((px2 - px1) * app_config.plate_crop_padding)
    plate_pad_h = int((py2 - py1) * app_config.plate_crop_padding)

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
            clean_text = sanitize_plate_text(clean_text)  # FIX: full positional correction, not just district digits

            if len(clean_text) >= app_config.min_ocr_text_len and ocr_conf >= app_config.ocr_min_conf:
                print(f" [OCR READ] Track {state.track_id}: '{clean_text}' (OCR Conf: {ocr_conf:.2f})", flush=True)
                return get_smoothed_plate(state, clean_text, ocr_conf)
        else:
            print(f"[!] Unrecognized OCR structure: {data}", flush=True)
    except Exception as e:
        print(f"[!] OCR Exception for Track {state.track_id}: {e}", flush=True)

    return get_smoothed_plate(state, None, 0.0)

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
        raw_boxes = stage1_model.predict(img, threshold=app_config.conf_vehicle)

        # UNIFIED GARBAGE COLLECTION ─
        current_time = time.time()
        expired_keys = [
            sid for sid, state in active_vehicles.items()
            if current_time - state.last_seen > app_config.track_grace_sec
        ]
        for key in expired_keys:
            del active_vehicles[key]

        dead_cams = [cid for cid in camera_trackers.keys() if not any(v.camera_id == cid for v in active_vehicles.values())]
        for cid in dead_cams:
            del camera_trackers[cid]

        if raw_boxes:
            filtered_boxes = [b for b in raw_boxes if b[5] in VEHICLE_CLASSES]

            if filtered_boxes:
                # CLASS-AGNOSTIC NMS via supervision's built-in support
                real_classes = np.array([b[5] for b in filtered_boxes])
                sv_detections = sv.Detections(
                    xyxy=np.array([[b[0], b[1], b[2], b[3]] for b in filtered_boxes]),
                    confidence=np.array([b[4] for b in filtered_boxes]),
                    class_id=real_classes
                )
                sv_detections = sv_detections.with_nms(threshold=app_config.nms_threshold, class_agnostic=True)

                # Bounding Box Size Gate (drops tiny background noise)
                valid_indices = []
                for idx in range(len(sv_detections.xyxy)):
                    x1_box, y1_box, x2_box, y2_box = sv_detections.xyxy[idx]
                    if (x2_box - x1_box) >= app_config.min_box_w and (y2_box - y1_box) >= app_config.min_box_h:
                        valid_indices.append(idx)

                if valid_indices:
                    sv_detections = sv_detections[valid_indices]
                else:
                    ch.basic_ack(delivery_tag=method.delivery_tag)
                    return

                if camera_id not in camera_trackers:
                    camera_trackers[camera_id] = sv.ByteTrack(
                        track_activation_threshold=app_config.conf_vehicle,
                        lost_track_buffer=app_config.bytetrack_lost_buffer,
                        minimum_matching_threshold=app_config.bytetrack_min_matching_threshold,
                        frame_rate=app_config.bytetrack_frame_rate
                    )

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

                    stable_id = get_stable_vehicle_id(camera_id, track_id, (x1, y1, x2, y2), raw_category, current_time, img_w, img_h)

                    state = active_vehicles.get(stable_id)
                    if state is None:
                        state = VehicleState(
                            stable_id=stable_id, camera_id=camera_id, track_id=track_id,
                            first_seen=current_time, last_seen=current_time,
                            bbox_x1=x1, bbox_y1=y1, bbox_x2=x2, bbox_y2=y2
                        )
                        active_vehicles[stable_id] = state
                    else:
                        state.last_seen = current_time
                        state.track_id = track_id
                        state.bbox_x1, state.bbox_y1, state.bbox_x2, state.bbox_y2 = x1, y1, x2, y2

                    state.category_buffer.append(raw_category)
                    if len(state.category_buffer) > app_config.category_buffer_size:
                        state.category_buffer.pop(0)
                    state.final_category = max(set(state.category_buffer), key=state.category_buffer.count)

                    if pct_w >= app_config.min_plate_pct_w and pct_h >= app_config.min_plate_pct_h:
                        process_cascaded_alpr(img, (x1, y1, x2, y2), state)
                    # Only ever publish a CONFIRMED (locked) plate downstream.
                    plate_string = state.locked_plate

                    det_obj = {
                        "class_name": state.final_category,
                        "confidence": conf,
                        "bbox": {"x": pct_x, "y": pct_y, "w": pct_w, "h": pct_h},
                        "track_id": track_id,
                        "stable_vehicle_id": stable_id
                    }
                    if plate_string:
                        det_obj["license_plate"] = plate_string

                    detections.append(det_obj)
                    situations.add(state.final_category)

        # DEBOUNCED EVENT PUBLISHING GATE
        if detections:
            should_publish = False

            for det in detections:
                state = active_vehicles.get(det["stable_vehicle_id"])
                if not state:
                    continue

                det["first_seen"] = state.first_seen
                has_plate = "license_plate" in det
                time_alive = current_time - state.first_seen

                if time_alive >= app_config.new_track_maturity_sec and not state.published_initial:
                    state.published_initial = True
                    state.has_plate = has_plate
                    state.last_published = current_time
                    should_publish = True
                    print(f"[NEW TRACK] {state.track_id} matured past {app_config.new_track_maturity_sec}s.", flush=True)

                elif has_plate and not state.has_plate:
                    state.has_plate = True
                    state.last_published = current_time
                    should_publish = True
                    print(f"[PLATE FOUND] {state.track_id} got a plate.", flush=True)

                # ── 7. Configurable heartbeat. 0 disables it entirely — only
                elif app_config.event_heartbeat_seconds > 0 and (current_time - state.last_published) > app_config.event_heartbeat_seconds:
                    state.last_published = current_time
                    should_publish = True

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

                # ── 9. Publisher confirms + persistent delivery.
                ch.basic_publish(
                    exchange=EXCHANGE,
                    routing_key=PUBLISH_KEY,
                    body=json.dumps(event),
                    properties=pika.BasicProperties(delivery_mode=2),
                )

    except Exception as e:
        print(f"Error processing frame: {e}", flush=True)
        traceback.print_exc()

    ch.basic_ack(delivery_tag=method.delivery_tag)

# ── 10. Graceful shutdown
_active_channel = None
_shutdown_requested = False

def _handle_shutdown(signum, frame):
    global _shutdown_requested
    print(f"[SHUTDOWN] Received signal {signum}, shutting down gracefully...", flush=True)
    _shutdown_requested = True
    if _active_channel is not None:
        try:
            _active_channel.stop_consuming()
        except Exception:
            pass

signal.signal(signal.SIGTERM, _handle_shutdown)
signal.signal(signal.SIGINT, _handle_shutdown)

def start_worker():
    global _active_channel
    while not _shutdown_requested:
        try:
            print("Connecting to RabbitMQ...")
            params = pika.URLParameters(app_config.rabbitmq_url)
            connection = pika.BlockingConnection(params)
            channel = connection.channel()
            channel.confirm_delivery()  # FIX (#9): publisher confirms
            _active_channel = channel

            channel.queue_declare(queue=CONSUME_QUEUE, durable=True)
            channel.queue_bind(queue=CONSUME_QUEUE, exchange=EXCHANGE, routing_key="frames.sampled.*")

            print("🟢 Native Paddle Inference Service Running...")
            channel.basic_qos(prefetch_count=1)
            channel.basic_consume(queue=CONSUME_QUEUE, on_message_callback=callback)
            channel.start_consuming()

            # Reached only after a clean, requested shutdown
            if connection.is_open:
                try:
                    connection.close()
                except Exception:
                    pass
            print("Worker stopped cleanly.", flush=True)
            break

        except (pika.exceptions.AMQPConnectionError, pika.exceptions.ConnectionClosedByBroker):
            if _shutdown_requested:
                break
            print("🔴 RabbitMQ connection error. Retrying in 5s...")
            time.sleep(5)
        except KeyboardInterrupt:
            print("Shutting down worker...")
            break
        except Exception as e:
            if _shutdown_requested:
                break
            print(f"Unexpected worker crash: {e}. Retrying in 5s...")
            traceback.print_exc()
            time.sleep(5)

if __name__ == "__main__":
    start_worker()