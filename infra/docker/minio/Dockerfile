# The builder runs on the build machine and cross-compiles for the target (no emulation for arm64).
FROM --platform=$BUILDPLATFORM golang:1.24-alpine AS builder
ARG TARGETOS=linux
ARG TARGETARCH

WORKDIR /src
RUN apk add --no-cache git ca-certificates

# Clone the official repo
RUN git clone --depth 1 https://github.com/minio/minio.git .

# Compile a static, native binary for your CPU
RUN CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH go build -trimpath --ldflags '-s -w' -o /bin/minio .

# Stage 2: Clean Alpine runtime
FROM alpine:3.21

RUN apk add --no-cache ca-certificates curl

COPY --from=builder /bin/minio /usr/local/bin/minio

EXPOSE 9000 9001
VOLUME ["/data"]

ENTRYPOINT ["/usr/local/bin/minio"]