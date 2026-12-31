#!/usr/bin/env bash
# Create the private certificate authority, the server certificate and .env.
# Usage: bash deploy/setup.sh <server-ip> <device-id>
# Run it again with a new address to renew only the server certificate.
set -euo pipefail
export MSYS_NO_PATHCONV=1

if [[ $# -ne 2 || ! $1 =~ ^[0-9]+(\.[0-9]+){3}$ || ! $2 =~ ^[A-Za-z0-9_:.-]+$ ]]; then
  echo "usage: bash deploy/setup.sh <server-ip> <device-id>" >&2
  exit 2
fi
server_ip=$1
device_id=$2
root=$(cd "$(dirname "$0")/.." && pwd)
umask 077
mkdir -p "$root/deploy/secrets"
cd "$root/deploy/secrets"

extfile=""
cleanup() {
  rm -f "$root/deploy/secrets/server.csr"
  if [[ -n $extfile ]]; then
    rm -f "$root/deploy/secrets/${extfile#./}"
  fi
}
trap cleanup EXIT

if [[ ! -f ca.key ]]; then
  openssl ecparam -name prime256v1 -genkey -noout -out ca.key
  openssl req -x509 -new -key ca.key -sha256 -days 3650 -out ca.crt \
    -subj "/CN=Noise Monitor private CA" \
    -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign"
fi

# The TLS library on the ESP32 compares only DNS entries, so the address is
# listed both as an IP entry (browsers) and as a DNS entry (device).
extfile=$(mktemp server.ext.XXXXXX)
printf '%s\n' \
  "subjectAltName=IP:$server_ip,DNS:$server_ip,DNS:localhost,IP:127.0.0.1" \
  "basicConstraints=CA:FALSE" \
  "extendedKeyUsage=serverAuth" > "$extfile"

openssl ecparam -name prime256v1 -genkey -noout -out server.key
openssl req -new -key server.key -subj "/CN=$server_ip" -out server.csr
openssl x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial -sha256 -days 397 \
  -out server.crt -extfile "$extfile"
rm -f server.csr "$extfile"
extfile=""

rand_hex() { openssl rand -hex "$1" | tr -d '\r'; }

cd "$root"
if [[ -f .env ]]; then
  sed -i "s/^SERVER_NAME=.*/SERVER_NAME=$server_ip/; s/^DEVICE_ID=.*/DEVICE_ID=$device_id/" .env
else
  cat > .env <<EOF
SERVER_NAME=$server_ip
HTTPS_PORT=443
DEVICE_ID=$device_id
DEVICE_KEY=${DEVICE_KEY:-$(rand_hex 24)}
READ_KEY=$(rand_hex 24)
DASHBOARD_USER=viewer
DASHBOARD_PASSWORD=$(rand_hex 8)
EOF
fi

# Ready to include from firmware/include/config.local.h.
{
  echo '#pragma once'
  printf '#define NOISE_CA_CERT'
  while IFS= read -r line || [[ -n $line ]]; do
    line=${line//$'\r'/}
    printf ' \\\n  "%s\\n"' "$line"
  done < deploy/secrets/ca.crt
  echo
} > deploy/secrets/noise_ca.h

echo "Created .env and deploy/secrets/. Keep both private; ca.key signs new certificates."
echo "The dashboard login is in .env. Start with: docker compose up -d --build"
