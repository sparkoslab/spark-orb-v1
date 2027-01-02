# Spark Orb V1

[![License: free for personal use](https://img.shields.io/badge/license-PolyForm_Noncommercial_1.0.0-blue)](LICENSE) [![Commercial use: paid license](https://img.shields.io/badge/commercial_use-paid_license-orange)](COMMERCIAL_LICENSE.md)

**Local Private Glass Orb — Replace Siri & Alexa on Your Own Network**

A 60 mm (2.36 in) glass dome over a round 1.75 in AMOLED touch screen, in a printed stand. It shows space, the sky, the time and your
home. No account and no monthly fee. On its own it contacts one internet address, a time server, and you can change that. This repo has the printable parts, the parts list, the build guide, the firmware and a small
example server.

| Real orb, v1.0 build | | |
|---|---|---|
| ![Moon](images/real_orb_moon.jpg) | ![Night sky](images/real_orb_night_sky.jpg) | ![Living sun](images/real_orb_living_sun.jpg) |

Clips of the same orb are in `media/` (`*_4k.mp4` = full size).

## Read this first: what is proven and what is not

| | State |
|---|---|
| v1.0 hardware | Built, in daily use. The photos and clips are that build |
| v1.1 hardware (the files here) | Fixes three real assembly problems of v1.0. Checked by scripts against the board maker's 3D model. **Not printed yet** |
| Firmware | The firmware of our own orbs with every private setting moved to one file. This public version **compiles with 0 errors and 0 warnings, but has not been run on an orb yet**. The stand-alone mode is new |
| Example server | Tested on a computer against the orb's own message code. Not tested with a real orb |
| Bluetooth sound | Not tested in the v1.1 layout |
| **Voice assistant** | **Not included.** The orb side is here (microphones, wake, playback). Speech-to-text, the assistant and text-to-speech run on your own computer, and you bring those. Until you do, the microphones stay off |

If you build one before we do, open an issue and tell us how it went.

## Ten faces, three overlays

![The ten faces](images/faces.png)

The first eight fill the whole screen, edge to edge. World Globe and Home Hub keep a thin black rim. Left alone, the orb plays the eight as a
show, 12 seconds each.

![Visual, Time, Dashboard](images/overlays.png)

**Visual | Time | Dashboard** is the text over the picture: none, the clock, or the clock with your home. Set the one it starts with in `config.h`
(`ORB_START_OVERLAY`). Switch it live through the server: `POST /overlay/visual`, `/overlay/time` or `/overlay/dashboard`. Weather, lights,
cameras, printer and alarm lines need the server. Without it, Time and Dashboard show the time and date.

| Taps on the glass | |
|---|---|
| 1 (2 and 4 do the same) | dim, on every face. Dimmed: any tap wakes it |
| 3 | night light |

Taps never change the face. Pick one from the server: `POST /face/<name>`.

## Parts

Full list with part numbers: [BOM.md](BOM.md).

| Qty | Part | Size |
|---|---|---|
| 1 | Waveshare ESP32-S3-Touch-AMOLED-1.75 | 1.75 in (44.5 mm) screen, board 1.93 in (49 mm) across |
| 1 | K9 glass half-ball dome | 2.36 x 1.10 in (60 x 28 mm) |
| 6 | M2 x 12 mm flat head screws | 0.08 x 0.47 in (2 x 12 mm) |
| 15 | round rubber feet | 1/4 in (6.4 mm) |
| 1 | USB-C cable, plug body no bigger than | 0.49 x 0.26 in (12.35 x 6.5 mm) |
| 1 | 5 V 2 A USB charger | |
| *sound:* 1 | Adafruit QT Py ESP32 Pico (5395) | 0.87 x 0.70 x 0.23 in (22.0 x 17.9 x 5.9 mm) |
| *sound:* 1 | STEMMA QT cable to female sockets (Adafruit 4397) | 6 in (150 mm) |
| *sound:* 3 | long header pins | 0.1 in (2.54 mm) apart, 0.75 in (19 mm) long |

The three *sound* parts are the bridge to a Bluetooth speaker. Leave them out and everything on the screen still works.

## Wiring

One USB-C cable is all the orb needs. The Bluetooth bridge adds three wires, no solder:

| Screen board, 8-pin socket | Cable | QT Py ESP32 Pico, STEMMA QT plug | Carries |
|---|---|---|---|
| `TXD` (GPIO43) | blue | SDA (GPIO22) | sound and commands, 2 Mbit/s, one way |
| `3V3` | red | 3V | power |
| `GND` | black | GND | ground |
| not connected | yellow | SCL | unused, fold it back |

Never use the socket's `VBUS` pin for the bridge: that is 5 V.

<details><summary>Pins inside the screen board (already wired, for people changing the firmware)</summary>

| What | Pins |
|---|---|
| Screen, CO5300 over QSPI | D0 4, D1 5, D2 6, D3 7, CLK 38, CS 12, TE 13, RST 39 |
| I2C (touch, motion, power, mic chip) | SCL 14, SDA 15; touch reset 40 |
| Microphones, ES7210 over I2S | MCLK 42, BCLK 9, WS 45, DIN 10 |
| Motion sensor interrupt | 21 |
| Speaker amplifier enable (held off) | 46 |

All in `firmware/main/orb_fw.h`.
</details>

## Print it

PLA, no supports, any bed 7 in (180 mm) or larger. Files in `cad/stl/` and `cad/3mf/`, already the right way up.

| Part | File | Layer | How |
|---|---|---|---|
| Orb base | `orb_base_v1_1` | 0.08 mm (0.003 in) | flat bottom down |
| Bezel ring | `orb_bezel_D594 / D600 / D606_v1_1` | 0.08 mm (0.003 in) | print all three, use the one that grips your dome |
| Stand | `orb_stand_v1_1` | 0.20 mm (0.008 in) | flat bottom down, 4 walls, 100% infill: about 15.3 oz (434 g), the weight keeps it from tipping |
| Stand lid | `orb_stand_lid_v1_1` | 0.20 mm (0.008 in) | big face down |

Then follow [BUILD_GUIDE.md](BUILD_GUIDE.md).

![How it goes together](cad/assembly_diagram.png)

## Flash it

You need **ESP-IDF 5.4.2** ([install guide](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32s3/get-started/)). This is an ESP-IDF
project; there is no PlatformIO or Arduino version. Flash before you close the orb.

```
cd firmware
cp include/config.example.h include/config.h      # fill in the first block: Wi-Fi, time zone, place
idf.py build                                      # the first build also downloads two Espressif components
idf.py -p PORT flash monitor                      # PORT: /dev/ttyACM0, /dev/cu.usbmodem..., COM5
```

If the board does not show up: hold BOOT while you plug in the USB cable, then flash again.

The Bluetooth bridge, only if you want sound: `cd firmware-bridge && idf.py build && idf.py -p PORT flash`

Size of the stand-alone build: 3.64 MB of the 4 MB app slot (13% free), 147 KB of 342 KB internal RAM (43%).

Your Wi-Fi password and keys end up inside the built `.bin`. Do not share a `.bin` you built.

## Connect your home (optional)

`server/orb_hub.py` runs on any computer on your network. Set `ORB_HUB_HOST` and `ORB_KEY` in `config.h` to use it.

```
cd server
pip install aiohttp
python3 orb_hub.py --new-key                      # one key for the orb, one for push_key
cp hub.example.json hub.json                      # fill it in
python3 orb_hub.py

curl -X POST http://HUB:9341/face/blackhole -H "Authorization: Bearer $PUSH_KEY"
```

- **REST:** any program on your network can push faces, alerts and lines. All messages: [server/PAYLOAD.md](server/PAYLOAD.md).
- **Home Assistant:** put its address and a token in `hub.json`. Weather, lights, AC, cameras, doors and music then show up. Read-only.
- **MQTT:** not built in. Post to the REST address from your MQTT tool.

### Privacy

- Stand-alone, the orb contacts one address: the time server. Point `ORB_TIME_SERVER` at your own router if it offers time, and nothing leaves your home.
- Messages between orb and server are signed, not encrypted. Keep both on a network you trust.
- The Home Assistant token stays in the server's `hub.json`, never on the orb. `.gitignore` keeps `config.h` and `hub.json` out of git.

## What v1.1 fixes

| # | Problem on the real v1.0 build | Cause | v1.1 | Checked number |
|---|---|---|---|---|
| 1 | Only 1 of the 3 screws for the screen board would go in | X and Y of the board's standoffs were swapped: one hole 1.34 mm off, two 16.18 mm. The old check only looked for collisions | Posts moved under the real standoffs | 3 of 3 holes, 0.00 mm off the board maker's 3D model |
| 2 | Choppy Bluetooth sound | The bridge board lay 2.9 mm under the screen board, whose metal hid 66% of the room from its antenna | Bridge board moved into the stand, on edge at the outer wall | 38 mm below the screen board, 10% hidden |
| 3 | The orb slid out when the stand lay on its side | Held by gravity and small ribs | One M2 screw up through the stand, six pointed ribs | Screw and hole on one axis (0.00 mm), 5 mm of thread |

![The fixes in v1.1](images/ORB_V1_1_FIXED_CAD_PROOF.png)

### Check it yourself

```
pip install cadquery trimesh manifold3d shapely scipy matplotlib pillow
# put Waveshare's ESP32-S3-Touch-AMOLED-1_75.stp into cad/vendor/ (see cad/vendor/README.md)
python cad/src/glass_orb_v1_1.py
python cad/src/orb_stand_v1_1.py
python cad/verify/verify_orb_base.py cad/src/out_v1_1/orb_base_v1_1.step cad/vendor/ESP32-S3-Touch-AMOLED-1_75.stp --zoff 22.65
python cad/verify/verify_orb_assembly.py cad/src/out_v1_1 cad/vendor/ESP32-S3-Touch-AMOLED-1_75.stp
```

`cad/verify/result_base_v1_0_as_printed.json` is the same check on the old base. It fails, as it should.

## What is where

| Folder | |
|---|---|
| `cad/` | `stl/`, `3mf/`, `step/`, the CadQuery scripts (`src/`) and the fit checks (`verify/`) |
| `firmware/` | the orb: ESP32-S3, ESP-IDF 5.4.2, version `orb-2026.12.30-9-oss1` |
| `firmware-bridge/` | the Bluetooth bridge: QT Py ESP32 Pico |
| `server/` | the example server and the message list |
| `images/`, `media/` | pictures and clips |

## Coming next

![Spark Watch V2 design proof](images/watch_v2_teaser.png)

Spark Watch V2: a round 1.43 inch watch that snaps onto a magnetic orb dock. Design only. Not built.

## License

**Free for personal use**: your home, your home lab, learning and hobby projects, under the [PolyForm Noncommercial License 1.0.0](LICENSE). **If you use the code and the models to make money, you need a paid license**: [what counts, and how to get one](COMMERCIAL_LICENSE.md).

Everything up to commit [`74a3db7`](https://github.com/sparkoslab/spark-orb-v1/tree/74a3db7) came out under MIT, and those copies stay MIT.

Other people's work keeps its own license, most notably the star table (CC BY-SA 4.0): see [THIRD_PARTY.md](THIRD_PARTY.md).
