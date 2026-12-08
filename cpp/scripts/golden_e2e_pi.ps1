# Records the second end-to-end golden: the real Python worker callback with the pi_optimization
# features switched on (.env.example values + OCR budget, plate validation, relock, stitch gates,
# frame budget). Reuses the frames written by `dev.ps1 golden-e2e`.
$settings = @(
  'CONF_VEHICLE=0.40', 'CONF_PLATE=0.15', 'OCR_MIN_CONF=0.20', 'PLATE_LOCK_SCORE=0.8',
  'EVENT_HEARTBEAT_SECONDS=3.0', 'OCR_EVERY_N_FRAMES=2', 'OCR_AFTER_LOCK_EVERY_N=3',
  'OCR_MAX_READS_PER_TRACK=12', 'OCR_MIN_CROP_W=40', 'OCR_MIN_CROP_H=12', 'OCR_MIN_SHARPNESS=20',
  'PLATE_MIN_AGREEING_READS=2', 'PLATE_RELOCK_RATIO=1.0', 'PLATE_EDIT_PENALTY=0.9',
  'PLATE_VALIDATE_STATE_CODE=true', 'PLATE_ALLOW_BH=true', 'STITCH_EXCLUDE_LIVE=true',
  'STITCH_SPLIT_ON_PLATE_CONFLICT=true', 'STITCH_MIN_SCORE=0.0', 'TARGET_FPS=4.5'
)
$extra = @('--reuse-frames', '--out-json', '/src/cpp/tests/golden/golden_e2e_pi.json') + ($settings | ForEach-Object { "--env=$_" })
& "$PSScriptRoot\dev.ps1" golden-e2e @extra
