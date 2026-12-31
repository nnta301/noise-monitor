# Deployment

One host runs the API and the dashboard in containers behind HTTPS. The device
and people use the same address.

| Path | Who | Authentication |
| --- | --- | --- |
| `POST /api/v1/telemetry` | Device | `X-Device-Key`, checked by the API |
| Everything else | People | User name and password; the proxy then adds the read key, so the browser never receives it |

## Start

Requirements: Docker with Compose, OpenSSL, about 1.5 GB of free disk space for
the build, and a fixed LAN address for the host.

```shell
bash deploy/start.sh <server-ip> <device-id>
```

`start.sh` runs `deploy/setup.sh` and then `docker compose up -d --build --wait`.
`setup.sh` creates a private certificate authority, a server certificate, and
random keys in `.env` and `deploy/secrets/`. Neither is tracked by Git. Running
`start.sh` again keeps existing keys, the CA, and stored data. To keep the key
already stored on a device, run `DEVICE_KEY=<key> bash deploy/start.sh ...` the
first time. When `.env` already exists, its key is kept and `DEVICE_KEY` is ignored.

Import `deploy/secrets/ca.crt` into the browser as a trusted authority, open
`https://<server-ip>/`, and log in with the values from `.env`.

## Windows host notes

- Run the scripts from **Git Bash** with **Docker Desktop** running. `.gitattributes`
  keeps shell scripts, `deploy/Caddyfile`, and Dockerfiles with LF line endings.
- Give the PC a fixed LAN address (DHCP reservation or static IP).
- Allow inbound **TCP 443** on the **Private** network profile in Windows Firewall.
- Disable sleep and hibernation while on AC power so the host stays up unattended.

## Point the device at it

1. Copy `deploy/secrets/noise_ca.h` to `firmware/include/noise_ca.local.h`.
2. In `firmware/include/config.local.h`, add `#include "noise_ca.local.h"`, set
   `NOISE_ENDPOINT` to `https://<server-ip>/api/v1/telemetry`, and set
   `NOISE_DEVICE_KEY` to `DEVICE_KEY` from `.env`.
3. Build and flash. The device rejects any server without a certificate from this CA.

If the host address changes, run `setup.sh` with the new address, restart the
stack, and change `NOISE_ENDPOINT`. The CA stays the same.
The server certificate is valid for 397 days.

## Backup and existing data

```shell
# Consistent, integrity-checked copy while the service is running (default: keep 14)
bash deploy/backup.sh <destination-dir> [keep]
```

This runs `VACUUM INTO` and `PRAGMA integrity_check` inside the `api` container,
copies the file to `<destination-dir>/noise-monitor-<UTC timestamp>.sqlite3`,
and removes only older files matching that pattern beyond `keep`.

Daily schedule examples:

```shell
# Linux cron (03:00 every day)
0 3 * * * cd /path/to/noise-monitor && bash deploy/backup.sh /path/to/backups 14
```

```powershell
# Windows Task Scheduler (03:00 every day, Git Bash)
schtasks /Create /SC DAILY /ST 03:00 /TN "NoiseMonitorBackup" /TR "\"C:\Program Files\Git\bin\bash.exe\" -lc \"cd /c/path/to/noise-monitor && bash deploy/backup.sh /d/noise-backup 14\""
```

`docker compose down` keeps the data; `docker compose down -v` deletes it.

## Status

Checked on 2026-12-25 with the API image and the proxy: login, device key,
certificate verification with TLS 1.2 and 1.3, restart without data loss, and backup.
The dashboard image build did not finish locally because the disk was
full; CI builds the whole stack. On 2026-12-27 the ESP32 uploaded
through the proxy over HTTPS and refused an untrusted certificate. In that test the API ran
directly on the host; the device has not been used with the complete Compose stack yet.
