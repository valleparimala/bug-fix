# Collects the logs of every Sentinel AI container into one zip, ready to download or send.
# Windows PowerShell (Linux / macOS: collect_logs.sh).
#
#   .\tools\logs\collect_logs.ps1                  # everything Docker still has
#   .\tools\logs\collect_logs.ps1 -Since 24h       # only the last 24 hours (also 30m, 2h, 2026-10-30T09:00:00)
#   .\tools\logs\collect_logs.ps1 -Out C:\temp     # where to put the zip (default: current folder)
#
# Result: sentinel-logs_<host>_<date-time>.zip. Whoever receives it extracts it and double-clicks
# EXTRACT_LOGS.bat (Windows) or runs ./extract_logs.sh (Linux): every logs\<service>.txt.gz becomes
# a .txt file and analysis\_report.txt is written. See HOW_TO_READ.txt inside the bundle.
param([string]$Since = '', [string]$Out = '.')

$ErrorActionPreference = 'Continue'  # docker writes normal output to stderr; exit codes are checked
if (-not (Get-Command docker -ErrorAction SilentlyContinue)) { Write-Error 'docker is not installed or not on PATH'; exit 1 }

$containers = @(docker ps -a --filter 'name=sentinel-ai' --format '{{.Names}}' | Sort-Object)
if ($containers.Count -eq 0 -or -not $containers[0]) {
  Write-Error 'no sentinel-ai containers found (is the stack installed on this machine?)'; exit 1
}

function Compress-ToGzip([string]$source, [string]$target) {
  $in = [System.IO.File]::OpenRead($source)
  try {
    $outFile = [System.IO.File]::Create($target)
    try {
      $gz = New-Object System.IO.Compression.GZipStream($outFile, [System.IO.Compression.CompressionLevel]::Optimal)
      try { $in.CopyTo($gz) } finally { $gz.Dispose() }
    } finally { $outFile.Dispose() }
  } finally { $in.Dispose() }
}

$hostName = $env:COMPUTERNAME
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$name = "sentinel-logs_${hostName}_$stamp"
$work = Join-Path ([System.IO.Path]::GetTempPath()) ([System.Guid]::NewGuid().ToString())
$dir = Join-Path $work $name
$logs = Join-Path $dir 'logs'
New-Item -ItemType Directory -Force -Path $logs, (Join-Path $dir 'scripts') | Out-Null
New-Item -ItemType Directory -Force -Path $Out | Out-Null

try {
  foreach ($c in $containers) {
    # sentinel-ai-api-1 -> api, sentinel-ai-edge -> edge
    $svc = $c -replace '^sentinel-ai-', '' -replace '-[0-9]+$', ''
    $file = Join-Path $work "$svc.txt"
    # stdout and stderr together (the edge service logs to stderr), then compressed.
    $dockerArgs = @('logs')
    if ($Since) { $dockerArgs += @('--since', $Since) }
    $dockerArgs += $c
    Start-Process -FilePath docker -ArgumentList $dockerArgs -NoNewWindow -Wait `
      -RedirectStandardOutput "$file.out" -RedirectStandardError "$file.err"
    Get-Content "$file.out", "$file.err" -Encoding UTF8 | Set-Content $file -Encoding UTF8
    "  ${svc}: $((Get-Content $file | Measure-Object -Line).Lines) lines"
    Compress-ToGzip $file (Join-Path $logs "$svc.txt.gz")
  }

  $repo = Resolve-Path (Join-Path $PSScriptRoot '..\..')
  $info = @(
    "collected_at: $((Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'))",
    "host: $hostName",
    "since: $(if ($Since) { $Since } else { 'everything Docker kept' })"
  )
  $branch = git -C $repo rev-parse --abbrev-ref HEAD 2>$null
  if ($LASTEXITCODE -eq 0) { $info += "git: $branch $(git -C $repo rev-parse --short HEAD)" }
  $info += '', '== containers'
  $info += docker ps -a --filter 'name=sentinel-ai' --format 'table {{.Names}}\t{{.Status}}\t{{.Image}}'
  $info += '', '== resources (snapshot)'
  $running = @(docker ps -q --filter 'name=sentinel-ai')
  if ($running.Count -gt 0 -and $running[0]) {
    $info += docker stats --no-stream --format 'table {{.Name}}\t{{.CPUPerc}}\t{{.MemUsage}}' @running
  }
  $info | Set-Content (Join-Path $logs '_info.txt') -Encoding UTF8

  # The extractor travels with the logs, so the bundle opens on any machine without this repository.
  Copy-Item (Join-Path $PSScriptRoot 'bundle\EXTRACT_LOGS.bat'), (Join-Path $PSScriptRoot 'bundle\HOW_TO_READ.txt') $dir
  Copy-Item (Join-Path $PSScriptRoot 'parse_logs.sh') (Join-Path $dir 'extract_logs.sh')
  Copy-Item (Join-Path $PSScriptRoot 'parse_logs.ps1') (Join-Path $dir 'scripts\parse_logs.ps1')

  $archive = Join-Path (Resolve-Path $Out) "$name.zip"
  Compress-Archive -Path $dir -DestinationPath $archive -Force
  "logs saved: $archive"
} finally {
  Remove-Item -Recurse -Force $work
}
