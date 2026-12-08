"""Phase 5 reference: run the REAL `callback` of demo_paddle.py end to end.

RabbitMQ (pika) is replaced by a stub, time.time() by a scripted clock and uuid4 by deterministic
counters; everything else (Paddle models, PaddleOCR, supervision ByteTrack/NMS, stable ids, plate
voting, publish gate) is the unmodified worker code. For every frame we record the events the
worker published and a snapshot of its internal state; the C++ pipeline must reproduce both.

Two cameras are interleaved; the second one jumps ahead in time so vehicles expire and the
per-camera trackers are garbage collected, like in production. Synthetic number plates are drawn
onto the vehicles so the plate path (stage 2 + OCR + voting) is exercised too.

Run inside the sentinel-cpp-tools image: dev.ps1 golden-e2e
"""
import cv2  # noqa: E402  (must precede paddle: see docs/MIGRATION_PHASES.md)
import base64
import contextlib
import importlib.util
import io
import json
import argparse
import os
import sys
import types

import numpy as np

SRC = "/src/cpp/tests/golden/reference/demo_paddle.py"
VIDEO = "/src/videos/india_crossroads_test.mp4"
OUT_DIR = "/src/cpp/tests/fixtures_e2e"          # frames: git-ignored (large, derived from the video)
OUT_JSON = "/src/cpp/tests/golden/golden_e2e.json"  # expectations: committed (small)
W = "/src/cpp/weights"

REAL_PLATES = False  # --real: use the footage as is (no synthetic plates drawn onto vehicles)

PLATE_TEXT = {"camA": "KA01AB1234", "camB": "MH12DE1432"}

os.environ.update({
    "RABBITMQ_URL": "amqp://stub:stub@localhost:5672/",
    "STAGE1_MODEL_DIR": f"{W}/stage1_vehicle",
    "STAGE2_MODEL_DIR": f"{W}/stage2_plate",
    "USE_GPU": "0",
})
for _arg in sys.argv[1:]:  # --env=KEY=VALUE: worker settings, applied before the module is imported
    if _arg.startswith("--env="):
        _key, _, _value = _arg[len("--env="):].partition("=")
        os.environ[_key] = _value

# ---- stub pika so the module imports and the callback can run without a broker --------------
pika = types.ModuleType("pika")
pika.BasicProperties = lambda **kw: types.SimpleNamespace(**kw)
pika.URLParameters = lambda url: None
pika.BlockingConnection = lambda params: None
pika.exceptions = types.SimpleNamespace(AMQPConnectionError=OSError, ConnectionClosedByBroker=OSError)
sys.modules["pika"] = pika

with contextlib.redirect_stdout(io.StringIO()):
    spec = importlib.util.spec_from_file_location("demo_paddle", SRC)
    demo = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(demo)


# ---- deterministic clock and ids ------------------------------------------------------------
class Clock:
    now = 0.0

    @staticmethod
    def time():
        return Clock.now

    @staticmethod
    def sleep(_):
        pass

    @staticmethod
    def perf_counter():  # stage timers only feed the [STATS] log line
        import time as _real
        return _real.perf_counter()


class Uuids:
    vehicle = 0
    event = 0

    class _U:
        @property
        def hex(self):  # accessed once per brand-new vehicle: uuid.uuid4().hex[:8]
            Uuids.vehicle += 1
            return f"{Uuids.vehicle:08x}" + "0" * 24

        def __str__(self):  # str(uuid.uuid4()) for the event envelope
            Uuids.event += 1
            return f"event-{Uuids.event}"

    @staticmethod
    def uuid4():
        return Uuids._U()


demo.time = Clock
demo.uuid = Uuids


class FakeChannel:
    def __init__(self):
        self.published = []

    def basic_ack(self, delivery_tag=None):
        pass

    def basic_publish(self, exchange, routing_key, body, properties=None):
        assert routing_key == demo.PUBLISH_KEY
        self.published.append(json.loads(body))


# ---- frame sequences with synthetic plates ---------------------------------------------------
def draw_plate(img, box, text):
    x1, y1, x2, y2 = box
    vw, vh = x2 - x1, y2 - y1
    if vw < 60:
        return
    pw = max(130, int(0.60 * vw))  # larger than a real plate: keeps the OCR input legible
    ph = int(pw / 3.6)
    px = x1 + (vw - pw) // 2
    py = y2 - int(0.20 * vh) - ph // 2
    if px < 0 or py < 0 or px + pw > img.shape[1] or py + ph > img.shape[0]:
        return
    cv2.rectangle(img, (px, py), (px + pw, py + ph), (245, 245, 245), -1)
    cv2.rectangle(img, (px, py), (px + pw, py + ph), (30, 30, 30), 2)
    (tw1, th1), _ = cv2.getTextSize(text, cv2.FONT_HERSHEY_DUPLEX, 1.0, 2)
    scale = min(0.72 * pw / tw1, 0.60 * ph / th1)  # text keeps a margin inside the plate
    (tw, th), _ = cv2.getTextSize(text, cv2.FONT_HERSHEY_DUPLEX, scale, 2)
    cv2.putText(img, text, (px + (pw - tw) // 2, py + (ph + th) // 2), cv2.FONT_HERSHEY_DUPLEX,
                scale, (20, 20, 20), 2, cv2.LINE_AA)


def read_frames(start, count, step, cam):
    cap = cv2.VideoCapture(VIDEO)
    out = []
    for k in range(count):
        cap.set(cv2.CAP_PROP_POS_FRAMES, start + k * step)
        ok, frame = cap.read()
        assert ok
        img = cv2.resize(frame, (1280, 720))
        with contextlib.redirect_stdout(io.StringIO()):
            vehicles = [b for b in demo.stage1_model.predict(img, threshold=0.5) if b[5] in demo.VEHICLE_CLASSES]
        for (x1, y1, x2, y2, _c, _cls) in ([] if REAL_PLATES else vehicles):
            draw_plate(img, (x1, y1, x2, y2), PLATE_TEXT[cam])
        ok, buf = cv2.imencode(".jpg", img, [cv2.IMWRITE_JPEG_QUALITY, 90])
        assert ok
        out.append(buf.tobytes())
    return out


def snapshot():
    states = []
    for st in demo.active_vehicles.values():
        states.append({
            "stable_id": st.stable_id, "camera_id": st.camera_id, "track_id": st.track_id,
            "first_seen": st.first_seen, "last_seen": st.last_seen,
            "bbox": [st.bbox_x1, st.bbox_y1, st.bbox_x2, st.bbox_y2],
            "final_category": st.final_category, "locked_plate": st.locked_plate,
            "published_initial": st.published_initial, "has_plate": st.has_plate,
            "last_published": st.last_published,
            "plate_candidates": {k: v["score"] for k, v in st.plate_candidates.items()},
        })
    return states


def main():
    global VIDEO, OUT_DIR, OUT_JSON, REAL_PLATES
    ap = argparse.ArgumentParser(description="Record the real Python worker callback over frame sequences.")
    ap.add_argument("--video", default=VIDEO)
    ap.add_argument("--out-dir", default=OUT_DIR, help="frames directory (git-ignored)")
    ap.add_argument("--out-json", default=OUT_JSON, help="expected events")
    ap.add_argument("--env", action="append", default=[], help="KEY=VALUE worker setting (repeatable)")
    ap.add_argument("--reuse-frames", action="store_true",
                    help="read the frames already in --out-dir instead of rendering them again")
    ap.add_argument("--real", action="store_true",
                    help="shadow mode: real footage with real plates, nothing drawn onto it")
    args = ap.parse_args()
    VIDEO, OUT_DIR, OUT_JSON, REAL_PLATES = args.video, args.out_dir, args.out_json, args.real
    os.makedirs(OUT_DIR, exist_ok=True)
    N = 70
    frames = None if args.reuse_frames else {
        "camA": read_frames(30, N, 6, "camA"), "camB": read_frames(600, N, 6, "camB")}

    # (camera, index, wall-clock seconds): interleaved for 40 steps, then A alone, then B after a
    # 15 s jump (everything expires, trackers are garbage collected).
    plan = []
    for k in range(40):
        plan.append(("camA", k, 1000.0 + 0.2 * k))
        plan.append(("camB", k, 1000.0 + 0.2 * k + 0.1))
    for k in range(40, N):
        plan.append(("camA", k, 1000.0 + 0.2 * k))
    t_end = 1000.0 + 0.2 * (N - 1)
    for j, k in enumerate(range(40, N)):
        plan.append(("camB", k, t_end + 15.0 + 0.2 * j))

    # Diagnostics only (wrappers record calls, behaviour is unchanged).
    stats = {"stage2_calls": 0, "stage2_plates": 0, "ocr_calls": 0, "ocr_reads": []}
    real_predict = demo.stage2_model.predict
    real_ocr = demo.ocr_engine.ocr

    def traced_predict(*a, **kw):
        res = real_predict(*a, **kw)
        stats["stage2_calls"] += 1
        stats["stage2_plates"] += len(res)
        return res

    def traced_ocr(*a, **kw):
        res = real_ocr(*a, **kw)
        stats["ocr_calls"] += 1
        stats["ocr_reads"].append(res)
        return res

    demo.stage2_model.predict = traced_predict
    demo.ocr_engine.ocr = traced_ocr

    chan = FakeChannel()
    records = []
    for n, (cam, k, now) in enumerate(plan):
        name = f"frame{n:03d}_{cam}.jpg"
        if frames is None:
            with open(f"{OUT_DIR}/{name}", "rb") as fh:
                jpg = fh.read()
        else:
            jpg = frames[cam][k]
            with open(f"{OUT_DIR}/{name}", "wb") as fh:
                fh.write(jpg)
        body = json.dumps({"camera_id": cam, "timestamp": now,
                           "frame_data": base64.b64encode(jpg).decode()})
        Clock.now = now
        before = len(chan.published)
        with contextlib.redirect_stdout(io.StringIO()):
            demo.callback(chan, types.SimpleNamespace(delivery_tag=n), None, body)
        events = chan.published[before:]
        for e in events:
            e.pop("frame_data", None)  # pass-through, large; checked separately in C++
        records.append({"file": name, "camera_id": cam, "timestamp": now, "events": events,
                        "state": snapshot(), "trackers": sorted(demo.camera_trackers.keys())})

    config = demo.app_config.model_dump()
    with open(OUT_JSON, "w", encoding="utf-8") as fh:
        json.dump({"config": config, "frames": records}, fh, separators=(",", ":"))

    n_events = sum(len(r["events"]) for r in records)
    locked = {s["stable_id"]: s["locked_plate"] for r in records for s in r["state"] if s["locked_plate"]}
    plate_events = sum(1 for r in records for e in r["events"] for d in e["detections"] if "license_plate" in d)
    max_active = max(len(r["state"]) for r in records)
    print(f"callbacks={len(records)} events={n_events} vehicles_with_locked_plate={len(locked)} "
          f"plate_in_events={plate_events} max_active={max_active}")
    print("locked plates:", sorted(set(locked.values())))
    print(f"stage2 calls={stats['stage2_calls']} plate boxes={stats['stage2_plates']} "
          f"ocr calls={stats['ocr_calls']}")
    print("sample OCR reads:", [str(r)[:60] for r in stats["ocr_reads"][:6]])


if __name__ == "__main__":
    main()
