# Collects the logs of every Sentinel AI container into .txt files and zips them, ready to download
# or send. Windows PowerShell (Linux / macOS: collect_logs.sh).
#
#   .\tools\logs\collect_logs.ps1                  # everything Docker still has
#   .\tools\logs\collect_logs.ps1 -Since 24h       # only the last 24 hours (also 30m, 2h, 2026-10-30T09:00:00)
#   .\tools\logs\collect_logs.ps1 -Out C:\temp     # where to put the zip (default: current folder)
#
# Result: sentinel-logs_<host>_<date-time>.zip containing one <container>.txt per service and
# _info.txt (containers, status, CPU / memory, git commit). Open it with parse_logs.ps1.
param([string]$Since = '', [string]$Out = '.')

$ErrorActionPreference = 'Continue'  # docker writes normal output to stderr; exit codes are checked
if (-not (Get-Command docker -ErrorAction SilentlyContinue)) { Write-Error 'docker is not installed or not on PATH'; exit 1 }

$containers = @(docker ps -a --filter 'name=sentinel-ai' --format '{{.Names}}' | Sort-Object)
if ($containers.Count -eq 0 -or -not $containers[0]) {
  Write-Error 'no sentinel-ai containers found (is the stack installed on this machine?)'; exit 1
}

$hostName = $env:COMPUTERNAME
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$name = "sentinel-logs_${hostName}_$stamp"
$work = Join-Path ([System.IO.Path]::GetTempPath()) ([System.Guid]::NewGuid().ToString())
$dir = Join-Path $work $name
New-Item -ItemType Directory -Force -Path $dir | Out-Null
New-Item -ItemType Directory -Force -Path $Out | Out-Null

foreach ($c in $containers) {
  $file = Join-Path $dir "$c.txt"
  # stdout and stderr together (the edge service logs to stderr), UTF-8 without conversions.
  $dockerArgs = @('logs')
  if ($Since) { $dockerArgs += @('--since', $Since) }
  $dockerArgs += $c
  $p = Start-Process -FilePath docker -ArgumentList $dockerArgs -NoNewWindow -Wait -PassThru `
    -RedirectStandardOutput "$file.out" -RedirectStandardError "$file.err"
  Get-Content "$file.out", "$file.err" -Encoding UTF8 | Set-Content $file -Encoding UTF8
  Remove-Item "$file.out", "$file.err"
  "  ${c}: $((Get-Content $file | Measure-Object -Line).Lines) lines"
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
$info | Set-Content (Join-Path $dir '_info.txt') -Encoding UTF8

$archive = Join-Path (Resolve-Path $Out) "$name.zip"
Compress-Archive -Path $dir -DestinationPath $archive -Force
Remove-Item -Recurse -Force $work
"logs saved: $archive"
