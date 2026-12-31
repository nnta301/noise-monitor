#!/usr/bin/env bash
# Generate keys and certificates if needed, then build and start the stack.
# Usage: bash deploy/start.sh <server-ip> <device-id>
set -euo pipefail
export MSYS_NO_PATHCONV=1

if [[ $# -ne 2 ]]; then
  echo "usage: bash deploy/start.sh <server-ip> <device-id>" >&2
  exit 2
fi

root=$(cd "$(dirname "$0")/.." && pwd)
bash "$root/deploy/setup.sh" "$1" "$2"

cd "$root"
docker compose up -d --build --wait

https_port=$(grep -E '^HTTPS_PORT=' .env | tail -n 1 | cut -d= -f2- | tr -d '\r' || true)
if [[ -n $https_port && $https_port != 443 ]]; then
  echo "Dashboard: https://$1:$https_port/ (login is in .env)"
else
  echo "Dashboard: https://$1/ (login is in .env)"
fi
