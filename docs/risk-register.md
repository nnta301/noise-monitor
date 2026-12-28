# Risk register

Updated on 2026-12-27 for the final presentation. Likelihood and impact are team estimates (low, medium,
high), not measurements.

| # | Risk | Likelihood | Impact | Prevention | Fallback |
| --- | --- | --- | --- | --- | --- |
| R1 | The online demo from home fails: home Internet, the device, or screen sharing | Medium | High | Leave the device in place, open the dashboard and rehearse screen sharing before the session | Recorded video of the real device, plus screenshots; phone hotspot for the laptop's Internet connection |
| R2 | The only assembled prototype fails (board, wiring, or microphone) | Medium | High | Keep the wiring table current, handle the breadboard carefully, back up the database | Replace the microphone with the one spare. There is **no spare ESP32**: buy one, or show recorded real data |
| R3 | An outage loses data. The device is designed to keep about 26 h of packets | Medium | High | Backlog in RAM and flash (101 packets recovered after the server was off for 17 minutes, and no packet lost when the router was off for 1.5 minutes; power loss and outages of several hours still to be tested); sequence numbers make gaps visible | Show gaps as missing, never as quiet |
| R4 | Relative, uncalibrated units are read as dB, or the alert threshold is wrong for another room or gain setting | High | Medium | Label the units everywhere, keep the gain fixed, let the device set the threshold from the measured background | Power the device off and on after a change of place or gain; a noise longer than about 54 minutes is still learned as background |
| R5 | The three-night trial is interrupted (power, Wi-Fi, server, or handling the device) | High | High | Freeze the code before the trial, leave the device in place, and keep the server on mains power with sleep disabled | Report the actual running time of each night and every interruption |
| R6 | Network delivery stalls return with an unknown root cause | Medium | Medium | Resending, resend counts in device logs, comparison with stored sequences | Move the device closer to the router or use another access point |
| R7 | The microphone misses relevant sounds, or the background is too high at the placement | Medium | High | Measure the background and repeat the quiet / sound / quiet test after every change of placement, power supply, or gain | Change the placement or gain and repeat the test |
| R8 | The laptop server sleeps, loses power, or restarts during a long run | Medium | High | Mains power, disabled sleep, a database file that survives restarts | The device backlog covered a 17-minute stop; record gaps in the trial log |
| R9 | HTTP traffic exposes keys if the service leaves the test network | Low | High | HTTPS proxy with a private CA, tested with the device on 2026-12-27, including rejection of an untrusted certificate | Stop external access and replace the keys |

R3, R5, and R7 stay open until the remaining checks are done. The trial
covers three separate nights, as agreed with the lecturer. The enclosure was dropped.
