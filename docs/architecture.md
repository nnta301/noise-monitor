# Planned architecture

```mermaid
flowchart LR
  MIC[Microphone] --> ESP[ESP32 firmware]
  ESP -->|Per-second P2P, 10-second batch| API[Backend API]
  API --> DB[(SQLite)]
  DB --> UI[Dashboard]
  ESP --> LED[Dim LED: local alert]
```

## Responsibilities

- **Firmware:** sampling, P2P calculation, 30-second threshold tracking, LED control, packet sequencing, and retries where possible.
- **Backend:** contract ingestion and validation, deduplication, data storage, missing-sample detection, and query services.
- **Dashboard:** presentation of the latest status, history, events, and reports; it must not present P2P as dB SPL.
- **SQLite:** storage for telemetry and derived data needed within the initial scope.

## Data flow and alerts

Firmware calculates a P2P value for each second, groups 10 samples into a telemetry packet, then sends it to the API. The backend identifies packets uniquely by device identity, boot instance, and packet sequence. Firmware turns the LED on when at least 24 of the last 30 seconds have a median at or above the threshold. The API applies the same rule to stored packets when events or a nightly report are requested, so packets that arrive late are included.

When connectivity is lost, the device keeps packets in RAM and then in flash (about 26 hours) and resends them after the newest ones. Time comes from NTP; packets measured before the first answer are dated when they are sent.

In a deployment, a reverse proxy provides HTTPS, dashboard login, and the read key. See [deployment](../deploy/README.md).
