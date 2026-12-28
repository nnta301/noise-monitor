# Handover

For the person who takes over the system. No programming knowledge is needed for
[daily use](#daily-use). Current state: 2026-12-27.

## Contents of the handover

| Part | Where |
| --- | --- |
| Rebuilding the system | [Deployment](../deploy/README.md) for the server, [firmware](../firmware/README.md) for the device |
| Architecture and wiring | [Architecture](architecture.md), [wiring tables](hardware.md#wiring), and [alert LED](hardware.md#alert-led-wired-2026-12-25) |
| Assets | [Below](#assets) |
| User guide | [Daily use](#daily-use) |
| Troubleshooting | [First checks](#when-something-looks-wrong) and the [full table](operations.md#troubleshooting) |
| Security | [Checklist](operations.md#security-checklist) and [passwords and keys](#passwords-and-keys) |

## Assets

| Item | Quantity | Identity and state | Location |
| --- | --- | --- | --- |
| ESP32 DevKit, 30 pins, USB-C | 1, no spare | Chip `ESP32-D0WD-V3`; device ID `20:9B:A9:xx:xx:xx` (full value only in the local configuration) | A team member's home, in the room used since the afternoon of 2026-12-27 |
| GY-MAX4466 microphone | 1 in use, 1 spare | Gain last changed on 2026-12-27 at about 11:25; do not turn the screw | On jumper wires next to the board |
| Alert LED and 330 Ω resistor | 1 | Wired on 2026-12-25 | Breadboard rows 18–23 |
| Breadboard, 830 holes, and jumper wires | 1 set | In an open box, without the lid | With the board |
| 5 V 2 A USB charger and USB-C cable | 1 set | Supplies the device | Wall socket |
| Laptop used as the server | 1 | Team member's own laptop: API, SQLite database, and dashboard | Same Wi-Fi network as the device |

**Software on the device:** the firmware of this revision, environment
`esp32dev_example`, flashed on 2026-12-27 at 16:00 with HTTPS and `NOISE_ALERT_AUTO` set to `true`. The device
sets its own threshold; 70 is used for the first two minutes after power-up.

## Passwords and keys

They are not in this repository. Hand them over in person or with a password manager.

| Secret | Kept in | Used for |
| --- | --- | --- |
| Wi-Fi name and password | `firmware/include/config.local.h` | Connecting the device |
| Device key | The same file and the server configuration | Sending measurements |
| Read key | Server configuration | Reading measurements |
| Dashboard password | `.env` on the server | Logging in through HTTPS |
| Private certificate authority | `deploy/secrets/` on the server | HTTPS |

Replace them when the system changes owner. The device must be flashed again after
its Wi-Fi settings or key change.

## Daily use

### What the system tells you

It shows **how loud the room is and for how long**. The numbers are relative: 60 is
louder than 30 in the same place, but they are not decibels. It never records
sound and cannot tell what made a noise.

### Every evening

1. Leave the device where it is. Moving it, or using another power supply, changes the numbers.
2. Check that the charger is plugged in. When the device starts, the red light flashes briefly.
3. Keep the laptop plugged into the wall, with sleep turned off.
4. Open the dashboard and check that it says **LIVE**.

### Reading the dashboard

| You see | It means |
| --- | --- |
| **LIVE** | New measurements are arriving |
| **STALE / OFFLINE** | Nothing new for more than 30 seconds; this does *not* mean the room is quiet |
| Orange banner **Sustained noise detected** | At least 24 of the last 30 seconds were above the threshold |
| Blue line | Usual level in each second; use this one to compare |
| Red line | Short peaks; single high peaks are normal |
| **Backend API disconnected** | The server cannot be reached; the values shown are examples, not measurements |

The red light on the device follows the same 30-second rule and works without
Wi-Fi. It goes out when fewer than 12 of the last 30 seconds are loud, usually about
20 seconds after the noise stops. The dashboard can therefore show two events while the
light stayed on once.

### Every morning

1. Scroll to **Nightly Report** and choose the date on which the night started.
2. Set the hours you slept.
3. Look at **Time measured** first. Below 90%, part of the night is missing, so do not compare it with other nights.
4. Then read **Sustained-noise events**: when each one started and how long it lasted.

### Changing the threshold

Normally there is nothing to do. The device follows the background of the room, and the dashboard
uses the same value while **Match device** is ticked. Keep the room quiet for two minutes after
plugging the device in.

To see the report with another value, untick **Match device** and enter it in **Alert threshold**.
This does **not** change the red light. A constant noise longer than about 54 minutes is treated as
background, and the light goes out. In the first hour after plugging in, this happens sooner.

If the light stays on in a quiet room after the device was moved, unplug it and plug it in again.

### Do not

- turn the small screw on the back of the microphone;
- touch the wires while the device has power;
- connect the microphone to the pin marked `VIN` (5 V).

## When something looks wrong

Try these in order, waiting one minute after each step:

1. Is the charger plugged in and the cable firm?
2. Do other devices have Wi-Fi in the same place?
3. Is the laptop on, awake, and on the same Wi-Fi network?
4. Is the server program running? See the [troubleshooting table](operations.md#troubleshooting).
5. Only then unplug the device and plug it in again. Measurements that were still waiting
   to be sent (up to about 7 minutes) may be lost.

After a Wi-Fi or server problem, wait: the device is designed to keep about 26 hours of
measurements and send them later. This has been tested with the server off for 17 minutes
and with the router off for 1.5 minutes.

## Not verified yet

- Power loss while measurements are waiting to be sent, and outages of several hours
- The alert threshold against real night-time noise
- Continuous running for several days
- Rebuilding the system from these documents by someone outside the team
