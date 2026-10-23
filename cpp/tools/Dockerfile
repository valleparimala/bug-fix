# Offline tooling image (NOT a runtime image): PaddlePaddle + PaddleOCR + supervision, used only to
#   - export the Paddle weights to ONNX            (scripts/dev.ps1 export)
#   - record the golden test vectors from the reference Python worker   (golden, golden-infer, golden-e2e)
# Nothing here ships: the production images are docker/Dockerfile.edge and docker/Dockerfile.worker.
#   docker build -f cpp/tools/Dockerfile -t sentinel-cpp-tools cpp/tools        (or: dev.ps1 tools-image)
FROM python:3.12-slim

WORKDIR /app

RUN apt-get update && apt-get install -y --no-install-recommends \
    libgl1 \
    libglib2.0-0 \
    libgomp1 \
    && rm -rf /var/lib/apt/lists/*

RUN pip install --no-cache-dir --upgrade pip setuptools wheel

COPY requirements.txt /app/requirements.txt
RUN pip install --no-cache-dir -r /app/requirements.txt

# CPU PaddlePaddle
RUN pip install --no-cache-dir paddlepaddle==2.6.2
