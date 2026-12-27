# Firmware

Arduino/PlatformIO firmware extracts relative ADC P2P features locally and
uploads contract-v1 batches to the local test API. No raw audio is retained or
transmitted. The board, microphone, wiring, and supply in use are recorded in
[hardware](../docs/hardware.md). `esp32dev_example` is the target for this
classic dual-core ESP32. Confirm the hardware before flashing another board; other variants
may need a different environment, ADC settings, and task/core placement.

## Build and configure

Run from the repository root:

```shell
python3 -m venv .venv
.venv/bin/python -m pip install -r scripts/requirements-dev.txt
.venv/bin/pio run -d firmware -e esp32dev_example
cp firmware/include/config.example.h firmware/include/config.local.h
```

Edit the ignored local header for Wi-Fi, endpoint, optional device key,
timezone, ADC pin, clipping limits, and sample period. Only enable
`NOISE_HARDWARE_CONFIRMED` after recording the actual hardware. Without it,
the example compiles but does not sample. Dependencies are pinned in
`platformio.ini`. The backend requires `X-Device-Key` to match this device's configured identity.
Configure the key locally and register the Wi-Fi MAC device ID with the backend
using `NOISE_MONITOR_DEVICE_KEYS_JSON`; never commit either real configuration.

For a confirmed compatible board, build, flash, and monitor (replace the port):

```shell
.venv/bin/pio run -d firmware -e esp32dev_example
.venv/bin/pio run -d firmware -e esp32dev_example -t upload --upload-port /dev/cu.usbserial-EXAMPLE
.venv/bin/pio device monitor -b 115200 --port /dev/cu.usbserial-EXAMPLE
```

## Features and diagnostics

- Example: 12-bit ADC1 GPIO34, `ADC_11db`, target period 2000 microseconds
  (500 Hz), best effort under RTOS scheduling. Record actual sample counts,
  microphone gain, and supply during hardware validation.
- Each 50 ms window keeps min/max only. Twenty window P2Ps form a second:
  median is the integer floor of the mean of the middle two; peak is the max.
- Every second logs counts of samples, invalid readings, clipped readings,
  valid windows, median, peak, and quality flag. ADC rails 0/4095 count as
  clipping by default. Invalid readings take precedence over clipping.
  Any empty window makes the second `missing`, with both features `null`.
  An unplugged analog microphone may still yield plausible values; software
  alone cannot reliably diagnose this wiring fault.
- Every ten seconds a batch receives a sequence (starting at zero), random
  UUIDv4 boot identity, and Wi-Fi MAC device identity. After Wi-Fi
  connects, the device starts non-blocking NTP synchronization. Batches started
  with a valid clock send `measured_at` as UTC with `time_sync_status=synced`;
  earlier batches send batch-start milliseconds from the 64-bit ESP timer with
  `time_sync_status=monotonic`. The network must allow outbound NTP.
  No server receipt time or fabricated UTC replaces measurement time.
- Upload runs on a separate task/core with a 2-second connect and 5-second read
  timeout. Wi-Fi modem sleep is disabled to reduce delivery delays.
- With `NOISE_ALERT_AUTO` set to `true`, the threshold follows the background: the level exceeded in
  90% of the last 60 minutes, known as L90 in environmental noise measurement. Only seconds with
  the flag `ok` count. The threshold is 1.25 times this level and at least 14 units above it;
  the 14 units decide while the level is below about 58.
  `NOISE_ALERT_MEDIAN` applies for the first 120 valid seconds; keep the room quiet meanwhile.
- With a full hour of history, a steady noise is learned as background after about 54 minutes, and
  the light then goes out. With less history this happens sooner: after at most 9 times the quiet
  time measured before it (capped at about 54 minutes), and often much less when the background
  fluctuates. When the noise stops, the level starts to fall after about 6 minutes, but can take
  15 minutes or more to settle.
- The sound needed therefore depends on the background. At a median of about 47 to 56, music at 1.3
  times the background turned the light on in replays of recorded music. In a very quiet room (median about 25 to 30),
  a noise needs about 1.6 times the background; at 1.5 times, the light is on for only part of the time.
- The device cannot tell a lasting rise of the background (gain turned up, device moved, a fan left
  on) from a noise, so the light can stay on for up to 54 minutes. Power the device off and on after
  such a change; it then measures the background again. The history is not kept without power.
- Each packet carries the threshold used for its ten seconds as `alert_threshold`. **Update the
  server before the device:** an older server refuses this field, and refused packets are lost.
  To go back, flash the older firmware first, and only when no packets are waiting: it would
  read the threshold in waiting packets as part of their sequence number.
- New packets are sent first, with up to three attempts. A packet that fails
  because of the network, a missing acknowledgement, or HTTP 408, 429, or 5xx
  joins a backlog and is resent once uploads work again. Other HTTP errors are
  not retried.
- The backlog holds up to 40 packets (about 7 minutes) in RAM, then moves them to
  flash (LittleFS) in 40-packet chunks, up to about 26 hours. The oldest chunk is
  dropped when flash is full. A restart keeps the chunks in flash but loses the
  packets still in RAM. Chunks may be resent after a restart; the API deduplicates.
- Only an NTP answer received during the current boot marks time as `synced`.
  Packets measured before it are dated afterwards when they are sent later.
- The LED alert is decided on the device, so it works without a network. It turns
  on when at least 24 of the last 30 seconds have a median at or above
  the threshold, and off when fewer than 12 do. Missing seconds never count
  as loud. The LED flashes for half a second at boot. It is dimmed by a DAC pin
  rather than PWM to avoid switching noise near the microphone. Connect GPIO25 to
  a 330 ohm resistor, then the LED anode, with the cathode to GND.
- `sensor` messages describe feature quality; `network` messages report HTTP
  status or transport loss. Application logs exclude endpoints, keys, and Wi-Fi
  credentials. With `NOISE_CA_CERT` defined, uploads use HTTPS and only
  accept a server certificate from that CA; without it, plain HTTP is for a local
  test network. See [deployment](../deploy/README.md). Redirects are disabled.

## Tests and acceptance

```shell
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include firmware/test/test_features.cpp -o /tmp/noise-features-test
/tmp/noise-features-test
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include firmware/test/test_alert.cpp -o /tmp/noise-alert-test
/tmp/noise-alert-test
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include firmware/test/test_backlog.cpp -o /tmp/noise-backlog-test
/tmp/noise-backlog-test
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include firmware/test/test_baseline.cpp -o /tmp/noise-baseline-test
/tmp/noise-baseline-test
```

CI runs host feature tests and compiles sanitized example configuration without
hardware. A [wiring photo](../docs/presentations/final/figures/wiring.jpg) is available. Physical results are recorded in [validation notes](../docs/validation-sprint-01.md).

## Firmware contract and active-path builds

Build both sanitized environments without local credentials:

```shell
.venv/bin/pio run -d firmware -e esp32dev_example -e esp32dev_sampling_compile
```

`esp32dev_sampling_compile` enables the sampling/upload path with empty example
credentials so CI also links the active application. It is a compile check only;
do not flash this environment. Real devices still require confirmed hardware
and local configuration.

The device requires HTTP 202 plus a valid `accepted`/`duplicate` acknowledgement
matching its device, boot, and sequence identity. Diagnostics include
`acknowledged=true` only for that response; a 202 status alone is insufficient.
Responses are parsed with a bounded JSON document and normal network timeouts.

After PlatformIO has installed the pinned ArduinoJson dependency, test the same
serializer and acknowledgement validator used by the ESP32:

```shell
c++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include -Ifirmware/.pio/libdeps/esp32dev_example/ArduinoJson/src firmware/test/test_telemetry.cpp -o /tmp/noise-telemetry-test
/tmp/noise-telemetry-test > /tmp/noise-telemetry.jsonl
.venv/bin/python scripts/check_firmware_contract.py < /tmp/noise-telemetry.jsonl
```

Two monotonic and two synced synthetic packets exercise all quality flags, null missing features,
64-bit measurement time and sequence values, and ten-second batch progression.
The Python check applies the shared telemetry schema and semantic validation to
the C++ output. Host assertions reject malformed/mismatched acknowledgements.
See [producer acceptance](../docs/producer-acceptance.md) for the remaining
real-hardware and actual-API observations.
