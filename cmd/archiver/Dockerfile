# syntax=docker/dockerfile:1
# The builder runs on the build machine and cross-compiles for the target (no emulation for arm64).
FROM --platform=$BUILDPLATFORM golang:1.24-alpine AS builder
ARG TARGETOS=linux
ARG TARGETARCH
WORKDIR /app
COPY go.mod go.sum ./
# Cache mounts keep downloaded modules and compiled packages between builds.
RUN --mount=type=cache,target=/go/pkg/mod GOFLAGS=-mod=mod go mod download
COPY cmd ./cmd
COPY internal ./internal
RUN --mount=type=cache,target=/go/pkg/mod --mount=type=cache,target=/root/.cache/go-build \
    CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/archiver ./cmd/archiver

FROM alpine:3.21
RUN apk add --no-cache ca-certificates
COPY --from=builder /bin/archiver /archiver
ENTRYPOINT ["/archiver"]
