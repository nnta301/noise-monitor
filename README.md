# Noise Monitor

Noise Monitor is an IoT project for monitoring noise in a sleep environment. The system measures signals using an ESP32 and microphone, processes them locally, and sends numeric features to a server; it does not record or transmit raw audio.

**Status:** the system runs with a real ESP32 and microphone on a local network:
measurement, storage, live dashboard, sustained-noise alert, events, and nightly
reports. The alert LED works on the device, and the offline backlog recovered every
packet after the server was off for 17 minutes and after the router was switched off. The
device uploads over HTTPS and refuses an untrusted certificate. The three-night trial is in
progress: the first two nights stored 5104 of 5104 packets. Losing power with packets waiting
and outages of several hours are not yet verified. See
[hardware results](docs/hardware.md) and [known errors](docs/error-log.md).

## Goals

- Continuously read signals and send telemetry every 10 seconds.
- Track the current level, history, events, and nightly reports.
- Detect levels exceeding a threshold for 30 seconds and provide a dim LED alert on the device.
- Support reconnection and handling of data gaps.

Peak-to-Peak (P2P) is a relative signal metric, **not dB SPL** without acoustic calibration. Filtering by magnitude and duration also does not identify sound types.

## Technologies

- Firmware: C++, Arduino framework, PlatformIO.
- Hardware: 30-pin ESP32 development board and a GY-MAX4466 microphone module.
- Data transport: HTTPS through a proxy with a private certificate authority; plain HTTP only for local development.
- Backend: FastAPI, SQLite.
- Dashboard: React, TypeScript.

## Structure

```text
firmware/   device firmware
backend/    API and storage
dashboard/  monitoring interface
shared/     shared contracts and resources
scripts/    development support tools
deploy/     containers, HTTPS proxy, and setup script
docs/       requirements, architecture, hardware, workflow, and sprints
```

## Documentation

- [Requirements](docs/requirements.md), [architecture](docs/architecture.md), [hardware](docs/hardware.md), and [workflow](docs/workflow.md)
- [Telemetry contract](docs/contracts/telemetry.md)
- [Handover and user guide](docs/handover.md), [deployment](deploy/README.md), and [operating guide](docs/operations.md)
- [Error log](docs/error-log.md) and [risk register](docs/risk-register.md)
- [Roadmap](docs/sprints/README.md) and [Sprint 1](docs/sprints/sprint-01.md)

## Running locally

For deployment with HTTPS in two commands, see [deployment](deploy/README.md). For development, start the components in this order:

1. **Backend:** follow [backend/README.md](backend/README.md) to install the package, set the device and read keys, and start the API with `uvicorn`.
2. **Simulator (instead of a real device):** follow [scripts/README.md](scripts/README.md). Register the simulator's device ID and key in the backend configuration.
3. **Dashboard:** a React + TypeScript application.

   ```shell
   cd dashboard
   npm ci
   npm run dev
   ```

   Set these Vite variables before `npm run dev`:
   - `VITE_API_BASE_URL`: API base URL. Default: `http://localhost:8000`.
   - `VITE_DEVICE_ID`: device ID to query. Default: `esp32-sleep-monitor-01`; use the simulator's device ID when running with the simulator.
   - `VITE_READ_KEY`: read key sent as `X-Read-Key`. It is embedded in the browser bundle, so use a development-only key.
