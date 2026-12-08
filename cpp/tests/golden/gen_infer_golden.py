"""Phase 4 reference data: what the Python worker's models produce on fixed inputs.

Creates the image fixtures (video frames + synthetic number plates) and records the results of
the ORIGINAL code paths (PaddleDetectionEngine, PaddleOCR recognition) so the C++ engines can be
compared against them. Run inside the sentinel-cpp-tools image (see scripts/dev.ps1 golden-infer).
"""
import ast
import json
import os
import random

import cv2
import numpy as np
import paddle.inference as paddle_infer
from paddleocr import PaddleOCR

SRC = "/src/cpp/tests/golden/reference/demo_paddle.py"
FIX = "/src/cpp/tests/fixtures"
VIDEO = "/src/videos/india_crossroads_test.mp4"
W = "/src/cpp/weights"
PLATES = ["KA01AB1234", "MH12DE1432", "DL8CAF5030", "TN09BZ0001", "GJ05CD7890", "UP32GH4567",
          "HR26DK8337", "RJ14CV0002"]

tree = ast.parse(open(SRC, encoding="utf-8").read())
cls = [n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == "PaddleDetectionEngine"][0]
mod = ast.Module(body=[cls], type_ignores=[])
ast.fix_missing_locations(mod)
ns = {"os": os, "np": np, "cv2": cv2, "paddle_infer": paddle_infer}
exec(compile(mod, SRC, "exec"), ns)
Engine = ns["PaddleDetectionEngine"]


def make_fixtures():
    os.makedirs(f"{FIX}/frames", exist_ok=True)
    os.makedirs(f"{FIX}/plates", exist_ok=True)
    cap = cv2.VideoCapture(VIDEO)
    total = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    frames = []
    for k, fi in enumerate(np.linspace(30, total - 30, 8).astype(int)):
        cap.set(cv2.CAP_PROP_POS_FRAMES, int(fi))
        ok, frame = cap.read()
        assert ok
        img = cv2.resize(frame, (1280, 720))
        path = f"{FIX}/frames/frame{k}.jpg"
        cv2.imwrite(path, img, [cv2.IMWRITE_JPEG_QUALITY, 90])
        frames.append(path)

    rnd = random.Random(7)
    plates = []
    for k, text in enumerate(PLATES):
        w, h = rnd.choice([(260, 70), (300, 80), (220, 64)])
        bg = rnd.choice([(255, 255, 255), (235, 250, 255), (245, 245, 245)])
        img = np.full((h, w, 3), bg, dtype=np.uint8)
        cv2.rectangle(img, (2, 2), (w - 3, h - 3), (30, 30, 30), 2)
        scale = 0.9 * h / 70
        (tw, th), _ = cv2.getTextSize(text, cv2.FONT_HERSHEY_DUPLEX, scale, 2)
        cv2.putText(img, text, ((w - tw) // 2, (h + th) // 2), cv2.FONT_HERSHEY_DUPLEX, scale,
                    (20, 20, 20), 2, cv2.LINE_AA)
        if k % 2:
            img = cv2.GaussianBlur(img, (3, 3), 0)
        noise = np.random.RandomState(k).normal(0, 4, img.shape)
        img = np.clip(img.astype(float) + noise, 0, 255).astype(np.uint8)
        path = f"{FIX}/plates/plate{k}.png"
        cv2.imwrite(path, img)
        plates.append((path, text))
    return frames, plates


def sample_indices(n, k=24):
    r = random.Random(11)
    return sorted(r.sample(range(n), k))


def main():
    frames, plates = make_fixtures()
    e1 = Engine(f"{W}/stage1_vehicle", device="CPU", cpu_threads=4, target_size=640)
    e2 = Engine(f"{W}/stage2_plate", device="CPU", cpu_threads=4, target_size=640)

    out = {"frames": [], "plates": []}
    for path in frames:
        img = cv2.imread(path)  # decode the committed JPEG, exactly what C++ will decode
        tensor, scale, _ = e1.preprocess(img)
        flat = tensor.reshape(-1)
        idx = sample_indices(flat.size)
        dets = e1.predict(img, threshold=0.5)
        crops = []
        for (x1, y1, x2, y2, conf, c) in dets[:4]:  # first few vehicles
            pw, ph = int((x2 - x1) * 0.10), int((y2 - y1) * 0.10)  # worker's crop padding
            cx1, cy1 = max(0, x1 - pw), max(0, y1 - ph)
            cx2, cy2 = min(img.shape[1], x2 + pw), min(img.shape[0], y2 + ph)
            plate_dets = e2.predict(img[cy1:cy2, cx1:cx2], threshold=0.2)
            crops.append({"rect": [cx1, cy1, cx2, cy2],
                          "plates": [[int(v) if i != 4 else float(v) for i, v in enumerate(p)] for p in plate_dets]})
        out["frames"].append({
            "path": os.path.relpath(path, f"{FIX}/.."),
            "size": [img.shape[1], img.shape[0]],
            "scale_factor": [float(scale[0][0]), float(scale[0][1])],
            "tensor_sum": float(flat.astype(np.float64).sum()),
            "tensor_samples": [[int(i), float(flat[i])] for i in idx],
            "stage1": [[int(v) if i != 4 else float(v) for i, v in enumerate(d)] for d in dets],
            "crops": crops,
        })

    ocr = PaddleOCR(use_angle_cls=False, lang="en", det=False, rec=True, show_log=False)
    for path, text in plates:
        img = cv2.imread(path)
        res = ocr.ocr(img, det=False, rec=True, cls=False)
        data = res
        while isinstance(data, (list, tuple)) and len(data) == 1:
            data = data[0]
        out["plates"].append({"path": os.path.relpath(path, f"{FIX}/.."), "truth": text,
                              "text": str(data[0]), "conf": float(data[1])})

    with open("/src/cpp/tests/golden/golden_infer.json", "w", encoding="utf-8") as fh:
        json.dump(out, fh, indent=1)
    n_boxes = sum(len(f["stage1"]) for f in out["frames"])
    n_plate_boxes = sum(len(c["plates"]) for f in out["frames"] for c in f["crops"])
    print("frames", len(out["frames"]), "vehicle boxes", n_boxes, "plate boxes on crops", n_plate_boxes)
    for p in out["plates"]:
        print(f"  OCR truth={p['truth']:<11} python={p['text']:<11} conf={p['conf']:.4f}")


if __name__ == "__main__":
    main()
