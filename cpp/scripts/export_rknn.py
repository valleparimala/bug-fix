"""Convert the ONNX models to RKNN for the Rockchip NPU (RK3588) and check them in the PC simulator.

Runs inside a container with rknn-toolkit2 (see dev.ps1 export-rknn). For every model it
  1. loads the ONNX file with fixed input shapes (the NPU needs static shapes),
  2. builds an RKNN model (float16 by default; INT8 with --quantize and a calibration set),
  3. runs the RKNN *simulator* and the original ONNX on the same real inputs and compares outputs.
The comparison is what tells us whether the NPU build can be trusted before it ever sees a board.

Inputs mirror the C++ preprocessing: detectors get `image` (1,3,640,640 float, RGB/255) and
`scale_factor`; the OCR recogniser gets (1,3,48,320) normalised to [-1, 1].
"""
import argparse
import json
import os
import sys

import cv2
import numpy as np
import onnxruntime as ort
from rknn.api import RKNN

HERE = os.path.dirname(os.path.abspath(__file__))
FIX = os.path.join(HERE, "..", "tests", "fixtures")

MODELS = {
    "stage1_vehicle": {"inputs": ["image", "scale_factor"], "shapes": [[1, 3, 640, 640], [1, 2]]},
    "stage2_plate": {"inputs": ["image", "scale_factor"], "shapes": [[1, 3, 640, 640], [1, 2]]},
    "ocr_rec": {"inputs": ["x"], "shapes": [[1, 3, 48, 320]]},
}


def detector_inputs(path, size=640):
    img = cv2.imread(path)
    h, w = img.shape[:2]
    rgb = cv2.cvtColor(img, cv2.COLOR_BGR2RGB)
    t = cv2.resize(rgb, (size, size)).astype(np.float32) / 255.0
    return [np.expand_dims(t.transpose(2, 0, 1), 0).astype(np.float32),
            np.array([[size / h, size / w]], dtype=np.float32)]


def ocr_input(path, height=48, width=320):
    img = cv2.imread(path)
    h, w = img.shape[:2]
    resized_w = min(int(np.ceil(height * w / float(h))), width)
    r = cv2.resize(img, (resized_w, height)).astype(np.float32).transpose(2, 0, 1) / 255.0
    r = (r - 0.5) / 0.5
    pad = np.zeros((3, height, width), dtype=np.float32)
    pad[:, :, :resized_w] = r
    return [pad[None]]


def sample_inputs(name):
    if name == "ocr_rec":
        return [ocr_input(os.path.join(FIX, "plates", f"plate{i}.png")) for i in range(4)]
    return [detector_inputs(os.path.join(FIX, "frames", f"frame{i}.jpg")) for i in (0, 3, 6)]


def compare(name, onnx_path, rknn, samples):
    sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
    names = [i.name for i in sess.get_inputs()]
    report = []
    for inputs in samples:
        ref = sess.run(None, dict(zip(names, inputs)))
        got = rknn.inference(inputs=inputs, data_format=["nchw"] * len(inputs))
        entry = {}
        if name == "ocr_rec":
            ref_idx, got_idx = ref[0].argmax(-1), np.asarray(got[0]).reshape(ref[0].shape).argmax(-1)
            entry["argmax_agreement"] = float((ref_idx == got_idx).mean())
            entry["max_abs_diff"] = float(np.abs(ref[0] - np.asarray(got[0]).reshape(ref[0].shape)).max())
        else:
            boxes_ref, scores_ref = ref[0], ref[1]
            boxes_got = np.asarray(got[0]).reshape(boxes_ref.shape)
            scores_got = np.asarray(got[1]).reshape(scores_ref.shape)
            entry["max_box_diff_px"] = float(np.abs(boxes_ref - boxes_got).max())
            entry["max_score_diff"] = float(np.abs(scores_ref - scores_got).max())
            hot_ref = scores_ref > 0.5
            hot_got = scores_got > 0.5
            entry["confident_cells_ref"] = int(hot_ref.sum())
            entry["confident_cells_match"] = int((hot_ref & hot_got).sum())
        report.append(entry)
    return report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--models", default=os.path.join(HERE, "..", "models"))
    ap.add_argument("--platform", default="rk3588")
    ap.add_argument("--only", nargs="*", default=list(MODELS))
    ap.add_argument("--quantize", action="store_true", help="INT8 (needs --calib-dir images)")
    ap.add_argument("--report", default=None)
    args = ap.parse_args()

    results = {}
    for name in args.only:
        spec = MODELS[name]
        onnx_path = os.path.join(args.models, f"{name}.onnx")
        out_path = os.path.join(args.models, f"{name}.rknn")
        print(f"== {name}: ONNX -> RKNN ({args.platform}, {'int8' if args.quantize else 'float16'})", flush=True)
        rknn = RKNN(verbose=False)
        rknn.config(target_platform=args.platform)  # no mean/std: the C++ code feeds normalised floats
        if rknn.load_onnx(model=onnx_path, inputs=spec["inputs"], input_size_list=spec["shapes"]) != 0:
            sys.exit(f"{name}: load_onnx failed")
        if rknn.build(do_quantization=args.quantize) != 0:
            sys.exit(f"{name}: build failed")
        if rknn.export_rknn(out_path) != 0:
            sys.exit(f"{name}: export failed")
        if rknn.init_runtime() != 0:  # no target -> PC simulator
            sys.exit(f"{name}: simulator init failed")
        results[name] = {"file": out_path, "size_mb": round(os.path.getsize(out_path) / 1e6, 1),
                         "checks": compare(name, onnx_path, rknn, sample_inputs(name))}
        print(json.dumps(results[name], indent=1), flush=True)
        rknn.release()
    if args.report:
        with open(args.report, "w") as fh:
            json.dump(results, fh, indent=1)


if __name__ == "__main__":
    main()
