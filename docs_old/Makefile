BIN_DIR := bin
SERVICES := api ingestion inference alerting archiver

.PHONY: all build clean run-api run-ingestion run-inference run-alerting run-archiver \
        docker-build docker-up docker-down migrate lint test

all: build

build:
	@for svc in $(SERVICES); do \
		echo "Building $$svc ..."; \
		go build -o $(BIN_DIR)/$$svc ./cmd/$$svc; \
	done

clean:
	rm -rf $(BIN_DIR)

run-api:
	go run ./cmd/api

run-ingestion:
	go run ./cmd/ingestion

run-inference:
	go run ./cmd/inference

run-alerting:
	go run ./cmd/alerting

run-archiver:
	go run ./cmd/archiver

docker-build:
	docker compose -f infra/docker/docker-compose.yml build

docker-up:
	docker compose -f infra/docker/docker-compose.yml up -d

docker-down:
	docker compose -f infra/docker/docker-compose.yml down -v

migrate:
	@echo "Running migrations..."
	@psql "$$DATABASE_URL" -f migrations/001_initial.sql
	@psql "$$DATABASE_URL" -f migrations/002_timescale.sql

lint:
	golangci-lint run ./...

test:
	go test -race -count=1 ./...
