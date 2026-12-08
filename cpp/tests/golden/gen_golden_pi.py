"""Golden vectors for the pi_optimization behaviours of demo_paddle.py: plate normalisation, weighted
voting with relock / re-verification, stitch gates + split, the OCR budget and the frame budget.

Imported by gen_golden.py; every expected value comes from running the original Python functions.
"""
import copy

ALNUM = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
PLATES = ["KA01AB1234", "MH12DE1432", "DL8CAF5030", "TN09BZ0001", "KA05MN9876", "UP32CD0042",
          "22BH1234AB", "GJ01X1234", "XX99ZZ0000", "MH12DE1433"]
CONFUSE = {"O": "0", "0": "O", "I": "1", "1": "I", "B": "8", "8": "B", "S": "5", "5": "S",
           "Z": "2", "2": "Z", "G": "6", "6": "G", "D": "0", "Q": "0", "L": "1", "4": "A"}


def noisy(plate, rnd):
    chars = list(plate)
    for _ in range(rnd.choice([0, 0, 1, 1, 2, 3])):
        i = rnd.randrange(len(chars))
        chars[i] = CONFUSE.get(chars[i], rnd.choice(ALNUM))
    if rnd.random() < 0.25:
        chars.insert(rnd.randrange(len(chars) + 1), rnd.choice(ALNUM))
    if rnd.random() < 0.2 and len(chars) > 3:
        chars.pop(rnd.randrange(len(chars)))
    if rnd.random() < 0.15:
        chars.insert(0, rnd.choice(ALNUM))
    if rnd.random() < 0.15:
        chars.append(rnd.choice(ALNUM))
    return "".join(chars)


def gen_normalize(ns, rnd, reset_config):
    variants = [
        {}, {"plate_allow_bh": True}, {"plate_validate_state_code": True}, {"plate_max_trim": 0},
        {"plate_max_trim": 1}, {"plate_max_trim": 3}, {"plate_positional_fix": False},
        {"plate_positional_fix": False, "plate_allow_bh": True},
        {"plate_regex": r"^[A-Z]{2}[0-9]{2}[A-Z]{2}[0-9]{4}$"},
        {"plate_allow_bh": True, "plate_validate_state_code": True, "plate_max_trim": 3},
    ]
    out = []
    for overrides in variants:
        reset_config(ns, **overrides)
        cases = []
        for i in range(160):
            if i % 5 == 4:
                text = "".join(rnd.choice(ALNUM) for _ in range(rnd.randint(3, 13)))
            else:
                text = noisy(rnd.choice(PLATES), rnd)
            res = ns["resolve_plate_read"](text)
            cases.append({"in": text, "expected": None if res is None else [res[0], res[1]]})
        out.append({"config": overrides, "cases": cases})
    reset_config(ns)
    return out


def gen_edit_distance(ns, rnd):
    cases = []
    for _ in range(300):
        a = "".join(rnd.choice("ABC12") for _ in range(rnd.randint(0, 12)))
        b = "".join(rnd.choice("ABC12") for _ in range(rnd.randint(0, 12)))
        cases.append({"a": a, "b": b, "expected": ns["plate_edit_distance"](a, b)})
    return cases


def snapshot_votes(state):
    return {
        "locked": state.locked_plate,
        "has_plate": state.has_plate,
        "needs_reverify": state.needs_reverify,
        "split_pending": state.split_pending,
        "candidates": [[k, v["score"], v["count"]] for k, v in state.plate_candidates.items()],
        "stitch": [[k, v["score"], v["count"]] for k, v in state.stitch_candidates.items()],
    }


VOTER_VARIANTS = [
    {}, {"plate_lock_score": 0.8},
    {"plate_min_agreeing_reads": 2, "plate_lock_score": 0.8},
    {"plate_min_agreeing_reads": 3},
    {"plate_relock_ratio": 0.5, "plate_lock_score": 0.8},
    {"plate_relock_ratio": 1.0, "plate_min_agreeing_reads": 2, "plate_lock_score": 0.8},
    {"stitch_split_on_plate_conflict": True, "plate_lock_score": 0.8, "plate_min_agreeing_reads": 2},
    {"stitch_split_on_plate_conflict": True, "plate_lock_score": 0.8, "stitch_conflict_min_edits": 1},
]


def gen_voter(ns, rnd, reset_config):
    out = []
    pool = PLATES[:4] + ["KA01AB1234"] * 3 + [None, None]
    for overrides in VOTER_VARIANTS:
        cfg = reset_config(ns, **overrides)
        scenarios = []
        for _ in range(40):
            state = ns["VehicleState"](stable_id="x", camera_id="c", track_id=1, first_seen=0, last_seen=0)
            ops = []
            now = 100.0
            for _ in range(32):
                r = rnd.random()
                if r < 0.78:
                    plate = rnd.choice(pool)
                    if plate and rnd.random() < 0.2:  # a near-miss of the same plate
                        plate = plate[:-1] + rnd.choice("0123456789")
                    weight = round(rnd.uniform(0.1, 1.0), 2) if plate else 0.0
                    ret = ns["get_smoothed_plate"](state, plate, weight)
                    ops.append({"op": "read", "plate": plate, "w": weight, "ret": ret})
                elif r < 0.88:
                    state.has_plate = True
                    ops.append({"op": "published"})
                else:
                    now += 1.0
                    if cfg.stitch_split_on_plate_conflict and state.locked_plate:
                        state.needs_reverify = True
                        state.stitch_candidates = {}
                        state.stitched_at = now
                        state.split_pending = False
                        state.ocr_reads = 0
                    ops.append({"op": "stitch", "now": now})
                ops[-1]["after"] = snapshot_votes(state)
            scenarios.append(ops)
        out.append({"config": overrides, "scenarios": scenarios})
    reset_config(ns)
    return out


REGISTRY_VARIANTS = [
    {},
    {"stitch_exclude_live": True},
    {"stitch_min_score": 0.0},
    {"stitch_exclude_live": True, "stitch_min_score": 0.1, "stitch_split_on_plate_conflict": True,
     "plate_lock_score": 0.8, "plate_min_agreeing_reads": 2, "stitch_conflict_min_edits": 2,
     "ocr_every_n_frames": 3, "ocr_after_lock_every_n": 4, "ocr_max_reads_per_track": 9},
    {"plate_lock_score": 0.8, "ocr_after_lock_every_n": 0, "ocr_every_n_frames": 2,
     "stitch_split_on_plate_conflict": True, "stitch_conflict_min_edits": 1},
]


def gen_registry(ns, counter, rnd, reset_config):
    """Scripted multi-vehicle scenarios mirroring the callback's bookkeeping, ALPR budget and split."""
    out = []
    for overrides in REGISTRY_VARIANTS:
        cfg = reset_config(ns, **overrides)
        scenarios = []
        for sc in range(24):
            ns["active_vehicles"].clear()
            counter["n"] = 0
            frames = []
            fw, fh = 1280, 720
            vehicles = []
            for vi in range(rnd.randint(1, 4)):
                vehicles.append({
                    "cam": rnd.choice(["camA", "camA", "camB"]),
                    "x": rnd.randint(50, 900), "y": rnd.randint(50, 500),
                    "dx": rnd.randint(-6, 6), "dy": rnd.randint(-4, 4),
                    "w": rnd.randint(60, 200), "h": rnd.randint(50, 150),
                    "track": 100 * (vi + 1), "cls": rnd.choice(["car", "suv", "bus", "motorcycle", "truck"]),
                    "start": rnd.randint(0, 5), "end": rnd.randint(25, 70),
                    "plate": rnd.choice(PLATES[:4]),
                })
            now = 1000.0
            for step in range(80):
                now = round(now + 0.2 + (rnd.choice([0, 0, 0, 12.0]) if step % 17 == 16 else 0), 3)
                for sid in [s for s, st in ns["active_vehicles"].items()
                            if now - st.last_seen > cfg.track_grace_sec]:
                    del ns["active_vehicles"][sid]
                present = [v for v in vehicles if v["start"] <= step <= v["end"]]
                for v in present:
                    v["x"] += v["dx"]
                    v["y"] += v["dy"]
                    if step == 30 and sc % 2 == 0:
                        v["track"] += 1  # tracker re-assigns an id mid-way: stitching must kick in
                        if rnd.random() < 0.6:  # a different car took over the box: reads will disagree
                            v["plate"] = rnd.choice([p for p in PLATES[:5] if p != v["plate"]])
                obs_list, expected = [], []
                for v in present:
                    # Class noise only once a clear majority exists: on an exact tie Python's max() over a
                    # set depends on the process hash seed, which no port can (or should) reproduce.
                    v["n"] = v.get("n", 0) + 1
                    noisy_class = v["n"] >= 6 and v["n"] - v.get("last_noise", 0) >= 6 and rnd.random() < 0.3
                    if noisy_class:
                        v["last_noise"] = v["n"]
                    cls = rnd.choice(["car", "bus", "unknown"]) if noisy_class else v["cls"]
                    bbox = [v["x"], v["y"], v["x"] + v["w"], v["y"] + v["h"]]
                    category = None if cls == "unknown" else cls
                    live_ids = frozenset(u["track"] for u in present if u["cam"] == v["cam"])
                    sid = ns["get_stable_vehicle_id"](v["cam"], v["track"], tuple(bbox), category, now, fw,
                                                      fh, live_ids)
                    st = ns["active_vehicles"].get(sid)
                    if st is None:
                        st = ns["VehicleState"](stable_id=sid, camera_id=v["cam"], track_id=v["track"],
                                                first_seen=now, last_seen=now,
                                                bbox_x1=bbox[0], bbox_y1=bbox[1], bbox_x2=bbox[2], bbox_y2=bbox[3])
                        ns["active_vehicles"][sid] = st
                    else:
                        st.last_seen = now
                        st.track_id = v["track"]
                        st.bbox_x1, st.bbox_y1, st.bbox_x2, st.bbox_y2 = bbox
                    st.category_buffer.append(category)
                    if len(st.category_buffer) > cfg.category_buffer_size:
                        st.category_buffer.pop(0)
                    st.final_category = max(set(st.category_buffer), key=st.category_buffer.count)
                    counts = sorted((st.category_buffer.count(c) for c in set(st.category_buffer)), reverse=True)
                    tie = len(counts) > 1 and counts[0] == counts[1]

                    st.frames_seen += 1
                    skip = ns["ocr_skip_reason"](st)
                    read = None
                    split = False
                    if skip is None:
                        st.last_ocr_frame = st.frames_seen
                        st.ocr_reads += 1
                        if rnd.random() < 0.8:
                            plate = noisy(v["plate"], rnd) if rnd.random() < 0.2 else v["plate"]
                            # the callback only feeds valid plates; invalid ones are "no read"
                            res = ns["resolve_plate_read"](plate)
                            plate = res[0] if res else None
                        else:
                            plate = None
                        weight = round(rnd.uniform(0.2, 1.0), 2) if plate else 0.0
                        read = {"plate": plate, "w": weight}
                        ns["get_smoothed_plate"](st, plate, weight)
                        if st.split_pending:
                            st = ns["split_stitched_vehicle"](st, now)
                            sid = st.stable_id
                            split = True
                    obs_list.append({"camera": v["cam"], "track": v["track"], "bbox": bbox,
                                     "category": category, "now": now, "fw": fw, "fh": fh,
                                     "live": sorted(live_ids), "read": read})
                    expected.append({"stable_id": sid, "final_category": st.final_category,
                                     "category_tie": tie, "skip": skip, "split": split,
                                     "locked": st.locked_plate, "ocr_reads": st.ocr_reads,
                                     "frames_seen": st.frames_seen, "track_id": st.track_id})
                frames.append({"now": now, "obs": obs_list, "expected": expected,
                               "active": [[s.stable_id, s.track_id, s.locked_plate] for s in ns["active_vehicles"].values()]})
            scenarios.append({"frames": frames})
        ns["active_vehicles"].clear()
        out.append({"config": overrides, "scenarios": scenarios})
    reset_config(ns)
    return out


FRAME_VARIANTS = [
    {}, {"max_frame_lag_sec": 1.5}, {"detect_every_n_frames": 3}, {"target_fps": 4.0},
    {"max_frame_lag_sec": 1.0, "detect_every_n_frames": 2, "target_fps": 3.0},
]


def gen_frame_budget(ns, rnd, reset_config):
    out = []
    for overrides in FRAME_VARIANTS:
        reset_config(ns, **overrides)
        steps, now = [], 5000.0
        for _ in range(80):
            now = round(now + rnd.choice([0.05, 0.1, 0.2, 0.4, 0.4]), 3)
            cam = rnd.choice(["camA", "camB"])
            ts = round(now - rnd.choice([0.0, 0.1, 0.5, 1.2, 2.5]), 3)
            steps.append({"cam": cam, "ts": ts, "now": now,
                          "expected": ns["frame_drop_reason"](cam, ts, now)})
        out.append({"config": overrides, "steps": steps})
    reset_config(ns)
    return out
