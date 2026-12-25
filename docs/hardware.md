# Hardware

## Confirmed prototype hardware (2026-12-21)

- **Board / Chip:** ESP32 DevKit 30-pin (USB-C, CH340C USB-to-serial bridge, AMS1117-3.3 regulator), classic dual-core `ESP32-D0WD-V3` (rev v3.1), 40 MHz crystal.
  - PlatformIO environment: `esp32dev_example` (do not flash `esp32dev_sampling_compile`, which is a CI compile check only).
  - Device ID: uppercase Wi-Fi MAC reported by firmware, `20:9B:A9:xx:xx:xx` (masked here; keep the full value in local configuration).
- **Microphone module:** `GY-MAX4466` electret microphone amplifier (2.4–5.5 V supply, back-side adjustable gain trimpot).
  - Front-side pin order (left → right, mic capsule facing viewer): `OUT – GND – VCC`.
  - Back-side pin order (left → right, trimpot facing viewer): `VCC – GND – OUT`.
- **Power supply:** USB 5 V (laptop port or 5 V 2 A charger) feeding the board's AMS1117-3.3 regulator. Only the ESP32 `3V3` and `GND` pins supply the breadboard and microphone — `VIN` (5 V) is never used.

## Voltage compatibility & pre-connection measurements

Measured with an XL830L multimeter on the `20 V DC` range before connecting `OUT` to `GPIO34`:

- Breadboard `+` rail vs. `−` rail: `~3.3 V` (approximate, matching expected 3.3 V rail).
- `GY-MAX4466` `OUT` vs. `−` rail in a quiet room: `~1.65 V` DC bias (half of 3.3 V), fluctuating around `1.65 V` when speaking near the microphone.
- This keeps the signal safely within the classic ESP32 ADC1 input range with `ADC_11db`.

## Wiring

The ESP32 sits off the breadboard (vertical 830-hole breadboard, active right half rows `1–25`, avoiding the power rail split around row `30`). The `GY-MAX4466` is connected via three Male–Female jumper wires so the microphone stays unobstructed and the back-side gain trimpot remains accessible for calibration.

| From | To | Notes |
| --- | --- | --- |
| ESP32 `3V3` (right, bottom-most) | Breadboard `+` rail (red, row 5) | Male–Female jumper; never use `VIN` |
| ESP32 `GND` (right, above `3V3`) | Breadboard `−` rail (blue, row 5) | Male–Female jumper |
| Breadboard `+` rail (row 12) | `A12` | Short Male–Male jumper (`VCC` row) |
| Breadboard `−` rail (row 11) | `A11` | Short Male–Male jumper (`GND` row) |
| `GY-MAX4466` `OUT` | `C10` | Male–Female jumper (`OUT` row) |
| `GY-MAX4466` `GND` | `C11` | Male–Female jumper (same row as `A11`) |
| `GY-MAX4466` `VCC` | `C12` | Male–Female jumper (same row as `A12`) |
| Breadboard `E10` | ESP32 `D34` (`GPIO34`, left, 4th from top) | Male–Female jumper; ADC1 signal wire kept away from USB cable |

## Firmware sampling configuration

Configured locally in ignored `firmware/include/config.local.h` (never commit Wi-Fi credentials or device keys):

- `NOISE_ADC_PIN 34` (ADC1, 12-bit, `ADC_11db` — remains available when Wi-Fi is active)
- `NOISE_SAMPLE_PERIOD_US 2000` (best-effort 500 Hz sampling, 50 ms P2P windows)
- `NOISE_CLIP_LOW 0`, `NOISE_CLIP_HIGH 4095`
- `NOISE_TIMEZONE "Asia/Ho_Chi_Minh"`
- `NOISE_HARDWARE_CONFIRMED true` (set locally after confirming hardware above)

## Gain calibration and physical test results (2026-12-22)

All values are relative ADC units, not dB SPL. Numbers come from local serial
logs and packets stored by the project API, which are kept outside Git.

- **Gain:** the trimpot was turned down in two small adjustments from the factory position. The position is fixed for later tests; there is no numeric gain reading.
- **Time synchronization:** in the charger run, sequences 0–1 were `monotonic` and later packets were `synced`.

| Test | Observation | Result |
| --- | --- | --- |
| Quiet / music / quiet, phone at ~1 m, 30 s each | Average median 57.4 / 58.1 / 59.3; average peak 126.3 / 128.5 / 134.2 | Inconclusive: music was not distinguishable from the room floor |
| Quiet / sound / quiet, repeated 2026-12-25: iPhone speaker ~10 cm from the microphone, loud but below maximum volume, two rounds, ~30 s each | Average median 46.7 / 81.3 / 43.2 and 43.1 / 80.4 / 44.6, at least 1.7 times the quiet level in both rounds | Pass: repeatable relative response at close range |
| Clipping and recovery | Two close loud claps reached peaks 2330 and 2767 with `clipping`; the following seconds returned to `ok` | Pass |
| Successive batches | 11 consecutive packets (sequences 213–223), all `synced`, HTTP 202, `acknowledged=true`; 486–498 samples/s, no missing seconds | Pass |
| Router powered off | 96 of 96 sensor lines at one-second intervals, 485–500 samples/s, all `ok`; sequences 257–272 were not stored, uploads resumed at 273 | Pass: sampling continued and uploads recovered |
| 5 V 2 A charger and reboot | New boot ID, sequence restarted at 0; median 29–49 (average 35.4 over 140 s) versus 39–58 (average 49.1) in the last 20 s on laptop USB | Pass: no added noise seen from the charger in this short comparison |
| Alert LED, 2026-12-25, classroom noise, test threshold 60 | Expected from stored packets: on 11:01:49, off 11:04:32, on 11:05:02, off 11:07:04. The LED was watched and changed as listed | Pass |
| Server unreachable for about 3 minutes, 2026-12-25 (Wi-Fi connected, server port blocked) | 17 packets were kept in RAM and all 17 were stored within about 4 s once the port opened, with correct measurement times | Pass for a short outage |

Use the median to compare sound levels. In the repeated test, isolated spikes of
about 2000 also appeared in quiet periods, so the one-second peak did not
separate the two conditions. The source must be placed at the same distance and
volume when this test is repeated in the enclosure.

The serial capture of the router test ended before the router recovered: it shows sequences 257–260
dropped as offline, while the rest of the gap and the recovery come from the API
database.

## Known issues and pending work

- A quieter source at ~1 m was not distinguishable from the room floor. Sensitivity at the intended placement distance is still to be checked.
- The 2026-12-22 firmware lost 13 of 267 packets outside the router test (about 5%) when network delivery stalled. With uploads resent for up to 60 seconds, a 30-minute run on 2026-12-25 stored all 179 packets; 10 of them needed a resend. The cause of the stalls themselves is still unknown.
- Enclosure layout, post-enclosure measurement, and wiring and device photos.
- The backlog has been tested on the device for about 3 minutes only. A longer outage, which moves packets to flash, is still to be tested.

## Alert LED (wired 2026-12-25)

Wired with USB unplugged, away from the microphone rows:

| From | To | Part |
| --- | --- | --- |
| ESP32 `D25` (GPIO25) | `A18` | Male–Female jumper |
| `C18` | `C22` | 330 Ω resistor |
| `D22` | `D23` | LED: long leg (anode) in `D22`, short leg in `D23` |
| `A23` | Breadboard `−` rail (row 23) | Short Male–Male jumper |

Use a red, yellow, or green LED: at the default brightness the pin gives about
2.2 V, too low for most blue and white LEDs.

See the [firmware instructions](../firmware/README.md) for local configuration
and the [producer acceptance procedure](producer-acceptance.md) for the test steps.
