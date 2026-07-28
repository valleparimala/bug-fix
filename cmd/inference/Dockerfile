FROM golang:1.24-alpine AS builder
WORKDIR /app
COPY go.mod ./
RUN GOFLAGS=-mod=mod go mod download
COPY . .
# CGO_ENABLED=0 for stub detector; set to 1 when linking real TensorRT bindings.
RUN CGO_ENABLED=0 GOOS=linux GOFLAGS=-mod=mod go build -ldflags="-s -w" -o /bin/inference ./cmd/inference

FROM gcr.io/distroless/static-debian12
COPY --from=builder /bin/inference /inference
ENTRYPOINT ["/inference"]
