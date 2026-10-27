# 2.0 Docker Architecture & Containerization

> **Note (27 Oct 2026):** the `ingestion` service described below was removed; the C++ `edge` service replaces it (see `service_ingestion.md`).

This document provides a technical breakdown of the containerized architecture, multi-stage Dockerfiles, network orchestration, and volume persistence policies defined for Sentinel-AI.

---

## 1. Containerization Overview

The platform uses a hybrid deployment model. Core infrastructure components (databases, caches, storage, queues) and Go application microservices run within a single Docker network namespace defined by a unified `docker-compose.yml` file. 

The containerization strategy leverages two main patterns:
1. **Infrastructure Clustering:** Standard, lightweight images configured with automated health checks, internal credentials, and persistence mounts.
2. **Multi-Stage Application Builds:** To compile compact microservice runtimes, Go applications are compiled in an SDK build container and then transferred to minimal execution environments:
   * **Distroless (`gcr.io/distroless/static-debian12`):** Used for standard Go binaries (`api`) to reduce security attack surfaces and package footprints.
   * **Alpine Linux (`alpine:3.21`):** Used for Go services that rely on system-level binary dependencies (`ingestion`, `archiver`). These require native installation of the `ffmpeg` package to interact with video streams and compile video clips.

---

## 2. Docker Compose Service Specifications

The `docker-compose.yml` file defines the networking and service dependencies to orchestrate boot sequences and minimize connection failures during system startup.

```
       [ Client Browser ]
               │ (Port 5173)
               ▼
       [ dashboard (nginx) ]
               │
               ▼ (Port 8000)
         [ api (Go) ] ─── WebSocket Broadcast
         /     │    \
        /      │     \
       ▼       ▼      ▼
  [redis]  [postgres]  [rabbitmq] ◄─── [ingestion (Go)] ◄─── RTSP / Video Files
   (Cache)  (Timescale)  (Broker)
                         │
                         ▼ (frames.sampled.*)
                  [ Host PyWorker ]  (Runs natively outside Docker for CUDA/GPU)
                         │
                         ▼ (events.detection)
                   [ archiver (Go) ] ───► [minio] (S3 Video Clips)
```

### 2.1 Core Infrastructure Services

#### `rabbitmq`
* **Base Image:** `rabbitmq:3.13-management-alpine`
* **Network Ports:** 
  * `5672:5672` (AMQP messaging protocol)
  * `15672:15672` (Web-based administration console)
* **Storage Mounts:** Persistent volume `rabbitmq_data` mapped to `/var/lib/rabbitmq`.
* **Health Check:** Runs `rabbitmq-diagnostics ping` every 10s. Other services delay startup until this check returns healthy.

#### `postgres` (TimescaleDB)
* **Base Image:** `timescale/timescaledb:latest-pg16` (Postgres 16 with pre-bundled TimescaleDB extensions)
* **Network Ports:** `5432:5432`
* **Mount Bindings:** 
  * Persistent volume `postgres_data` mapped to `/var/lib/postgresql/data`.
  * Initial migration SQL script `001_initial.sql` mapped read-only to `/docker-entrypoint-initdb.d/001_initial.sql`.
  * Extension setup SQL script `002_timescale.sql` mapped read-only to `/docker-entrypoint-initdb.d/002_timescale.sql`.
* **Health Check:** Runs `pg_isready -U sentinel -d sentinel` every 5s with 15 retries to ensure DB tables are ready before dependent Go backends start.

#### `minio`
* **Base Image:** `minio/minio:latest`
* **Execution Command:** `server /data --console-address ":9001"`
* **Network Ports:** 
  * `9000:9000` (S3 REST API)
  * `9001:9001` (Administrative browser console)
* **Storage Mounts:** Persistent volume `minio_data` mapped to `/data`.
* **Health Check:** Pings `http://localhost:9000/minio/health/live` every 10s via `curl` to verify storage engine readiness.

#### `redis`
* **Base Image:** `redis:7-alpine`
* **Network Ports:** `6379:6379`
* **Storage Mounts:** Persistent volume `redis_data` mapped to `/data`.
* **Health Check:** Executes `redis-cli ping` every 5s to check cache readiness.

---

### 2.2 Go Microservices

#### `api`
* **Build Configuration:** Compiles dynamically from the root folder directory using `cmd/api/Dockerfile`.
* **Network Ports:** `8000:8000`
* **Directory Mounts:** Shared host folder `./videos` mapped to `/videos` to access local video clips.
* **Orchestration Bindings:** Binds to `rabbitmq`, `postgres`, and `redis` with conditional dependencies set to `service_healthy`.

#### `ingestion`
* **Build Configuration:** Compiles dynamically using `cmd/ingestion/Dockerfile`.
* **Directory Mounts:** Shared host folder `./videos` mapped read-only to `/videos:ro`.
* **Orchestration Bindings:** Relies on healthy states of `rabbitmq`, `postgres`, and `redis`. Launches with 1 replica by default, scalable up to 20 instances.

#### `archiver`
* **Build Configuration:** Compiles dynamically using `cmd/archiver/Dockerfile`.
* **Orchestration Bindings:** Relies on healthy states of `rabbitmq`, `postgres`, and `minio`.

---

### 2.3 Web Frontend Service

#### `dashboard`
* **Build Configuration:** Evaluates static configurations using `frontend/dashboard/Dockerfile`.
* **Network Ports:** `5173:80` (Direct access path mapping from host to container Nginx proxy)
* **Orchestration Bindings:** Starts after the `api` container is active.

---

## 3. Dockerfile Specifications

The platform's custom Dockerfiles use multi-stage builds to **optimize** image footprints.

### 3.1 CLI / API Microservices (Distroless Pattern)
This pattern compiles statically linked Go binaries within a Go alpine build environment and runs them inside a minimal, distroless image containing only the application binary.

* **Target Microservices:** `api`, `alerting` (scaffold), `inference` (scaffold)
* **Docker Build File (`Dockerfile.txt` / API):**

```dockerfile
# Stage 1: Compilation environment
FROM golang:1.24-alpine AS builder
WORKDIR /app
COPY go.mod ./
RUN GOFLAGS=-mod=mod go mod download
COPY . .
RUN CGO_ENABLED=0 GOOS=linux GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/api ./cmd/api

# Stage 2: Minimal execution runtime
FROM gcr.io/distroless/static-debian12
COPY --from=builder /bin/api /api
EXPOSE 8000
ENTRYPOINT ["/api"]
```

*Note: `-ldflags="-s -w"` strips debugging symbols and local file paths from the compiled binary, reducing the final image size.*

### 3.2 Media Processing Microservices (Alpine FFmpeg Pattern)
This pattern is used for services requiring system-level media tools. Since `ffmpeg` depends on shared system libraries, these containers use a lightweight Alpine base instead of a distroless container.

* **Target Microservices:** `ingestion`, `archiver`
* **Docker Build File (`Dockerfile.txt` / Ingestion & Archiver):**

```dockerfile
# Stage 1: Compilation with system tools
FROM golang:1.24-alpine AS builder
RUN apk add --no-cache ffmpeg
WORKDIR /app
COPY go.mod ./
RUN GOFLAGS=-mod=mod go mod download
COPY . .
RUN CGO_ENABLED=0 GOOS=linux GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/ingestion ./cmd/ingestion

# Stage 2: Runtime with native FFmpeg libraries
FROM alpine:3.21
RUN apk add --no-cache ffmpeg ca-certificates
COPY --from=builder /bin/ingestion /ingestion
ENTRYPOINT ["/ingestion"]
```

---

### 3.3 Static Web Hosting (Nginx Engine Pattern)
Hosts React frontend components using Nginx to handle browser routing and resource caching.

* **Target Service:** `dashboard`
* **Docker Build File (`frontend/dashboard/Dockerfile`):**

```dockerfile
FROM nginx:1.27-alpine
COPY frontend/dashboard /usr/share/nginx/html
RUN printf 'server {\n  listen 80;\n  root /usr/share/nginx/html;\n  index index.html;\n  location / { try_files $uri $uri/ =404; }\n  add_header Cache-Control "no-store";\n}\n' > /etc/nginx/conf.d/default.conf
EXPOSE 80
```

---

## 4. Storage Volumes & Host Mappings

To prevent dataloss across container rebuilds and allow the microservices to share data, the following volumes and host-mount configurations are defined:

```yaml
volumes:
  rabbitmq_data:  # Retains RabbitMQ queue schema metadata and persistent message payloads
  postgres_data:  # Retains primary TimescaleDB relational database files and metrics
  minio_data:     # Retains archived MP4 video clips and raw JPEG event frames
  redis_data:     # Retains active session tracking metadata
```

### Shared Disk Cache Mounting
* **Host Location:** `./videos` (Directory on the host system containing raw test videos or uploaded media)
* **Container Location:** `/videos` (Mounted into `api` for upload processing and `ingestion` for dynamic playback loops)

---

## 5. Network Architecture & Service Discovery

All containers are joined to a single user-defined bridge network namespace (`sentinel-ai_default`). This configuration enables:
1. **Isolated Name Resolution:** Containers resolve peer services using their Compose service names as hostname DNS entry targets (e.g., `postgres:5432`, `rabbitmq:5672`, `redis:6379`, `minio:9000`).
2. **Targeted Port Exposure:** Only the API (`8000`) and the Web Dashboard (`5173`) are exposed to the host network interface (`127.0.0.1` / external adapter). Database and storage ports are bound globally to allow administration access via external GUIs during development.