"""Generate golden test vectors by running the *original* Python functions.

The pure-logic parts of cpp/tests/golden/reference/demo_paddle.py are extracted with `ast` (so the
model-loading, cv2, paddle and pika imports are never executed) and exec'd in a sandbox
namespace. The C++ tests then replay these vectors and must produce identical results.

Run (see cpp/scripts/dev.ps1 golden):
    python gen_golden.py --source /src/cpp/tests/golden/reference/demo_paddle.py --out golden.json
"""
import argparse
import ast
import json
import math
import os
import random
import types

import gen_golden_pi as pi

KEEP_ASSIGNS = {
    "DEFAULT_PLATE_REGEX", "BH_PLATE_PATTERN", "INDIAN_STATE_CODES", "_LAYOUT_TO_DIGIT",
    "_LAYOUT_TO_LETTER", "_camera_frame_count", "_camera_last_processed", "VEHICLE_CLASSES", "TALL_VEHICLE_CATEGORIES",
    "VEHICLE_SIZE_GROUP", "_DIGIT_POSITIONS", "_LETTER_POSITIONS", "_TO_DIGIT", "_TO_LETTER",
    "active_vehicles",
}
KEEP_DEFS = {
    "AppConfig", "VehicleState", "compatible_class", "bbox_iou", "_plate_candidate_info",
    "choose_plate_candidate", "get_stable_vehicle_id", "get_category", "to_percentage",
    "sanitize_plate_text", "get_smoothed_plate", "_plate_layouts", "_apply_layout", "_is_valid_plate",
    "normalize_plate", "resolve_plate_read", "plate_edit_distance", "_add_vote",
    "split_stitched_vehicle", "ocr_skip_reason", "frame_drop_reason",
}
PRELUDE = """
import re, uuid, time, os
import numpy as np
from dataclasses import dataclass, field
from typing import Dict, List, Optional
from pydantic import ValidationError
from pydantic_settings import BaseSettings, SettingsConfigDict
"""


def load_reference(source_path):
    tree = ast.parse(open(source_path, encoding="utf-8").read())
    body = []
    for node in tree.body:
        if isinstance(node, ast.Assign):
            names = {t.id for t in node.targets if isinstance(t, ast.Name)}
            if names & KEEP_ASSIGNS:
                body.append(node)
        elif isinstance(node, ast.AnnAssign):  # e.g. `active_vehicles: Dict[...] = {}`
            if isinstance(node.target, ast.Name) and node.target.id in KEEP_ASSIGNS:
                body.append(node)
        elif isinstance(node, (ast.FunctionDef, ast.ClassDef)) and node.name in KEEP_DEFS:
            body.append(node)
    found = {n.name for n in body if hasattr(n, "name")}
    missing = KEEP_DEFS - found
    if missing:
        raise SystemExit(f"reference functions not found in source: {sorted(missing)}")
    module = ast.Module(body=body, type_ignores=[])
    ast.fix_missing_locations(module)

    ns = {}
    exec(PRELUDE, ns)
    # Deterministic uuid4 so brand-new vehicle ids are reproducible: 00000001, 00000002, ...
    counter = {"n": 0}

    class _U:
        def __init__(self, n):
            self.hex = f"{n:08x}" + "0" * 24

    def fake_uuid4():
        counter["n"] += 1
        return _U(counter["n"])

    ns["uuid"] = types.SimpleNamespace(uuid4=fake_uuid4)
    exec(compile(module, source_path, "exec"), ns)
    os.environ.setdefault("RABBITMQ_URL", "amqp://guest:guest@localhost:5672/")
    reset_config(ns)
    return ns, counter


def reset_config(ns, **overrides):
    """Fresh AppConfig (+ the derived module-level values demo_paddle sets after constructing it)."""
    cfg = ns["AppConfig"]()
    cfg.stage1_target_size = cfg.stage1_target_size or cfg.preprocess_target_size
    cfg.stage2_target_size = cfg.stage2_target_size or cfg.preprocess_target_size
    for key, value in overrides.items():
        setattr(cfg, key, value)
    ns["app_config"] = cfg
    ns["INDIAN_PLATE_PATTERN"] = ns["re"].compile(cfg.plate_regex)
    ns["_camera_frame_count"].clear()
    ns["_camera_last_processed"].clear()
    return cfg


def gen_config(ns):
    return reset_config(ns).model_dump()


def gen_iou(ns, rnd):
    cases = []
    f = ns["bbox_iou"]
    for _ in range(300):
        a = [rnd.randint(0, 200) for _ in range(4)]
        b = [rnd.randint(0, 200) for _ in range(4)]
        cases.append({"a": a, "b": b, "expected": f(a, b)})
    for a, b in [([0, 0, 10, 10], [0, 0, 10, 10]), ([0, 0, 0, 0], [0, 0, 0, 0]),
                 ([5, 5, 1, 1], [0, 0, 10, 10]), ([0, 0, 10, 10], [10, 10, 20, 20])]:
        cases.append({"a": a, "b": b, "expected": f(a, b)})
    return cases


def gen_pct(ns, rnd):
    cases = []
    f = ns["to_percentage"]
    for _ in range(300):
        w, h = rnd.choice([(1280, 720), (1920, 1080), (640, 480), (800, 600)])
        x1, y1 = rnd.randint(0, w - 2), rnd.randint(0, h - 2)
        x2, y2 = rnd.randint(x1 + 1, w), rnd.randint(y1 + 1, h)
        cases.append({"in": [h, w, x1, y1, x2, y2], "expected": list(f(h, w, x1, y1, x2, y2))})
    return cases


def gen_text(ns, rnd):
    alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    confusables = "OIBSZG0125 86"
    clean_cases, sanitize_cases, match_cases = [], [], []
    for _ in range(300):
        n = rnd.choice([3, 8, 9, 10, 10, 10, 10, 11])
        pool = alphabet if rnd.random() < 0.5 else confusables.replace(" ", "")
        s = "".join(rnd.choice(pool) for _ in range(n))
        sanitize_cases.append({"in": s, "expected": ns["sanitize_plate_text"](s)})
    for raw in ["ka 01-ab 1234", "KA01AB1234", " mh12 de 1432 ", "", "--", "ab_cd.99", "a1b2c3"]:
        clean_cases.append({"in": raw, "expected": "".join(e for e in raw if e.isalnum()).upper()})
    plates = ["KA01AB1234", "MH12DE1432", "DL8CAF5030", "TN09BZ0001", "KA01A1234", "K01AB1234",
              "KA01ABCD1234", "KA011AB1234", "ka01ab1234", "KA01AB123", "KA01AB12345", "",
              "AB12CDE3456", "AB1CDE3456", "A01AB1234", "KAO1AB1234"]
    for p in plates:
        match_cases.append({"in": p, "expected": bool(ns["INDIAN_PLATE_PATTERN"].match(p))})
    return clean_cases, sanitize_cases, match_cases


def gen_choose(ns, rnd):
    import numpy as np
    cases = []
    f = ns["choose_plate_candidate"]
    for i in range(400):
        vw, vh = rnd.choice([(400, 300), (800, 600), (200, 150), (1000, 400)])
        plates = []
        for _ in range(rnd.randint(0, 4)):
            pw = rnd.randint(5, max(6, vw // 3))
            ph = rnd.randint(3, max(4, vh // 4))
            x1, y1 = rnd.randint(0, max(0, vw - pw)), rnd.randint(0, max(0, vh - ph))
            conf = round(rnd.uniform(0.1, 0.99), 2)
            plates.append([x1, y1, x1 + pw, y1 + ph, conf, 16])
        if i % 20 == 0 and plates:  # exact-tie candidates: first one must win
            plates.append(list(plates[0]))
        res = f(np.zeros((vh, vw, 3), dtype=np.uint8), [tuple(p) for p in plates])
        cases.append({"vehicle": [vw, vh], "plates": plates,
                      "expected": None if res is None else list(res)})
    return cases


def gen_gate(ns, rnd):
    """Mirrors callback lines 593-609 (the gate is inline there, not a function)."""
    cases = []
    cfg = ns["app_config"]
    for heartbeat in (0.0, 2.0):
        for _ in range(40):
            cfg.event_heartbeat_seconds = heartbeat
            st = ns["VehicleState"](stable_id="x", camera_id="c", track_id=1, first_seen=100.0, last_seen=0)
            now, steps = 100.0, []
            for _ in range(30):
                now = round(now + rnd.choice([0.2, 0.2, 0.5, 1.0]), 3)
                has_plate = rnd.random() < 0.3 or (steps and steps[-1]["has_plate"] and rnd.random() < 0.7)
                publish = False
                time_alive = now - st.first_seen
                if time_alive >= cfg.new_track_maturity_sec and not st.published_initial:
                    st.published_initial = True
                    st.has_plate = has_plate
                    st.last_published = now
                    publish = True
                elif has_plate and not st.has_plate:
                    st.has_plate = True
                    st.last_published = now
                    publish = True
                elif cfg.event_heartbeat_seconds > 0 and (now - st.last_published) > cfg.event_heartbeat_seconds:
                    st.last_published = now
                    publish = True
                steps.append({"now": now, "has_plate": bool(has_plate), "expected": publish})
            cases.append({"heartbeat": heartbeat, "first_seen": 100.0, "steps": steps})
    cfg.event_heartbeat_seconds = 0.0
    return cases


def gen_nms(rnd, min_w, min_h):
    """sv.Detections.with_nms(0.3, class_agnostic=True) + the worker's 40x40 size gate."""
    import numpy as np
    import supervision as sv
    cases = []
    for _ in range(400):
        n = rnd.randint(1, 12)  # <= 16 so numpy's argsort is the stable insertion sort
        cx, cy = rnd.randint(100, 500), rnd.randint(100, 300)
        boxes, confs, cls = [], [], []
        for _ in range(n):
            w, h = rnd.randint(8, 200), rnd.randint(8, 160)
            x1 = cx + rnd.randint(-60, 60)
            y1 = cy + rnd.randint(-40, 40)
            boxes.append([x1, y1, x1 + w, y1 + h])
            confs.append(round(rnd.uniform(0.3, 0.99), 2))  # rounding creates exact ties
            cls.append(rnd.randint(1, 15))
        det = sv.Detections(xyxy=np.array(boxes), confidence=np.array(confs), class_id=np.array(cls),
                            data={"idx": np.arange(n)})
        det = det.with_nms(threshold=0.3, class_agnostic=True)
        kept = [int(i) for i in det.data["idx"]]
        gated = [i for i in kept
                 if (boxes[i][2] - boxes[i][0]) >= min_w and (boxes[i][3] - boxes[i][1]) >= min_h]
        cases.append({"boxes": boxes, "conf": confs, "cls": cls, "kept": kept, "gated": gated,
                      "min_w": min_w, "min_h": min_h})
    return cases


def gen_assignment(rnd):
    import numpy as np
    from supervision.tracker.byte_tracker import matching
    from scipy.optimize import linear_sum_assignment
    cases = []
    for _ in range(300):
        r, c = rnd.randint(1, 9), rnd.randint(1, 9)
        cost = [[rnd.random() for _ in range(c)] for _ in range(r)]
        thresh = rnd.choice([0.4, 0.5, 0.7, 0.8])
        ri, ci = linear_sum_assignment(np.array(cost))
        m, ua, ub = matching.linear_assignment(np.array(cost), thresh)
        cases.append({
            "cost": cost, "thresh": thresh,
            "lsa": [[int(a), int(b)] for a, b in zip(ri, ci)],
            "matches": [[int(a), int(b)] for a, b in m],
            "unmatched_rows": sorted(int(x) for x in ua),
            "unmatched_cols": sorted(int(x) for x in ub),
        })
    return cases


def gen_tracking(rnd):
    """Moving-object scenarios through the real sv.ByteTrack with the worker's parameters."""
    import numpy as np
    import supervision as sv
    from supervision.tracker.byte_tracker.basetrack import BaseTrack
    from supervision.tracker.byte_tracker.core import STrack

    scenarios = []
    for sc in range(40):
        BaseTrack.reset_counter()
        STrack.reset_external_counter()
        cams = rnd.choice([1, 2, 2])
        trackers = [sv.ByteTrack(track_activation_threshold=0.5, lost_track_buffer=90,
                                 minimum_matching_threshold=0.4, frame_rate=5) for _ in range(cams)]
        objs = []
        for cam in range(cams):
            for _ in range(rnd.randint(2, 7)):
                w, h = rnd.randint(50, 220), rnd.randint(40, 160)
                objs.append({"cam": cam, "x": rnd.uniform(0, 900), "y": rnd.uniform(0, 500),
                             "vx": rnd.uniform(-14, 14), "vy": rnd.uniform(-8, 8), "w": w, "h": h,
                             "start": rnd.randint(0, 20), "end": rnd.randint(40, 70),
                             "gap": rnd.randint(25, 60) if rnd.random() < 0.35 else None})
        frames = []
        for t in range(70):
            for cam in range(cams):
                dets = []
                for o in objs:
                    if o["cam"] != cam or not (o["start"] <= t <= o["end"]):
                        continue
                    o["x"] += o["vx"]
                    o["y"] += o["vy"]
                    if o["gap"] is not None and o["gap"] <= t < o["gap"] + 4:
                        continue  # occlusion gap: track goes Lost, may be re-found
                    if rnd.random() < 0.06:
                        continue  # missed detection
                    jx, jy = rnd.uniform(-3, 3), rnd.uniform(-3, 3)
                    x1, y1 = int(o["x"] + jx), int(o["y"] + jy)
                    conf = round(rnd.uniform(0.2, 0.97), 2)
                    dets.append([x1, y1, x1 + o["w"], y1 + o["h"], conf, rnd.randint(1, 15)])
                for _ in range(rnd.choice([0, 0, 0, 1])):  # clutter / false positives
                    x1, y1 = rnd.randint(0, 1000), rnd.randint(0, 600)
                    dets.append([x1, y1, x1 + rnd.randint(40, 120), y1 + rnd.randint(40, 100),
                                 round(rnd.uniform(0.2, 0.9), 2), rnd.randint(1, 15)])
                rnd.shuffle(dets)
                if not dets:
                    continue  # the worker only calls the tracker when it has detections
                arr = np.array(dets, dtype=float)
                det = sv.Detections(xyxy=arr[:, :4].astype(int), confidence=arr[:, 4],
                                    class_id=arr[:, 5].astype(int), data={"idx": np.arange(len(dets))})
                out = trackers[cam].update_with_detections(det)
                ids = []
                if len(out) > 0:
                    ids = [[int(i), int(tid)] for i, tid in zip(out.data["idx"], out.tracker_id)]
                frames.append({"cam": cam, "dets": dets, "out": ids})
        scenarios.append({"cams": cams, "frames": frames})
    return scenarios


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seed", type=int, default=20261022)
    args = ap.parse_args()

    import contextlib
    import io

    ns, counter = load_reference(args.source)
    rnd = random.Random(args.seed)
    # The reference prints "[ID CONTINUITY]" lines when stitching; keep our output clean.
    quiet = contextlib.redirect_stdout(io.StringIO())
    quiet.__enter__()
    clean_c, sanitize_c, match_c = gen_text(ns, rnd)
    golden = {
        "source": os.path.basename(args.source),
        "seed": args.seed,
        "config_defaults": gen_config(ns),
        "iou": gen_iou(ns, rnd),
        "pct": gen_pct(ns, rnd),
        "clean": clean_c,
        "sanitize": sanitize_c,
        "plate_match": match_c,
        "choose": gen_choose(ns, rnd),
        "voter": pi.gen_voter(ns, rnd, reset_config),
        "registry": pi.gen_registry(ns, counter, rnd, reset_config),
        "normalize": pi.gen_normalize(ns, rnd, reset_config),
        "edit_distance": pi.gen_edit_distance(ns, rnd),
        "frame_budget": pi.gen_frame_budget(ns, rnd, reset_config),
        "gate": gen_gate(ns, rnd),
        "nms": gen_nms(rnd, ns["app_config"].min_box_w, ns["app_config"].min_box_h),
        "assignment": gen_assignment(rnd),
        "tracking": gen_tracking(rnd),
    }
    quiet.__exit__(None, None, None)
    with open(args.out, "w", encoding="utf-8") as fh:
        json.dump(golden, fh, separators=(",", ":"))
    print("wrote", args.out, {k: len(v) for k, v in golden.items() if isinstance(v, list)})


if __name__ == "__main__":
    main()
