# Error log and lessons

Problems that actually occurred, with their evidence. Levels are relative ADC
units, not dB SPL. Measurements are in [hardware](hardware.md) and the
[validation notes](validation-sprint-01.md).

| # | Found | Symptom | Cause | Fix | Lesson |
| --- | --- | --- | --- | --- | --- |
| 1 | 2026-12-19 | Dashboard titles and the refresh button label were almost invisible, and normal levels were a flat line at the bottom of the chart | The browser's dark mode gave near-white text on fixed light panels; the Y axis was fixed at 0–5000 while quiet medians are below 100 | Light color scheme, axis scaled to the data, and a Detail / Full range switch (PR #21) | Check the interface with realistic levels and in both browser color modes |
| 2 | 2026-12-22 | The API stored packets from the real board, but the dashboard showed 404 and STALE | The ESP32 has no real-time clock, so packets were `monotonic`; the `latest` and `history` queries return `synced` packets by default | Non-blocking NTP synchronization, with `monotonic` kept as the fallback before the clock is set (PR #22) | Simulated packets were always `synced` and hid this case; tests must cover each time state |
| 3 | 2026-12-22 | Music from a phone at about 1 m gave the same median as the quiet room (57.4 / 58.1 / 59.3) | At that distance and volume the sound did not rise above the noise floor of the setup | Repeated on 2026-12-25 with the speaker at about 10 cm: 46.7 / 81.3 / 43.2 and 43.1 / 80.4 / 44.6 | Record distance and volume, repeat the test, and do not claim sensitivity that was not observed. On 2026-12-26 music at 1 m gave 24 against 19 while quiet; after the gain was raised, quiet music gave 61 against 46 on 2026-12-27, so low gain is the probable cause |
| 4 | 2026-12-22 | 13 of 267 packets (about 5%) were missing outside the router test | Network delivery stalled for up to 41 s and each packet had only one upload attempt. **The root cause of the stalls is still unknown** | Resend the same packet until it is 60 s old, a longer read timeout, a larger queue, and Wi-Fi modem sleep disabled (included in PR #24). The next 30-minute run stored 179 of 179 packets; 10 needed a resend | Expect stalls even on a home network. Resending is safe only because the API recognizes duplicates |
| 5 | 2026-12-25 | Chart points appeared about 9 s earlier than they were measured | The [contract](contracts/telemetry.md) defines `measured_at` as the start of a batch, but the chart used it as the time of the last sample | Sample *i* is placed at `measured_at` + *i* seconds; the live chart ends at the last sample | Both sides must read the same contract; check time alignment with a known sequence |
| 6 | 2026-12-25 | After a restart, sequence 0 was marked `synced` but its time was about 51 s too early; later packets were correct | Probable: the clock value survives a reset without power loss, and firmware accepts any plausible time before NTP has finished in the new boot | A packet is `synced` only after an NTP answer in the current boot; earlier packets are dated afterwards (no recurrence in the restarts checked on the device on 2026-12-25) | A plausible time is not proof of a synchronized clock |
| 7 | 2026-12-25 | Packets that arrived behind newer ones stayed invisible on the live chart until the page was reloaded | The dashboard polled only the latest packet and loaded history once | History is reloaded every 20 s. With four late packets on a test server, the noise episode was missing before the fix and listed after it | A backlog also needs a display that expects old data |
| 8 | 2026-12-26 | The background median in a quiet room ranged from 17 to about 77, and the LED stayed on at threshold 42 | It changed with the placement and the power supply. **The root cause is still unknown** | Moved the device to the place with the lowest background and used the charger instead of the laptop's USB port | Measure the background at the final place and with the final supply before trusting an alert |
| 9 | 2026-12-26 | Opening the serial port restarted the device and lost about 15 packets waiting in RAM | Opening the port toggles the reset line of the USB-to-serial bridge | None; the serial port stays closed during measurements | Observation can disturb the system; use the stored packets instead |
| 10 | 2026-12-26 | The API server did not stop on Ctrl+C and had to be killed | Probable: it waited for dead connections left from the weak Wi-Fi period | Open: set a graceful shutdown timeout. No stored packet was lost | Test shutdown with broken connections, not only clean ones |
| 11 | 2026-12-27 | With the gain and place unchanged, the quiet median changed each time the device was unplugged and connected again: 31, 40, 32, and later 54 and 38 | Not known; a loose wire or the power supply is suspected | The gain was adjusted once more after the last connection, and the device was then left powered | A fixed threshold is fragile. The device should measure its own background after power-up |

## Provisional alert threshold

The dashboard alert (at least 24 of 30 seconds with a median of 65 or more) was
applied to the stored packets of the device after it was written:

- Sound test on 2026-12-25: two detections, one for each loud period.
- 44-minute run on 2026-12-25 outside the sound test: no detections.
- Session on 2026-12-22, with a much higher background level: seven detections,
  one of them longer than 14 minutes. These were not matched to known sounds.

The threshold therefore depends on gain and surroundings.

The night of 2026-12-27 (00:11–08:00, same placement, before the last two gain changes) was calculated with
several thresholds:

| Threshold | 42 | 45 | 50 | 55 | 60 | 70 |
| --- | --- | --- | --- | --- | --- | --- |
| Detections | 9 | 6 | 5 | 3 | 2 | 1 |
| Total time | 1121 s | 750 s | 551 s | 289 s | 263 s | 135 s |

The total is the time the LED would be on, including its slower release. The nightly
report shows shorter events (275 s at threshold 55) because it uses only the 24-of-30 rule.

Nobody was awake to note the sources, so it is not known which were correct. The threshold
was chosen from timed music tests on 2026-12-27 instead: 55, for the gain and placement
in use since that day.
