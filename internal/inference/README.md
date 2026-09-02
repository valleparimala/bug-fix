## 🛠️ Step-by-Step Installation

### 1. Navigate and Initialize the Environment
Open your terminal, navigate to the inference directory, create a fresh Python 3.12 virtual environment, and activate it:

```bash
cd internal/inference
python3.12 -m venv venv
source venv/bin/activate  # On Windows: venv\Scripts\activate

###2. Download Model Weights
Download the required model files from GitHub Releases and place them inside the weights/ directory (e.g., weights/stage1_vehicle and weights/stage2_plate). Base model files will be downloaded automatically by the PaddlePaddle package.

###3. Install Standard Dependencies
Install the core vision utilities and message brokers from your requirements file:
pip install -r requirements.txt

###4. Install Core GPU & AI Packages (Strictly Pinned)
To prevent dependency conflicts and ensure the C++ libraries align correctly, run these exact commands to install the proven package versions:

# Install PyTorch
pip install torch==2.13.0

# Install PaddlePaddle GPU
python -m pip install paddlepaddle-gpu==2.6.0.post120 -f https://www.paddlepaddle.org.cn/whl/linux/mkl/avx/stable.html

# Install the Shared NVIDIA Binaries
pip install nvidia-cudnn-cu12==9.24.0.43 nvidia-cublas-cu12==12.9.2.10

### 5.How to Run the Inference Script

export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:$VIRTUAL_ENV/lib/python3.12/site-packages/nvidia/cudnn/lib:$VIRTUAL_ENV/lib/python3.12/site-packages/nvidia/cublas/lib
python demo_paddle.py