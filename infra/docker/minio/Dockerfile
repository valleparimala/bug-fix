FROM golang:1.24-alpine AS builder

WORKDIR /src
RUN apk add --no-cache git ca-certificates

# Clone the official repo
RUN git clone --depth 1 https://github.com/minio/minio.git .

# Compile a static, native binary for your CPU
RUN CGO_ENABLED=0 go build -trimpath --ldflags '-s -w' -o /bin/minio .

# Stage 2: Clean Alpine runtime
FROM alpine:3.21

RUN apk add --no-cache ca-certificates curl

COPY --from=builder /bin/minio /usr/local/bin/minio

EXPOSE 9000 9001
VOLUME ["/data"]

ENTRYPOINT ["/usr/local/bin/minio"]