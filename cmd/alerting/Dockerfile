FROM golang:1.24-alpine AS builder
WORKDIR /app
COPY go.mod ./
RUN GOFLAGS=-mod=mod go mod download
COPY . .
RUN CGO_ENABLED=0 GOOS=linux GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/alerting ./cmd/alerting

FROM gcr.io/distroless/static-debian12
COPY --from=builder /bin/alerting /alerting
ENTRYPOINT ["/alerting"]
