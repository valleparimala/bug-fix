#!/usr/bin/env bash
# Converts the Paddle models to ONNX for the C++ runtime (OpenVINO reads ONNX directly).
# Runs INSIDE the sentinel-ai-inference image (it has paddle + paddleocr); use dev.ps1 export.
#   in : /src/internal/inference/weights/stage{1_vehicle,2_plate}  + PaddleOCR en rec model
#   out: /src/cpp/models/{stage1_vehicle,stage2_plate,ocr_rec}.onnx  and en_dict.txt
set -euo pipefail
OUT=/src/cpp/models
W=/src/internal/inference/weights
mkdir -p "$OUT"

# 1) PaddleOCR downloads its English recognition model on first use. Do this BEFORE installing
#    the converter: installing onnx/paddle2onnx changes native libs and crashes paddle's loader.
# NOTE: `import cv2` must come first. In this image importing paddle before cv2 breaks a native
# library (zlib) and crashes; the worker only works because it imports cv2 first.
python - <<'EOF'
import cv2  # noqa: F401
from paddleocr import PaddleOCR
PaddleOCR(use_angle_cls=False, lang="en", det=False, rec=True, show_log=False)
EOF
REC=/root/.paddleocr/whl/rec/en/en_PP-OCRv4_rec_infer
ls "$REC"

# 2) Convert.
pip install -q "paddle2onnx==1.2.9" "onnx<1.17" 2>&1 | tail -1
# Detectors: export, then CUT THE GRAPH BEFORE NMS. The built-in NMS ends in a Squeeze whose rank
# depends on the number of detections; OpenVINO's CPU plugin rejects that, and NPUs (RKNN) cannot
# run NMS at all. The model now outputs boxes [1,N,4] and scores [1,C,N]; C++ does the NMS
# (src/vision/MulticlassNms.cpp, parameters 0.7 / 0.01 / 1000 / 300 as in the original graph).
for s in stage1_vehicle stage2_plate; do
  paddle2onnx --model_dir "$W/$s" --model_filename model.pdmodel --params_filename model.pdiparams \
      --save_file "/tmp/$s.full.onnx" --opset_version 14 --enable_onnx_checker True 2>&1 | tail -1
  python - "$s" <<'EOF'
import sys, onnx
from onnx import numpy_helper
s = sys.argv[1]
src, dst = f"/tmp/{s}.full.onnx", f"/src/cpp/models/{s}.onnx"
m = onnx.load(src)
nms = [n for n in m.graph.node if n.op_type == "NonMaxSuppression"][0]
consts = {n.output[0]: numpy_helper.to_array(n.attribute[0].t) for n in m.graph.node if n.op_type == "Constant"}
params = [float(consts[i].reshape(-1)[0]) for i in nms.input[2:5]]
assert params == [1000.0, 0.7, 0.01] or abs(params[1] - 0.7) < 1e-6, f"NMS parameters changed: {params}"
print(f"{s}: NMS max_per_class={params[0]:.0f} iou={params[1]:.2f} score={params[2]:.2f} (hard-coded in C++)")
onnx.utils.extract_model(src, dst, ["image", "scale_factor"], [nms.input[0], nms.input[1]])
print(f"{s}: wrote {dst} with outputs boxes={nms.input[0]} scores={nms.input[1]}")
EOF
done
paddle2onnx --model_dir "$REC" --model_filename inference.pdmodel --params_filename inference.pdiparams \
    --save_file "$OUT/ocr_rec.onnx" --opset_version 14 --enable_onnx_checker True 2>&1 | tail -2

# Character dictionary used by the CTC decoder (PaddleOCR, Apache-2.0).
cp /usr/local/lib/python3.12/site-packages/paddleocr/ppocr/utils/en_dict.txt "$OUT/en_dict.txt"
ls -la "$OUT"
