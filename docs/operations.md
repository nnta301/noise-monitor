# Operating guide

## Alert rule

The LED, the dashboard banner, and the nightly report start an alert by the same rule: noise is
reported when **at least 24 of the last 30 seconds** have a median at or above the
threshold.

The LED goes out only when fewer than 12 of the last 30 seconds are loud, so that it does not
flicker. The banner and the report have no such margin, so they can split one LED alert
into several events.

The device follows the background and sends the threshold it uses with every packet
([details](../firmware/README.md)). While **Match device** is ticked, the dashboard uses that value.
Untick it to try another one; this does not change the light. For packets without a reported
threshold (before 2026-12-27, afternoon) the entered value applies: use 55 for the trial nights 1 and 2.

Two filters keep short sounds out:

1. Each second is split into twenty 50 ms windows and the *median* window counts.
   A bang shorter than half a second barely changes it.
2. One loud second is not enough; 24 of 30 are needed. A door, a cough, or a
   dropped object lasts a few seconds at most.

Repeated sounds that together fill 24 of 30 seconds do count. The system measures
level and duration only; it cannot tell what made the sound.

## Calibrating the threshold

This is needed only with `NOISE_ALERT_AUTO` set to `false`; the tool tests fixed thresholds only.
A fixed threshold depends on the room, the placement, and the microphone gain. Fix
all three first; changing any of them requires a new calibration.

1. **Night 1: collect.** Keep a diary of noise that was really disturbing, as a CSV
   file with local times. Include some deliberate tests, such as music for two
   minutes from the place where noise is expected. Also open and close the
   door a few times, without adding it to the diary.

   ```csv
   start,end
   2026-12-27T23:10:00,2026-12-27T23:12:00
   ```

2. **Choose.** The tool tries every threshold and recommends the middle of the range that
   finds the most diary periods with the least other alert time.

   ```shell
   python -m noise_monitor.calibration --db <database> --device <id> \
     --first-night 2026-12-26 --nights 1 --diary diary.csv
   ```

3. **Apply** the value to `NOISE_ALERT_MEDIAN` in `config.local.h`, set `NOISE_ALERT_AUTO` to
   `false`, and flash. The dashboard follows while **Match device** is ticked. Do not change it again during the trial.
4. **Following nights: check** with data that was not used for the choice.

   ```shell
   python -m noise_monitor.calibration --db <database> --device <id> \
     --first-night 2026-12-27 --nights 1 --diary diary.csv --check <threshold>
   ```

Report how many diary periods were found and how many other alert minutes appeared.
The automatic threshold has one known weakness: a constant noise that lasts longer than about 54
minutes is learned as normal, sooner during the first hour after power-up.

## Three-night trial

Before starting: final placement, gain fixed, mains power, sleep
disabled on the server, at least 1 GB of free disk space, code frozen.

Every morning, copy the values from the nightly report:

| Night | Time measured | Longest gap | Restarts | Packets missing | Typical level | 95th percentile | Events | Remarks |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 (2026-12-25, 02:22–08:43) | 100% | 10 s | 0 | 0 | 26 | 36 | 0 | The first packet carried a wrong time, which shows as the gap |
| 2 (2026-12-27, 00:11–08:00) | 100% | 0 s | 0 | 0 | 30 | 61 | 3 (275 s) | Source of the events unknown |
| 3 (2026-12-27, 23:00–07:00) | 100% | 0 s | 0 | 0 | 54 | 64 | 5 (231 s) | Automatic threshold, 60 to 65 during the night. Source of the events unknown |

Nights 1 and 2 use the fixed threshold 55. Night 3 uses the automatic threshold; at the
fixed threshold 55 the same data gives 22 events, because the typical level was already 54.
Gain or placement differed between the nights, so their levels and events must not be compared.

Nights are evaluated separately, then summarized. A night with less than
90% measured time is reported but left out of comparisons between nights; missing time is
never treated as quiet. Do not average events over missing nights.

Delivery time for the whole trial:

```shell
python -m noise_monitor.latency --db <database> --device <id> --since 2026-12-27T15:00:00Z
```

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Dashboard shows STALE | Device power, then Wi-Fi, then `docker compose ps`; the device keeps up to about 26 h of packets and sends them later |
| Dashboard shows the fallback notice | The API is unreachable; the values shown are examples, not measurements |
| `http_status=401` in the device log | `NOISE_DEVICE_KEY` differs from the server |
| `http_status=-1` in the device log | Wrong address, firewall, or a certificate from another CA |
| `sync=monotonic` for a long time | The network blocks NTP |
| Level always 0 or `missing` | Microphone wiring in [hardware](hardware.md) |
| Chart is noisy in a quiet room | Move the microphone wire away from the USB cable; try another power supply |
| LED never turns on | Orientation of the LED, GPIO25, and the threshold shown on the dashboard with **Match device** ticked; the sound may be too quiet for it |

## Security checklist

State on 2026-12-27:

- [x] `.env`, `deploy/secrets/`, and `config.local.h` are not in Git
- [x] Each device has its own key, bound to its device ID; reading needs a different key
- [x] The device uploads over HTTPS and refuses an untrusted certificate (tested on the device)
- [x] Payloads are checked against the schema and limited to 64 KB
- [x] No audio is stored or sent
- [ ] Only the HTTPS port is reachable from other machines. During development the API also
      listens on port 8000 on the local network
- [ ] Keys on the ESP32 are encrypted. They are in plain flash memory, readable by anyone holding the device
- [x] Requests are rate limited (per valid key with a shared bucket for unknown keys, `429` with `Retry-After: 1`)
- [ ] A backup of the database exists on another disk (`deploy/backup.sh` creates verified backups; leave unticked until a copy is stored on another disk)
- [ ] Keys are replaced after a device or laptop is lost, and when the system changes owner
