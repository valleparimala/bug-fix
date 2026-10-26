#!/bin/bash
# Runs inside python:3.12: install the RKNN converter (x86_64 wheel) and convert + simulate the models.
set -e
B=https://raw.githubusercontent.com/airockchip/rknn-toolkit2/v2.3.0/rknn-toolkit2/packages/x86_64
mkdir -p /tmp/w && cd /tmp/w
curl -fsSL -o req.txt "$B/requirements_cp312-2.3.0.txt"
echo "--- requirements:"; cat req.txt | head -30
for i in 1 2 3 4; do pip install -q --no-cache-dir -r req.txt && break; echo "pip retry $i"; sleep 5; done
curl -fSL --retry 3 -o rknn_toolkit2-2.3.0-cp312-cp312-manylinux_2_17_x86_64.manylinux2014_x86_64.whl "$B/rknn_toolkit2-2.3.0-cp312-cp312-manylinux_2_17_x86_64.manylinux2014_x86_64.whl"
ls -la *.whl
for i in 1 2 3 4; do pip install -q --no-cache-dir ./rknn_toolkit2-*.whl opencv-python-headless onnxruntime && break; echo "pip retry $i"; sleep 5; done
pip install -q "setuptools<81" "onnx==1.16.2"
python -c "from rknn.api import RKNN; print('rknn-toolkit2 import ok')"
cd /src/cpp && python scripts/export_rknn.py --report /tmp/rknn_report.json
cp /tmp/rknn_report.json /src/cpp/models/rknn_report.json
ls -la /src/cpp/models
