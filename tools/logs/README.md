# Log bundle tools

Every service's log is pulled into one zip. The extractor travels inside the zip, so whoever receives
it needs nothing else: extract, double-click, read.

```
device                       zip (send / download)                  receiver, after a double-click
──────                       ─────────────────────                  ─────────────────────────────
Docker keeps each log,  ──►  sentinel-logs_<host>_<date-time>/  ──► logs/<service>.txt   plain text
rotated + compressed         ├── EXTRACT_LOGS.bat   (Windows)       analysis/_report.txt start here
(compose `x-logging`)        ├── extract_logs.sh    (Linux/macOS)   analysis/errors.txt
                             ├── HOW_TO_READ.txt                    analysis/plates.txt
                             ├── logs/<service>.txt.gz              analysis/stats.csv
                             ├── logs/_info.txt                     analysis/by-class/<Class>.txt
                             └── scripts/parse_logs.ps1
```

## On the device: logs are kept compressed

`infra/docker/docker-compose.yml` gives every service the same logging setting. Docker rotates each
log at 20 MB, keeps 10 files, and gzip-compresses the rotated files. That is at most about 200 MB of
text per service, and much less on disk. It takes effect when the containers are recreated
(`docker compose up -d`).

Docker deletes a container's logs when the container is removed (`docker compose down`), so collect
them before removing containers.

## Pull the logs

On the machine running the stack:

```bash
tools/logs/collect_logs.sh                 # everything Docker still has
tools/logs/collect_logs.sh --since 24h     # only the last 24 hours (also 30m, 2h, 2026-10-30T09:00:00)
tools/logs/collect_logs.sh --out /tmp      # where to put the zip (default: current folder)
```
On Windows, run `.\tools\logs\collect_logs.ps1` with `-Since 24h` / `-Out C:\temp`.

The result is `sentinel-logs_<host>_<date-time>.zip`, laid out as shown above. `_info.txt` records
when and where the bundle was collected, the git commit, container status, and a CPU / memory
snapshot. To copy it off a remote box: `scp user@box:~/sentinel-logs_*.zip .`

On Linux, `zip` is needed (`sudo apt install zip`). Without it the script writes a `.tar.gz` with
the same contents; open it with `tar -xzf <file>`.

## Open the logs

Extract the zip (on Windows: right-click, Extract All), then:

| | |
|---|---|
| Windows | double-click `EXTRACT_LOGS.bat`. It opens the `analysis` folder and the report when it finishes. |
| Linux | `./extract_logs.sh`, or double-click it and choose Run |
| macOS, or a zip made on Windows | `bash extract_logs.sh` (zips made on Windows do not keep the executable flag) |

Every `logs/<service>.txt.gz` becomes `logs/<service>.txt`, and `analysis/` is written:

| File | Contents |
|---|---|
| `_report.txt` | Start here. Lines per service, edge lines per level and per class, the most frequent errors and warnings, camera starts and stops, plates read, throughput with the AI drop %, live-view rate, and whether the edge stopped cleanly |
| `errors.txt` | Every ERROR / WARN / FATAL / panic line of every service |
| `plates.txt` | Every locked plate: time, camera, plate, reads |
| `stats.csv` | The edge's 30-second counters, one row each; opens in Excel |
| `by-class/<Class>.txt` | The edge log split by the class that wrote each line (`PlateReader.txt`, `FfmpegSource.txt`, …) |

Running it again is safe: the analysis is rewritten from the `.txt` files.

Edge logs in the older JSON format, or written with `LOG_FORMAT=json`, are converted to the text
format first. Lines from builds that did not record a class go to `by-class/unknown.txt`.

From the repository, the parsers also take a bundle directly:
`tools/logs/parse_logs.sh <zip, tar.gz or folder>` or `.\tools\logs\parse_logs.ps1 <zip or folder>`.

## Files here

| File | Role |
|---|---|
| `collect_logs.sh` / `.ps1` | Build the bundle (Linux / Windows) |
| `parse_logs.sh` | Extract and analyse; copied into the bundle as `extract_logs.sh` |
| `parse_logs.ps1` | Extract and analyse; copied into the bundle as `scripts/parse_logs.ps1` |
| `bundle/EXTRACT_LOGS.bat`, `bundle/HOW_TO_READ.txt` | Copied into the bundle as-is |
