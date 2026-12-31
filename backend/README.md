# Backend API

The FastAPI backend accepts numeric telemetry features only. It never stores raw audio, waveforms, recordings, or secrets.

## Setup and configuration

Use Python 3.10 or later from the repository root:

```shell
python -m venv .venv
# POSIX shells:
. .venv/bin/activate
# Windows PowerShell (use instead of the POSIX command):
.venv\Scripts\Activate.ps1
python -m pip install -e "backend[dev]"
```

Set sanitized local values; do not commit runtime databases or real secrets:

```shell
NOISE_MONITOR_DB_PATH=./noise-monitor.sqlite3
NOISE_MONITOR_DEVICE_KEYS_JSON={"esp32-bedroom-01":"replace-device-key"}
NOISE_MONITOR_READ_KEYS_JSON={"dashboard-dev":{"key":"replace-read-key","device_ids":["esp32-bedroom-01"]}}
NOISE_MONITOR_CORS_ORIGINS=http://localhost:5173
NOISE_MONITOR_FRESH_AFTER_SECONDS=30
```

Device keys map a device ID to a non-empty unique key. Read keys map each reader identity to an object with a non-empty unique `key` and explicit, non-empty `device_ids`. Wildcards are not supported. Invalid, empty, duplicate, or ambiguous keys prevent startup.

```shell
uvicorn noise_monitor.app:create_app --factory --app-dir backend --reload
```

Development CORS is opt-in and does not authorize callers. A dashboard used outside development must not receive a read key in a browser bundle; the [deployment](../deploy/README.md) proxy logs people in and adds the key.

## API permissions and examples

`POST /api/v1/telemetry` requires `X-Device-Key`. It must match the configured key for the payload's `device_id`; missing, unknown, or cross-device keys return `401`/`device_authentication_failed`.

`GET /api/v1/devices/{device_id}/latest` and `/history` require `X-Read-Key`. Missing or unknown keys return `401`/`read_authentication_failed`; a known reader outside the device allow-list gets `403`/`device_access_denied`.

```shell
curl -X POST http://127.0.0.1:8000/api/v1/telemetry -H "Content-Type: application/json" -H "X-Device-Key: replace-device-key" --data @shared/fixtures/quiet_baseline.json
curl http://127.0.0.1:8000/api/v1/devices/esp32-bedroom-01/latest -H "X-Read-Key: replace-read-key"
```

A new packet returns `202`/`accepted`; an identical retry is `202`/`duplicate`; a changed payload with the same packet key is `409`/`idempotency_conflict`. Malformed and invalid bodies use the shared `400` validation envelope rather than FastAPI's default `422`.

Telemetry bodies are limited to 65,536 bytes, including streamed bodies without a
Content-Length header. Larger requests receive `413`/`payload_too_large`.
Requests are rate limited in memory before reading the body using a token bucket per valid credential (`X-Device-Key` for telemetry, `X-Read-Key` for reads) and one shared bucket for missing or unknown credentials (default 10 requests/s, burst 100; `/openapi.json` is excluded). Over-limit requests receive `429`/`rate_limited` in the standard error envelope with `Retry-After: 1`.
Future synced measurement timestamps have freshness `unknown`.
Timestamp range parameters require full RFC 3339 date-times with explicit offsets.
RFC 3339 sort keys preserve all accepted fractional digits, including precision
beyond microseconds. Only freshness age calculations use microsecond precision.
Stored payloads retain the original timestamp. Equal measurement instants use
the documented boot ID/sequence tie-breaker.
SQLite startup rebuilds legacy timestamp sort keys from the original payload
in a transaction; packet contents and receipt times are preserved.
The wheel includes the authoritative schemas directly from `shared/`, so regular
installations do not need the repository tree at runtime.

## Query semantics and storage

`latest` and `history` default to `time_sync_status=synced`; they never substitute receipt time for measurement time. Responses include both `measurement_time` and `received_at`. Only synced data has calculated `fresh`/`stale` status; unsynced and monotonic data are `unknown`.

History accepts `time_sync_status`, optional `from_at`/`to_at`, `page_size` (1–100; default 50), and opaque `cursor`. It sorts descending by selected measurement-time representation, then `boot_id` ascending and `sequence` descending. Use `next_cursor` with unchanged filters. Synced/unsynced ranges use RFC 3339; unsynced timestamps remain device-reported. Monotonic ranges use integer milliseconds and require `boot_id`, so boots are never compared on one time axis.

`GET /api/v1/devices/{device_id}/events` lists sustained-noise events: at least 24 of 30 seconds with a median at or above `threshold` (default 65, provisional, relative ADC units). `from_at`/`to_at` may span at most 24 hours and default to the last 24 hours.

`GET /api/v1/devices/{device_id}/reports/nightly` summarizes one night: levels, events, hourly breakdown, coverage, and missing packets. `night` is the local date on which the night begins (default: the latest one), `start`/`end` default to `22:00`/`06:00`, and `tz` to `Asia/Ho_Chi_Minh`. `complete` is false while the night is still running. Missing seconds are reported as missing, never as quiet.

Both accept `match_device=true`: each second is then compared with the `alert_threshold` reported in its packet, and `threshold` covers only seconds without one. The report returns the range used as `device_threshold` (null if none was reported).

Both need `X-Read-Key`, use synced packets only, and are computed on request, because packets delivered late after an outage would make stored events wrong.

SQLite `packets` has primary key `(device_id, boot_id, sequence)` and index `idx_packets_device_time` on device, time status, measurement sort value, boot ID, and sequence. It retains canonical packet JSON (features and metadata) and a separate receipt time only.

## Validation

```shell
python -m ruff check backend
python -m pytest backend/tests
python scripts/validate_schema.py
git diff --check
```

`backend/postman/noise-monitor-api.postman_collection.json` is a synthetic Postman collection. Set keys only in a local Postman environment, never in the collection or browser bundle.

## Follow-up work outside issue #4

Docker Compose, HTTPS, and the proxy with dashboard login were added later; see [deployment](../deploy/README.md). Results of the load test and the overnight runs are in the [validation notes](../docs/validation-sprint-01.md) and [hardware](../docs/hardware.md). Continuous multi-day running is not validated. Per-user dashboard user authentication and the proxy that enforces caller and device permissions are likewise a dashboard/integration dependency, not an end-to-end security claim for this backend issue.
