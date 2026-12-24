# Risk register

Updated for checkpoint 2. Likelihood and impact are team estimates (low, medium,
high), not measurements.

| # | Risk | Likelihood | Impact | Prevention | Fallback |
| --- | --- | --- | --- | --- | --- |
| R1 | The live demo fails at another venue: the ESP32 is configured for the home Wi-Fi network and a fixed laptop address | High | High | Prepare a phone hotspot or travel router, reflash, and rehearse before the presentation | Recorded video of the real device, plus screenshots |
| R2 | The only assembled prototype fails (board, wiring, or microphone) | Medium | High | Keep the wiring table current, handle the breadboard carefully, back up the database | Replace the microphone with the one spare. There is **no spare ESP32**: buy one, or show recorded real data |
| R3 | An outage loses data. With the firmware now on the device this happens after about 60 s; the new version keeps about 26 h | Medium | High | Backlog in RAM and flash (written and tested on a computer, not yet on hardware); sequence numbers make gaps visible | Show gaps as missing, never as quiet |
| R4 | Relative, uncalibrated units are read as dB, or the alert threshold is wrong for another room or gain setting | High | Medium | Label the units everywhere, keep the gain fixed, make the threshold adjustable | Measure the background level at the placement and set the threshold again |
| R5 | There is not enough time for the 7-day trial after the remaining features | High | High | Work on firmware and backend in parallel, and start the 7-day trial as soon as the code is frozen | Report the actual running time and results honestly |
| R6 | Network delivery stalls return with an unknown root cause | Medium | Medium | Resending, resend counts in device logs, comparison with stored sequences | Move the device closer to the router or use another access point |
| R7 | The microphone does not detect relevant sounds at the intended distance or inside the enclosure | Medium | High | Repeat the quiet / sound / quiet test at the placement before and after fitting the enclosure | Change the placement, gain, or microphone opening and repeat the test |
| R8 | The laptop server sleeps, loses power, or restarts during a long run | Medium | High | Mains power, disabled sleep, a database file that survives restarts | The device backlog covers interruptions once the new firmware is verified; record gaps in the trial log |
| R9 | HTTP traffic exposes keys if the service leaves the test network | Low | High | HTTPS proxy with a private CA is ready and tested on a computer; the device side still has to be verified | Stop external access and replace the keys |

R3, R5, and R9 stay open until the hardware checks are done. No checkpoint 1
requirement has been removed.
