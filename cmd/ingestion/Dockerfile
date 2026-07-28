FROM golang:1.24-alpine AS builder
RUN apk add --no-cache ffmpeg
WORKDIR /app
COPY go.mod ./
RUN GOFLAGS=-mod=mod go mod download
COPY . .
RUN CGO_ENABLED=0 GOOS=linux GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/ingestion ./cmd/ingestion

FROM alpine:3.21
RUN apk add --no-cache ffmpeg ca-certificates
COPY --from=builder /bin/ingestion /ingestion
ENTRYPOINT ["/ingestion"]
