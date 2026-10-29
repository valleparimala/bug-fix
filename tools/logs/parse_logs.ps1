# Extracts a Sentinel AI log bundle and analyses it. Windows PowerShell (Linux / macOS: parse_logs.sh).
#
# Inside a bundle this file is scripts\parse_logs.ps1 and EXTRACT_LOGS.bat runs it on a double-click.
# From the repository it also takes the bundle itself:
#
#   .\tools\logs\parse_logs.ps1 sentinel-logs_<host>_<date-time>.zip     (.zip or a folder)
#
# It turns every logs\<service>.txt.gz into logs\<service>.txt and writes into analysis\:
#   _report.txt        summary: lines per service, edge lines per level and class, errors and
#                      warnings, cameras, plates read, throughput, live view
#   errors.txt         every ERROR / WARN line of every service
#   plates.txt         every locked plate (time, camera, plate, reads)
#   stats.csv          the edge's 30-second counters, one row per line (open in Excel)
#   by-class\<Class>.txt   the edge log split by the class that wrote each line
param([string]$Path = (Split-Path $PSScriptRoot -Parent))

$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Path)) { Write-Error "not found: $Path"; exit 1 }

# --- 1. extract -------------------------------------------------------------------------------
$item = Get-Item $Path
if ($item.PSIsContainer) {
  $dir = $item.FullName
} elseif ($item.Extension -eq '.zip') {
  Expand-Archive -Path $item.FullName -DestinationPath $item.DirectoryName -Force
  $dir = Join-Path $item.DirectoryName $item.BaseName
} else {
  Write-Error "expected a .zip or a folder (for a .tar.gz use: tar -xzf <file>, then pass the folder)"; exit 1
}
$logs = Join-Path $dir 'logs'
$an = Join-Path $dir 'analysis'
if (-not (Test-Path $logs)) { Write-Error "not a log bundle (no logs folder): $dir"; exit 1 }

function Expand-Gzip([string]$source, [string]$target) {
  $in = [System.IO.File]::OpenRead($source)
  try {
    $gz = New-Object System.IO.Compression.GZipStream($in, [System.IO.Compression.CompressionMode]::Decompress)
    try {
      $outFile = [System.IO.File]::Create($target)
      try { $gz.CopyTo($outFile) } finally { $outFile.Dispose() }
    } finally { $gz.Dispose() }
  } finally { $in.Dispose() }
}
foreach ($gz in @(Get-ChildItem $logs -Filter '*.txt.gz')) {
  Expand-Gzip $gz.FullName (Join-Path $logs $gz.BaseName)
  Remove-Item $gz.FullName
  "  extracted: logs\$($gz.BaseName)"
}
New-Item -ItemType Directory -Force -Path $an | Out-Null

# Edge lines in one shape: "time | LEVEL | SENTINELAI | Class | message | key=value ...". JSON lines
# (LOG_FORMAT=json, and older builds without app / class) are rewritten into it; libav lines get
# the class "libav".
function Convert-EdgeLine([string]$line) {
  if ($line.StartsWith('{"time":')) {
    try { $j = $line | ConvertFrom-Json } catch { return $line }
    $cls = if ($j.class) { $j.class } else { '-' }
    $rest = @()
    foreach ($p in $j.PSObject.Properties) {
      if (@('time', 'level', 'app', 'class', 'msg') -notcontains $p.Name) { $rest += "$($p.Name)=$($p.Value)" }
    }
    $out = '{0} | {1,-5} | SENTINELAI | {2,-15} | {3}' -f $j.time, $j.level, $cls, $j.msg
    if ($rest.Count -gt 0) { $out += ' | ' + ($rest -join ' ') }
    return $out
  }
  if ($line -match '^\[[a-z0-9_]+ @ ') { return "- | INFO  | SENTINELAI | libav           | $line" }
  return $line
}
function Get-Part([string]$line, [int]$index) {
  $parts = $line -split ' \| '
  if ($parts.Count -ge 5) { return $parts[$index].Trim() }
  return $null
}

$edgeFile = Join-Path $logs 'edge.txt'
$edge = @()
if (Test-Path $edgeFile) { $edge = @(Get-Content $edgeFile -Encoding UTF8 | ForEach-Object { Convert-EdgeLine $_ }) }

# --- 2. side files ----------------------------------------------------------------------------
$serviceFiles = @(Get-ChildItem $logs -Filter '*.txt' | Where-Object { $_.Name -ne '_info.txt' })
$errors = @($serviceFiles | ForEach-Object {
    Select-String -Path $_.FullName -Pattern '\| (ERROR|WARN) |"level":"(ERROR|WARN)"|panic:|fatal' |
      ForEach-Object { $_.Line }
  })
$errors | Set-Content (Join-Path $an 'errors.txt') -Encoding UTF8

$plates = @('time | camera | plate | reads')
foreach ($l in $edge) {
  if ($l -match '^(\S+) .*plate locked.*camera=(\S+).* plate=(\S+) reads=(\d+)') {
    $plates += "$($Matches[1]) | $($Matches[2]) | $($Matches[3]) | $($Matches[4])"
  }
}
$plates | Set-Content (Join-Path $an 'plates.txt') -Encoding UTF8

$keys = 'cameras', 'read', 'gated', 'queued', 'dropped', 'inferred', 'events', 'event_failures', 'source_errors', 'stream_lag_ms'
$stats = @('time,' + ($keys -join ','))
foreach ($l in $edge) {
  if ($l -match '\| stats: ') {
    $row = @(($l -split ' ')[0])
    foreach ($k in $keys) { $row += if ($l -match " $k=(-?\d+)") { $Matches[1] } else { '' } }
    $stats += ($row -join ',')
  }
}
$stats | Set-Content (Join-Path $an 'stats.csv') -Encoding UTF8

$byClass = Join-Path $an 'by-class'
if (Test-Path $byClass) { Remove-Item -Recurse -Force $byClass }
New-Item -ItemType Directory -Path $byClass | Out-Null
$edge | Group-Object { Get-Part $_ 3 } | Where-Object { $_.Name } | ForEach-Object {
  $file = if ($_.Name -eq '-') { 'unknown' } else { $_.Name }
  $_.Group | Set-Content (Join-Path $byClass "$file.txt") -Encoding UTF8
}

# --- 3. report --------------------------------------------------------------------------------
$r = New-Object System.Collections.Generic.List[string]
$r.Add('SENTINEL AI LOG REPORT')
$r.Add("source: $(Split-Path $dir -Leaf)")
$r.Add("generated: $((Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'))")
$r.Add('')
$info = Join-Path $logs '_info.txt'
if (Test-Path $info) { Get-Content $info | ForEach-Object { $r.Add($_) }; $r.Add('') }

$r.Add('== lines per service')
foreach ($f in $serviceFiles) { $r.Add(('  {0,-28} {1,8} lines' -f $f.BaseName, (Get-Content $f.FullName | Measure-Object -Line).Lines)) }
$r.Add('')

if ($edge.Count -gt 0) {
  $r.Add('== edge: first and last line')
  $r.Add($edge[0]); $r.Add($edge[-1]); $r.Add('')
}
$r.Add('== edge: lines per level')
$edge | ForEach-Object { Get-Part $_ 1 } | Where-Object { $_ } | Group-Object | Sort-Object Count -Descending |
  ForEach-Object { $r.Add(('  {0,7} {1}' -f $_.Count, $_.Name)) }
$r.Add('')
$r.Add('== edge: lines per class')
$edge | ForEach-Object { Get-Part $_ 3 } | Where-Object { $_ } | Group-Object | Sort-Object Count -Descending |
  ForEach-Object { $r.Add(('  {0,7} {1}' -f $_.Count, $_.Name)) }
$r.Add('')

$r.Add("== errors and warnings, all services: $($errors.Count) lines (full list: errors.txt)")
$r.Add('  most frequent:')
$errors | ForEach-Object {
  $x = $_ -replace '^[0-9T:.Z-]+ \| ', '' -replace '"time":"[^"]*",', ''
  $x = $x -replace '[0-9a-f]{8}-[0-9a-f-]{27}', '<id>' -replace '[0-9]+', 'N'
  if ($x.Length -gt 140) { $x.Substring(0, 140) } else { $x }
} | Group-Object | Sort-Object Count -Descending | Select-Object -First 15 |
  ForEach-Object { $r.Add(('  {0,7} {1}' -f $_.Count, $_.Name)) }
$r.Add('')

$r.Add('== cameras')
$edge | Where-Object { $_ -match 'camera (started|connected|stopped)|camera source error|stream ended' } |
  Select-Object -Last 30 | ForEach-Object { $r.Add('  ' + (($_ -split ' \| ')[0]) + '  ' + (($_ -split ' \| ', 5)[4])) }
$r.Add('')

$r.Add("== plates locked: $($plates.Count - 1) (full list: plates.txt)")
$plates | Select-Object -Skip 1 | ForEach-Object { ($_ -split ' \| ')[2] } | Group-Object | Sort-Object Count -Descending |
  Select-Object -First 20 | ForEach-Object { $r.Add(('  {0,7} {1}' -f $_.Count, $_.Name)) }
$r.Add('')

$r.Add('== throughput (30-second counters; full table: stats.csv)')
if ($stats.Count -gt 1) {
  $first = $stats[1].Split(',')
  $last = $stats[-1].Split(',')
  $r.Add("  rows: $($stats.Count - 1)   first: $($first[0])   last: $($last[0])")
  $r.Add("  last totals: cameras=$($last[1]) read=$($last[2]) gated=$($last[3]) queued=$($last[4]) dropped=$($last[5]) inferred=$($last[6]) events=$($last[7]) event_failures=$($last[8]) source_errors=$($last[9])")
  if ([double]$last[4] -gt 0) {
    $r.Add(('  AI frames dropped: {0:N1}% (above ~5% the AI cannot keep up)' -f (100.0 * [double]$last[5] / [double]$last[4])))
  }
} else {
  $r.Add('  no stats lines (the edge service ran for less than 30 s, or its log is missing)')
}
$r.Add('')

$r.Add('== live view')
$preview = @($edge | Where-Object { $_ -match '\| preview: ' } | Select-Object -Last 3)
if ($preview.Count -eq 0) { $r.Add('  no preview lines') }
foreach ($p in $preview) { $r.Add('  ' + ($p -split ' ')[0] + '  ' + ($p -replace '^.*preview: ', '')) }
$r.Add('')

$r.Add('== edge shutdown')
$stop = @($edge | Where-Object { $_ -match 'edge service stopped cleanly' })
if ($stop.Count -gt 0) { $r.Add('  clean stop logged: ' + ($stop[-1] -split ' ')[0]) }
else { $r.Add('  no clean stop in this log (still running when collected, or it was killed)') }

$report = Join-Path $an '_report.txt'
$r | Set-Content $report -Encoding UTF8
"report: $report"
"also:   errors.txt, plates.txt, stats.csv, by-class in $an   (plain-text logs: $logs)"
