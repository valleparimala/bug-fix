# Log bundle tools

Collect the logs of every Sentinel AI container into one zip of `.txt` files, take the zip anywhere,
and get a readable report from it with one command.

| Step | Linux / macOS | Windows (PowerShell) |
|---|---|---|
| 1. Collect (on the machine running the stack) | `tools/logs/collect_logs.sh` | `.\tools\logs\collect_logs.ps1` |
| 2. Analyse (anywhere) | `tools/logs/parse_logs.sh <zip>` | `.\tools\logs\parse_logs.ps1 <zip>` |

## 1. Collect

```bash
tools/logs/collect_logs.sh                 # everything Docker still has
tools/logs/collect_logs.sh --since 24h     # only the last 24 hours (also 30m, 2h, 2026-10-30T09:00:00)
tools/logs/collect_logs.sh --out /tmp      # where to put the zip (default: current folder)
```
PowerShell takes the same options as `-Since 24h` and `-Out C:\temp`.

The result is `sentinel-logs_<host>_<date-time>.zip`, containing:

* `<container>.txt`: the full log of each service (edge, api, archiver, dashboard, rabbitmq,
  postgres, redis, minio), stdout and stderr together;
* `_info.txt`: when and where it was collected, the git commit, container status, and a CPU and
  memory snapshot.

On Linux the script needs `zip` (`sudo apt install zip`). Without it, it writes a `.tar.gz`, which the
parser also reads.

To copy the bundle off a remote box: `scp user@box:~/sentinel-logs_*.zip .`

## 2. Analyse

```bash
tools/logs/parse_logs.sh sentinel-logs_<host>_<date-time>.zip
```
The parser extracts the bundle next to the zip. It also accepts an already extracted folder. It then
adds these files to that folder:

| File | Contents |
|---|---|
| `_report.txt` | Start here. Lines per service, edge lines per level and per class, the most frequent errors and warnings, camera starts and stops, plates read, throughput with the AI drop %, live-view rate, and whether the edge stopped cleanly |
| `errors.txt` | Every ERROR / WARN / FATAL / panic line of every service |
| `plates.txt` | Every locked plate: time, camera, plate, reads |
| `stats.csv` | The edge's 30-second counters, one row each; opens in Excel |
| `by-class/<Class>.txt` | The edge log split by the class that wrote each line (`PlateReader.txt`, `FfmpegSource.txt`, …) |

Logs in the older JSON format, or written with `LOG_FORMAT=json`, are converted to the text format
first. Lines from builds that did not record a class go to `by-class/unknown.txt`.

On Linux the parser needs `unzip` for a `.zip` bundle. The Windows parser reads `.zip` files and
folders; extract a `.tar.gz` with `tar -xzf` first.

Note that `docker logs` only has what Docker kept. Logs are lost when a container is removed
(`docker compose down`), so collect them before removing containers.
