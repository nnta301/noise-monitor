# Sprint 1 producer validation

This record distinguishes host/synthetic tests from physical-device acceptance.

## Local results — 2026-10-22

Validated on macOS with Python 3.14.7 and Apple Clang:

| Command | Result |
| --- | --- |
| `.venv/bin/python -m unittest discover -s scripts/tests -v` | All 10 tests passed, including temporary loopback HTTP requests |
| `.venv/bin/ruff check scripts/simulate_telemetry.py scripts/tests` | Passed |
| `.venv/bin/python scripts/validate_schema.py` | All 29 shared fixtures passed their expected valid/invalid checks |
| `clang++ -std=c++17 -Wall -Wextra -Werror -Ifirmware/include firmware/test/test_features.cpp -o /tmp/noise-features-test` then `/tmp/noise-features-test` | Passed |
| `PLATFORMIO_CORE_DIR=/tmp/noise-monitor-platformio .venv/bin/pio run -d firmware -e esp32dev_example` | Passed with pinned ESP32 platform and sanitized hardware-disabled example configuration |
| `/tmp/noise-actionlint/actionlint -shellcheck= -pyflakes=` | Passed using actionlint 1.7.12, archive SHA-256 verified against official release checksums |
| `git diff --check` | Passed |

The PlatformIO core cache and actionlint executable were kept outside the
repository. A dry run of `missing` with `--interval 0.01 --duration 0.02`,
fixed start `2026-10-19T22:00:00Z`, and fixed boot UUID emitted two valid packets
with sequences 0/1, timestamps ten measurement seconds apart, and null features
at missing slots 6/7. No physical board, real credentials, or project API was
used. CI jobs were added and validated locally; no hosted CI run is claimed.

## Issue #5

Tests cover fixed scenarios, schema and semantic constraints, identity,
sequence and ten-second timestamps, accelerated cadence, stopped transmissions,
unchanged resends, and HTTP acknowledgements/errors using a local stub.
See `scripts/README.md` for exact commands and expected output.

Actual API storage/deduplication evidence is pending issue #4. Stub acknowledgements
do not prove that the project's API persists only one record.

## Issue #3

`esp32dev_example` is a provisional compile target, not confirmed hardware.
Host tests cover median/peak aggregation, clipping, invalid readings, and
missing windows. See `firmware/README.md` for build/test/flash commands.

Pending hardware evidence:

- Confirmed board, microphone, supply, ADC pin/voltage, attenuation, gain,
  sample period, and wiring photos.
- Quiet/reference-source feature logs with actual counts and timing.
- Continued sampling during Wi-Fi loss and slow API requests.
- Real API HTTP 202 and a received packet matching telemetry v1.

Do not close #3 or claim hardware acceptance before this evidence exists.
Issue #5 also needs real API deduplication evidence. No GitHub issues were
automatically changed or closed.


## Follow-up validation — 2026-10-23

Backend baseline: `b44b3f5` from `main` (issue #4 is implemented). The following
checks were actually run on macOS with Python 3.14.7, Apple Clang, and GCC 14:

| Check | Result |
| --- | --- |
| `.venv/bin/python -m unittest discover -s scripts/tests -v` | 13 passed, including temporary HTTP/SQLite checker tests |
| `NOISE_FIRMWARE_TEST_PACKETS=/tmp/noise-telemetry-gcc.jsonl .venv/bin/python -m unittest discover -s scripts/integration_tests -v` | 3 passed against the actual project API over loopback HTTP and temporary SQLite |
| `.venv/bin/python -m pytest backend/tests -q` | 45 passed; upstream Python 3.14 deprecation warnings |
| Ruff over simulator, new tools, unit tests, and integration tests | Passed |
| `.venv/bin/python scripts/validate_schema.py` | 29 fixtures passed |
| Host feature aggregation executable | Passed with Clang |
| Host telemetry/acknowledgement executable | Passed with Clang and GCC 14 |
| `scripts/check_firmware_contract.py` applied to C++ output | Two packets passed schema, semantic, sequence, and timing checks |
| `PLATFORMIO_CORE_DIR=/tmp/noise-monitor-platformio .venv/bin/pio run -d firmware -e esp32dev_example -e esp32dev_sampling_compile` | Both environments built and linked successfully |
| `/tmp/noise-actionlint/actionlint -shellcheck= -pyflakes=` | Passed |
| `git diff --check` | Passed |

### Issue #5 evidence

The actual project FastAPI application accepted all five fixed-fixture scenarios.
For quiet, rising, peaks, and missing scenarios, two packets were generated at
fake-clock deadlines of 10 and 20 seconds. Stopped transmissions sent one packet
at 10 seconds and waited through 60 seconds without another upload. Every packet
was resent identically: exactly nine packets were stored, with original payloads
unchanged. A dedicated verification also observed `accepted` / `duplicate` with
committed packet counts `0 -> 1 -> 1`. Wrong keys returned HTTP 401 and conflicting
content returned HTTP 409. No external API or real credentials were used.

This supersedes the earlier statement that project API deduplication evidence
was unavailable. The simulator criteria are covered by implementation,
documentation, unit tests, and project API integration. Physical hardware is not
an acceptance criterion for issue #5. Dashboard rendering and sprint-wide
30-minute device integration remain separate work.

### Issue #3 evidence and remaining checks

The same serializer used by the ESP32 generated two synthetic host packets with
all quality flags, null missing values, 64-bit timestamps/sequences, and 10,000 ms
measurement progression. Both were accepted by the actual API and duplicate
resends did not create new records. Firmware acknowledgement validation rejects
unknown outcomes, extra fields, and mismatched identity/sequence values.

Both hardware-disabled and active sampling/upload compile targets passed. The
active target used empty sanitized configuration and was not flashed. No real
ESP32/microphone observations are claimed: board confirmation, wiring photos,
measured sound response, actual sampling during network faults, and a packet
from a physical device remain pending. Follow
[producer acceptance](producer-acceptance.md) to capture those results.

## Physical device validation — 2026-12-22

Run on the board and microphone recorded in [hardware](hardware.md), against the
project API on the local network. This supersedes the pending hardware statements
above, except for the items listed below. Detailed figures are in the hardware
document; the criteria are in [producer acceptance](producer-acceptance.md).

| Check | Result |
| --- | --- |
| Build, flash, and one-second features on the real board | Passed |
| Ten-second batches accepted by the API with HTTP 202 | Passed |
| NTP synchronization with monotonic fallback | Passed |
| Clipping flag and recovery | Passed |
| Sampling during a router outage, then upload recovery | Passed |
| Charger power and new boot identity | Passed |
| Repeatable response to a sound source | Passed on 2026-12-25 with a phone speaker at ~10 cm; inconclusive at ~1 m on 2026-12-22 |

Still pending: a slow-API test and the cause of intermittent network stalls. Sensitivity at
about 1 m, the wiring photo, and the overnight runs were completed later; see [hardware](hardware.md).

A 30-minute run on 2026-12-25 with upload resends enabled produced 1,800 sensor
lines at one-second intervals (484–500 samples/s, none missing) and 179 packets,
all stored by the API. Ten packets needed between two and six attempts.

## Adverse conditions — 2026-12-25

`scripts/integration_tests/test_adverse_conditions.py` runs against the actual
project API with a temporary SQLite database. Client and server ran on one laptop
over loopback, so these figures do not include Wi-Fi or the ESP32.

| Scenario | Result over three runs |
| --- | --- |
| Burst: 50 synthetic devices sending 20 packets each at once | 1000 of 1000 packets stored, no duplicates, in 2.3–3.4 s; 95th percentile request time about 300–430 ms, maximum below 470 ms |
| Server stopped for about 1 s while a client sends 20 packets | 20 of 20 packets stored; a typical run had 11 failed attempts, all resent |

The restart test uses the same resend rule as the firmware, but not the firmware
itself. At that time longer outages lost packets older than about 60 s; the backlog added
later keeps them, see [hardware](hardware.md).

| Condition | Evidence |
| --- | --- |
| Network loss | Real device with the router off on 2026-12-22, before resending was added: sampling continued, 16 packets were lost, uploads recovered |
| Server restart | Automated test above |
| Malformed data | Backend tests and invalid shared fixtures: rejected with HTTP 400 |
| Burst | Automated test above |

## Display delay — 2026-12-25

The real device, API, and dashboard ran for 30 minutes with a browser on the server
laptop. The delay counts from the end of a ten-second batch until the dashboard shows it.

| Packets | Shown within 20 s | Median | 95th percentile | Maximum shown |
| --- | --- | --- | --- | --- |
| 177 | 176 (99.4%; target 95%) | 1.2 s | 5.4 s | 5.9 s |

One packet reached the API 6.3 s late, behind a newer one, and did not become the
latest reading. It is counted as a failure. The dashboard now reloads
history every 20 s, so such packets appear on the chart; the run was not repeated.
