#!/usr/bin/env bash
# Create a consistent, integrity-checked backup of the running API database.
# Usage: bash deploy/backup.sh <destination-dir> [keep]
set -euo pipefail
export MSYS_NO_PATHCONV=1

usage() {
  echo "usage: bash deploy/backup.sh <destination-dir> [keep]" >&2
  exit 2
}

if [[ $# -lt 1 || $# -gt 2 || -z $1 ]]; then
  usage
fi

keep_raw=${2:-14}
if [[ ! $keep_raw =~ ^[0-9]+$ ]]; then
  echo "keep must be an integer >= 1" >&2
  exit 2
fi
keep=$((10#$keep_raw))
if (( keep < 1 )); then
  echo "keep must be >= 1" >&2
  exit 2
fi

umask 077
dest_arg=$1
mkdir -p "$dest_arg"
dest=$(cd "$dest_arg" && pwd)

root=$(cd "$(dirname "$0")/.." && pwd)
stamp=$(date -u +%Y%m%dT%H%M%SZ)
filename="noise-monitor-${stamp}.sqlite3"
remote_tmp=".backup-${stamp}-$$.sqlite3"
local_tmp=".backup-${stamp}-$$.sqlite3"
dest_tmp="$dest/.tmp-${filename}-$$"
container_tmp_created=0

cleanup() {
  rm -f "$root/$local_tmp" "$dest_tmp"
  if (( container_tmp_created )); then
    (cd "$root" && docker compose exec -T api rm -f "/data/$remote_tmp") >/dev/null 2>&1 || true
  fi
}
trap cleanup EXIT

cd "$root"

container_tmp_created=1
docker compose exec -T api python -c '
import sqlite3, sys
src, dst = sys.argv[1], sys.argv[2]
conn = sqlite3.connect(src, timeout=30)
try:
    conn.execute("VACUUM INTO ?", (dst,))
finally:
    conn.close()
chk = sqlite3.connect(dst)
try:
    rows = chk.execute("PRAGMA integrity_check").fetchall()
finally:
    chk.close()
if rows != [("ok",)]:
    sys.exit(f"integrity_check failed: {rows}")
' /data/noise-monitor.sqlite3 "/data/$remote_tmp"

# Copy to a relative path first so Git Bash + MSYS_NO_PATHCONV works with Windows docker.exe.
docker compose cp "api:/data/$remote_tmp" "./$local_tmp"
docker compose exec -T api rm -f "/data/$remote_tmp"
container_tmp_created=0

mv "./$local_tmp" "$dest_tmp"
mv "$dest_tmp" "$dest/$filename"

LC_ALL=C
shopt -s nullglob
matches=("$dest"/noise-monitor-[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]T[0-9][0-9][0-9][0-9][0-9][0-9]Z.sqlite3)
backups=()
for path in "${matches[@]}"; do
  [[ -f $path ]] && backups+=("$path")
done
if (( ${#backups[@]} > keep )); then
  remove_count=$(( ${#backups[@]} - keep ))
  for (( i = 0; i < remove_count; i++ )); do
    rm -f -- "${backups[i]}"
  done
fi

echo "Saved backup: $dest/$filename"
