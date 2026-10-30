#!/usr/bin/env bash
# Installs (or updates to) the Sentinel AI build in this folder and starts it. Needs only Docker.
# Data (database, events) is kept across updates.
#
#   ./install.sh          load the images and start the stack
#   ./install.sh stop     stop the stack (keeps all data)
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")"
compose=(docker compose -f infra/docker/docker-compose.yml)

command -v docker >/dev/null || { echo "Docker is not installed: https://docs.docker.com/engine/install/" >&2; exit 1; }
docker compose version >/dev/null 2>&1 || { echo "the Docker Compose plugin is missing (package docker-compose-plugin)" >&2; exit 1; }

case "${1:-}" in
  stop) "${compose[@]}" stop; exit 0 ;;
  "") ;;
  *) echo "usage: ./install.sh [stop]" >&2; exit 2 ;;
esac

[ -f BUILD_INFO.txt ] && sed -n '1,3p' BUILD_INFO.txt
echo "loading images (1-3 minutes)"
docker load -i images.tar.gz
echo "starting"
# --no-build: use the images just loaded, never compile here. Public images (postgres, rabbitmq,
# redis) are downloaded on the first start.
"${compose[@]}" up -d --no-build --remove-orphans
echo
echo "running. Dashboard: http://localhost:5173  (add cameras there)"
echo "edge log: docker logs -f sentinel-ai-edge     stop: ./install.sh stop"
