# 2.1 Docker Infrastructure

Everything runs from `infra/docker/docker-compose.yml` (project `sentinel-ai`). `env_file` for all services is `.env.example` at the repo root. `docker-compose.review.yml` is an overlay for the review server (Traefik labels).

```
 RTSP / files ──► [edge (C++)] ──► [rabbitmq] ──► [archiver (Go)] ──► [postgres]
                       │                │               │  └──► /media/snapshots ◄── [dashboard (nginx)]
                       │                └──► [api (Go)] ◄──┘ (Redis session state)
                       └─ frames.full.<camera> (live view, MJPEG via api)
```

## Services
| Service | Image / build | Notes |
| :--- | :--- | :--- |
| `rabbitmq` | `rabbitmq:3.13-alpine` | AMQP on 5672 only. No management plugin or UI. Volume `rabbitmq_data`. |
| `postgres` | `postgres:16-alpine` | 5432. Tuned flags (`shared_buffers=128MB`, `max_connections=30`). Init scripts `001_initial.sql`, `002_indexes.sql`. Volume `postgres_data`. |
| `redis` | `redis:7-alpine` | 6379. Session state and expiry timers. Volume `redis_data`. |
| `api` | `cmd/api/Dockerfile` | 8000. Mounts `./videos` at `/videos` (read-write, for uploads). |
| `archiver` | `cmd/archiver/Dockerfile` | Mounts `./media` at `/media` and writes snapshots to `/media/snapshots`. |
| `edge` | `cpp/docker/Dockerfile.edge` | `sentinel_edge`. Mounts `cpp/models` and `./videos` (read-only). Reads cameras from the API. |
| `dashboard` | `frontend/dashboard/Dockerfile` | nginx on 5173. Serves the React app and `/media/` (read-only). `DASHBOARD_MODE` (`gate`, the default, for the client wallboard; `control-room` for the live camera grids) picks the layout when the container starts. |

MinIO, the Go ingestion service, the alerting service and the Python inference worker no longer exist.

## Volumes and host folders
* Named volumes: `rabbitmq_data`, `postgres_data`, `redis_data`.
* `./videos` is the folder of test video files. The API never deletes files from it.
* `./media` holds snapshots. On the Pi, mount an SSD or USB drive at this path instead of using the SD card.

## Memory (1 camera, measured on a dev host)
edge about 350 MiB, rabbitmq about 155 MiB, postgres about 35 MiB, dashboard about 25 MiB, api / archiver / redis under 10 MiB each.

## Commands
```bash
cd infra/docker
docker compose build
docker compose up -d
docker compose down        # keep data
docker compose down -v     # also wipe the database (needed after a schema change)
```
Containers reach each other by service name (`postgres:5432`, `rabbitmq:5672`, `redis:6379`).
