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
from collections import defaultdict
from contextlib import contextmanager
from dataclasses import dataclass, field
from typing import Dict, List, Optional
from pydantic import ValidationError
from pydantic_settings import BaseSettings, SettingsConfigDict

# Strict Indian ALPR Pattern: 2 Letters -> 1-2 Digits -> 1-2 Letters -> 4 Digits
DEFAULT_PLATE_REGEX = r"^[A-Z]{2}[0-9]{1,2}[A-Z]{1,3}[0-9]{4}$"
# Bharat (BH) series: YY BH #### XX
BH_PLATE_PATTERN = re.compile(r"^[0-9]{2}BH[0-9]{4}[A-Z]{1,2}$")

INDIAN_STATE_CODES = {
    "AN", "AP", "AR", "AS", "BR", "CG", "CH", "DD", "DL", "DN", "GA", "GJ", "HP", "HR",
    "JH", "JK", "KA", "KL", "LA", "LD", "MH", "ML", "MN", "MP", "MZ", "NL", "OD", "OR",
    "PB", "PY", "RJ", "SK", "TG", "TN", "TR", "TS", "UA", "UK", "UP", "WB",
}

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
    min_box_w: int = 20
    min_box_h: int = 20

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
    min_plate_pct_w: int = 1
    min_plate_pct_h: int = 1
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

    # OCR budget (defaults = OCR on every frame, no crop gates)
    ocr_every_n_frames: int = 1
    ocr_after_lock_every_n: int = 1      # 0 = stop OCR once a plate is locked
    ocr_max_reads_per_track: int = 0     # 0 = unlimited
    ocr_min_crop_w: int = 0
    ocr_min_crop_h: int = 0
    ocr_min_sharpness: float = 0.0       # Laplacian variance; 0 = disabled
    ocr_cpu_threads: Optional[int] = None  # None = PaddleOCR default

    # Plate validation / correction (defaults = legacy 10-char sanitizer + DEFAULT_PLATE_REGEX)
    plate_regex: str = DEFAULT_PLATE_REGEX
    plate_positional_fix: bool = True
    plate_allow_bh: bool = False
    plate_validate_state_code: bool = False
    plate_max_trim: int = 2
    plate_edit_penalty: float = 1.0      # vote weight multiplier per corrected/trimmed char

    # Plate locking
    plate_min_agreeing_reads: int = 1
    plate_relock_ratio: float = 0.0      # 0 = locks are permanent

    # Stitch gates (defaults = accept anything passing the IoU/distance gates)
    stitch_min_score: float = -1.0
    stitch_exclude_live: bool = False
    stitch_split_on_plate_conflict: bool = False
    stitch_conflict_min_edits: int = 3

    # Frame budget
    detect_every_n_frames: int = 1
    target_fps: float = 0.0              # 0 = disabled
    max_frame_lag_sec: float = 0.0       # 0 = disabled
    stage1_target_size: Optional[int] = None  # None = PREPROCESS_TARGET_SIZE
    stage2_target_size: Optional[int] = None  # None = PREPROCESS_TARGET_SIZE

    # Logging
    stats_log_interval_sec: float = 1.0  # 0 = disabled

try:
    app_config = AppConfig()
    DEVICE = "GPU" if app_config.use_gpu else "CPU"
    app_config.stage1_target_size = app_config.stage1_target_size or app_config.preprocess_target_size
    app_config.stage2_target_size = app_config.stage2_target_size or app_config.preprocess_target_size
    for _size_name in ("preprocess_target_size", "stage1_target_size", "stage2_target_size"):
        if getattr(app_config, _size_name) % 32 != 0:
            raise ValueError(f"{_size_name.upper()} must be a multiple of 32")
    INDIAN_PLATE_PATTERN = re.compile(app_config.plate_regex)
except (ValidationError, ValueError, re.error) as e:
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

    # OCR budget
    frames_seen: int = 0
    last_ocr_frame: int = 0
    ocr_reads: int = 0

    # Post-stitch plate re-verification
    needs_reverify: bool = False
    stitch_candidates: Dict[str, dict] = field(default_factory=dict)
    stitched_at: float = 0.0
    split_pending: bool = False

    # Publish State
    published_initial: bool = False
    has_plate: bool = False
    last_published: float = 0.0


active_vehicles: Dict[str, VehicleState] = {}

# Per-interval counters and stage timings for the [STATS] log line.
class PipelineStats:
    def __init__(self):
        self.reset(time.time())

    def reset(self, now):
        self.window_start = now
        self.counts = defaultdict(int)
        self.seconds = defaultdict(float)
        self.calls = defaultdict(int)

    def count(self, key):
        self.counts[key] += 1

    @contextmanager
    def timer(self, stage):
        t0 = time.perf_counter()
        try:
            yield
        finally:
            self.seconds[stage] += time.perf_counter() - t0
            self.calls[stage] += 1

    def _avg_ms(self, stage):
        n = self.calls[stage]
        return f"{self.seconds[stage] / n * 1000:.0f}x{n}" if n else "-"

    def maybe_log(self, now):
        interval = app_config.stats_log_interval_sec
        elapsed = now - self.window_start
        if interval <= 0 or elapsed < interval:
            return
        c = self.counts
        print(
            f"[STATS] in={c['frames_in'] / elapsed:.1f}fps proc={c['frames_proc'] / elapsed:.1f}fps "
            f"drop(stride={c['drop_stride']} lag={c['drop_lag']} fps={c['drop_fps']}) "
            f"tracks={len(active_vehicles)} ocr={self.calls['ocr']} "
            f"skip(lock={c['skip_lock']} stride={c['skip_stride']} small={c['skip_small']} "
            f"blur={c['skip_blur']} cap={c['skip_cap']}) "
            f"avg_ms decode={self._avg_ms('decode')} det={self._avg_ms('det')} trk={self._avg_ms('track')} "
            f"plate={self._avg_ms('plate')} ocr={self._avg_ms('ocr')} frame={self._avg_ms('frame')}",
            flush=True,
        )
        self.reset(now)


stats = PipelineStats()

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
    target_size=app_config.stage1_target_size,
)

print("[!] Initializing Stage 2 License Plate Detector (PP-YOLOE Fine-Tuned)...")
stage2_model = PaddleDetectionEngine(
    app_config.stage2_model_dir, device=DEVICE,
    gpu_memory_mb=app_config.gpu_memory_mb, cpu_threads=app_config.cpu_threads,
    target_size=app_config.stage2_target_size,
)

print("[!] Initializing Stage 3 PaddleOCR (Recognition-Only CRNN)...")
_ocr_kwargs = {}
if app_config.ocr_cpu_threads:
    _ocr_kwargs["cpu_threads"] = app_config.ocr_cpu_threads
ocr_engine = PaddleOCR(use_angle_cls=False, lang="en", det=False, rec=True, show_log=False, **_ocr_kwargs)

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
def get_stable_vehicle_id(camera_id, track_id, bbox, category, now, frame_w, frame_h, live_track_ids=frozenset()):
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
        # Never steal a state whose own track is still visible this frame.
        if app_config.stitch_exclude_live and (state.last_seen >= now or state.track_id in live_track_ids):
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

    if best_sid is not None and best_score < app_config.stitch_min_score:
        print(f"[ID CONTINUITY] Track {track_id} not stitched to {best_sid} (score: {best_score:.2f} < {app_config.stitch_min_score:.2f})", flush=True)
        best_sid = None

    if best_sid is not None:
        print(f"[ID CONTINUITY] Track {track_id} stitched to stable vehicle {best_sid} (score: {best_score:.2f})", flush=True)
        state = active_vehicles[best_sid]
        # A new track brings no reads, so a locked plate must be re-confirmed by this track's own reads.
        if app_config.stitch_split_on_plate_conflict and state.locked_plate:
            state.needs_reverify = True
            state.stitch_candidates = {}
            state.stitched_at = now
            state.split_pending = False
            state.ocr_reads = 0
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

# Layout-aware correction: try every Indian plate layout that fits the read's
# length, coerce each char to its slot type (letter/digit), keep the cheapest valid one.
_LAYOUT_TO_DIGIT = {'O': '0', 'D': '0', 'Q': '0', 'I': '1', 'L': '1', 'B': '8', 'S': '5', 'Z': '2', 'G': '6'}
_LAYOUT_TO_LETTER = {'0': 'O', '1': 'I', '8': 'B', '5': 'S', '2': 'Z', '6': 'G', '4': 'A'}

def _plate_layouts(n):
    # Ordered so ties prefer the most common layout (2-letter series, 4-digit number).
    layouts = []
    for series_len in (2, 1, 3):
        for number_len in (4, 3, 2, 1):
            if 4 + series_len + number_len == n:
                layouts.append(("LLDD" + "L" * series_len + "D" * number_len, False))
    if app_config.plate_allow_bh:
        for suffix_len in (2, 1):
            if 8 + suffix_len == n:
                layouts.append(("DDLLDDDD" + "L" * suffix_len, True))
    return layouts

def _apply_layout(text, layout):
    out, subs = [], 0
    for ch, slot in zip(text, layout):
        if slot == 'D':
            if ch.isdigit():
                out.append(ch)
            elif ch in _LAYOUT_TO_DIGIT:
                out.append(_LAYOUT_TO_DIGIT[ch])
                subs += 1
            else:
                return None, 0
        else:
            if ch.isalpha():
                out.append(ch)
            elif ch in _LAYOUT_TO_LETTER:
                out.append(_LAYOUT_TO_LETTER[ch])
                subs += 1
            else:
                return None, 0
    return ''.join(out), subs

def _is_valid_plate(plate, is_bh):
    if is_bh:
        return bool(BH_PLATE_PATTERN.match(plate))
    if not INDIAN_PLATE_PATTERN.match(plate):
        return False
    return not app_config.plate_validate_state_code or plate[:2] in INDIAN_STATE_CODES

def normalize_plate(text):
    """Returns (plate, edits) for the cheapest valid reading of `text`, or None."""
    best = None
    max_trim = max(0, app_config.plate_max_trim)
    for lead in range(max_trim + 1):
        for trail in range(max_trim + 1 - lead):
            sub = text[lead:len(text) - trail]
            for layout, is_bh in _plate_layouts(len(sub)):
                plate, subs = _apply_layout(sub, layout)
                if plate is None or not _is_valid_plate(plate, is_bh):
                    continue
                edits = subs + lead + trail
                if best is None or edits < best[1]:
                    best = (plate, edits)
    return best

def resolve_plate_read(clean_text):
    """Returns (plate, edits) when the OCR text is a usable plate, else None."""
    if app_config.plate_positional_fix:
        return normalize_plate(clean_text)
    fixed = sanitize_plate_text(clean_text)
    return (fixed, 0) if INDIAN_PLATE_PATTERN.match(fixed) else None

def plate_edit_distance(a, b):
    prev = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cur = [i]
        for j, cb in enumerate(b, 1):
            cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
        prev = cur
    return prev[-1]

def _add_vote(candidates, plate, weight):
    data = candidates.setdefault(plate, {"score": 0.0, "count": 0})
    data["score"] += weight
    data["count"] += 1

# ── 4. Only ever return a plate once it's actually locked. Previously this
def get_smoothed_plate(state: VehicleState, plate: Optional[str], weight: float):
    min_reads = app_config.plate_min_agreeing_reads

    # Stitched onto a locked state: this track's own reads must confirm the plate.
    if state.needs_reverify:
        if plate:
            _add_vote(state.stitch_candidates, plate, weight)
            top = max(state.stitch_candidates, key=lambda k: state.stitch_candidates[k]["count"])
            if state.stitch_candidates[top]["count"] >= min_reads:
                if plate_edit_distance(top, state.locked_plate) >= app_config.stitch_conflict_min_edits:
                    state.split_pending = True
                else:
                    print(f" [PLATE REVERIFIED] Track {state.track_id} confirmed {state.locked_plate} after stitch", flush=True)
                    state.needs_reverify = False
                    state.stitch_candidates = {}
        return state.locked_plate

    if state.locked_plate and app_config.plate_relock_ratio <= 0:
        return state.locked_plate

    if plate:
        _add_vote(state.plate_candidates, plate, weight)

    if state.locked_plate:
        locked_score = state.plate_candidates[state.locked_plate]["score"]
        challengers = [k for k in state.plate_candidates if k != state.locked_plate]
        if challengers:
            best = max(challengers, key=lambda k: state.plate_candidates[k]["score"])
            data = state.plate_candidates[best]
            if data["count"] >= min_reads and data["score"] >= app_config.plate_relock_ratio * locked_score:
                print(f" [PLATE RELOCKED] Track {state.track_id}: {state.locked_plate} -> {best} "
                      f"(Score: {data['score']:.2f} vs {locked_score:.2f}, reads: {data['count']})", flush=True)
                state.locked_plate = best
                state.has_plate = False  # re-publish with the corrected plate
        return state.locked_plate

    if state.plate_candidates:
        best_plate = max(state.plate_candidates.keys(), key=lambda k: state.plate_candidates[k]["score"])
        data = state.plate_candidates[best_plate]

        if data["score"] >= app_config.plate_lock_score and data["count"] >= min_reads:
            state.locked_plate = best_plate
            print(f" [PLATE LOCKED] Track {state.track_id} locked to {best_plate} (Score: {data['score']:.2f}, reads: {data['count']})", flush=True)
            return state.locked_plate

    return None

def split_stitched_vehicle(state: VehicleState, now):
    """Detaches the current track from a stitched state whose plate it contradicts."""
    new_state = VehicleState(
        stable_id=f"{state.camera_id}_{uuid.uuid4().hex[:8]}", camera_id=state.camera_id,
        track_id=state.track_id, first_seen=state.stitched_at or now, last_seen=now,
        bbox_x1=state.bbox_x1, bbox_y1=state.bbox_y1, bbox_x2=state.bbox_x2, bbox_y2=state.bbox_y2,
        category_buffer=list(state.category_buffer), final_category=state.final_category,
        plate_candidates=state.stitch_candidates,
        frames_seen=state.frames_seen, last_ocr_frame=state.last_ocr_frame, ocr_reads=state.ocr_reads,
    )
    print(f"[ID CONTINUITY] Track {state.track_id} split from {state.stable_id} ({state.locked_plate}) "
          f"to {new_state.stable_id}: reads disagree ({', '.join(new_state.plate_candidates)})", flush=True)
    # The old state keeps its plate and expires normally; it no longer owns this track.
    state.track_id = -1
    state.needs_reverify = False
    state.split_pending = False
    state.stitch_candidates = {}
    active_vehicles[new_state.stable_id] = new_state
    get_smoothed_plate(new_state, None, 0.0)
    return new_state

def ocr_skip_reason(state: VehicleState):
    """Why stage2+OCR should be skipped for this vehicle on this frame, or None."""
    cap = app_config.ocr_max_reads_per_track
    if cap > 0 and state.ocr_reads >= cap:
        return "cap"
    since_last = state.frames_seen - state.last_ocr_frame
    if state.locked_plate and not state.needs_reverify:
        every_n = app_config.ocr_after_lock_every_n
        return None if every_n > 0 and since_last >= every_n else "lock"
    if state.ocr_reads > 0 and since_last < app_config.ocr_every_n_frames:
        return "stride"
    return None

_camera_frame_count: Dict[str, int] = {}
_camera_last_processed: Dict[str, float] = {}

def frame_drop_reason(camera_id, timestamp, now):
    """Why a frame should be dropped before decoding ('lag'/'stride'/'fps'), or None."""
    if app_config.max_frame_lag_sec > 0:
        try:
            lag = now - float(timestamp)
        except (TypeError, ValueError):
            lag = 0.0
        if lag > app_config.max_frame_lag_sec:
            return "lag"
    if app_config.detect_every_n_frames > 1:
        count = _camera_frame_count.get(camera_id, 0)
        _camera_frame_count[camera_id] = count + 1
        if count % app_config.detect_every_n_frames != 0:
            return "stride"
    if app_config.target_fps > 0:
        last = _camera_last_processed.get(camera_id)
        if last is not None and now - last < 1.0 / app_config.target_fps:
            return "fps"
        _camera_last_processed[camera_id] = now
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
    with stats.timer("plate"):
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

    # OCR budget gates. A rejected crop does not use up the vehicle's OCR stride slot.
    crop_h, crop_w = plate_crop.shape[:2]
    if crop_w < app_config.ocr_min_crop_w or crop_h < app_config.ocr_min_crop_h:
        stats.count("skip_small")
        return None
    sharpness = cv2.Laplacian(cv2.cvtColor(plate_crop, cv2.COLOR_BGR2GRAY), cv2.CV_64F).var()
    if sharpness < app_config.ocr_min_sharpness:
        stats.count("skip_blur")
        return None

    state.last_ocr_frame = state.frames_seen
    state.ocr_reads += 1

    # STAGE 3: PaddleOCR CRNN Text Extraction
    try:
        with stats.timer("ocr"):
            ocr_result = ocr_engine.ocr(plate_crop, det=False, rec=True, cls=False)

        data = None
        if ocr_result:
            data = ocr_result
            while isinstance(data, (list, tuple)) and len(data) == 1:
                data = data[0]

        # Ensure we reached the actual text and confidence pair
        if isinstance(data, (list, tuple)) and len(data) == 2:
            raw_text = data[0]
            ocr_conf = float(data[1])

            clean_text = ''.join(e for e in str(raw_text) if e.isalnum()).upper()

            if len(clean_text) >= app_config.min_ocr_text_len and ocr_conf >= app_config.ocr_min_conf:
                resolved = resolve_plate_read(clean_text)
                if resolved is None:
                    print(f" [OCR REJECT] Track {state.track_id}: '{clean_text}' (OCR Conf: {ocr_conf:.2f}, sharp: {sharpness:.0f})", flush=True)
                    return get_smoothed_plate(state, None, 0.0)
                plate, edits = resolved
                shown = clean_text if plate == clean_text else f"{clean_text} -> {plate}"
                print(f" [OCR READ] Track {state.track_id}: '{shown}' (OCR Conf: {ocr_conf:.2f}, edits: {edits}, sharp: {sharpness:.0f})", flush=True)
                return get_smoothed_plate(state, plate, ocr_conf * (app_config.plate_edit_penalty ** edits))
        else:
            print(f"[!] Unrecognized OCR structure: {data}", flush=True)
    except Exception as e:
        print(f"[!] OCR Exception for Track {state.track_id}: {e}", flush=True)

    return get_smoothed_plate(state, None, 0.0)

# ── 6. RABBITMQ CONSUMER & WORKER ──
def callback(ch, method, properties, body):
    frame_t0 = None
    try:
        msg = json.loads(body)
        camera_id = msg.get("camera_id")
        timestamp = msg.get("timestamp", time.time())

        # Frame budget: drop before paying for base64/JPEG decode.
        stats.count("frames_in")
        drop_reason = frame_drop_reason(camera_id, timestamp, time.time())
        if drop_reason:
            stats.count(f"drop_{drop_reason}")
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return
        frame_t0 = time.perf_counter()

        with stats.timer("decode"):
            frame_bytes = base64.b64decode(msg["frame_data"])
            nparr = np.frombuffer(frame_bytes, np.uint8)
            img = cv2.imdecode(nparr, cv2.IMREAD_COLOR)

        if img is None:
            ch.basic_ack(delivery_tag=method.delivery_tag)
            return

        stats.count("frames_proc")
        img_h, img_w, _ = img.shape
        detections = []
        situations = set()

        # STAGE 1: Pure PP-YOLOE Vehicle Detection
        with stats.timer("det"):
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
                with stats.timer("track"):
                    tracked_detections = tracker.update_with_detections(sv_detections)
                live_track_ids = {int(t) for t in (tracked_detections.tracker_id if tracked_detections.tracker_id is not None else []) if t is not None}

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

                    stable_id = get_stable_vehicle_id(camera_id, track_id, (x1, y1, x2, y2), raw_category, current_time, img_w, img_h, live_track_ids)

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

                    state.frames_seen += 1
                    if pct_w >= app_config.min_plate_pct_w and pct_h >= app_config.min_plate_pct_h:
                        skip_reason = ocr_skip_reason(state)
                        if skip_reason:
                            stats.count(f"skip_{skip_reason}")
                        else:
                            process_cascaded_alpr(img, (x1, y1, x2, y2), state)
                            if state.split_pending:
                                state = split_stitched_vehicle(state, current_time)
                                stable_id = state.stable_id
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
    finally:
        if frame_t0 is not None:
            stats.seconds["frame"] += time.perf_counter() - frame_t0
            stats.calls["frame"] += 1
        stats.maybe_log(time.time())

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