# Parts list (one orb with its stand)

## Bought parts

| Qty | Part | Maker part number | What it is for |
|---|---|---|---|
| 1 | Waveshare ESP32-S3-Touch-AMOLED-1.75: 1.75 in (44.5 mm) round screen, board 49 mm (1.93 in) across | Waveshare SKU "ESP32-S3-Touch-AMOLED-1.75" (search that exact name at waveshare.com) | Screen, main processor, two microphones, motion sensor |
| 1 | 60 mm K9 glass half-ball dome, 60 x 28 mm (2.36 x 1.10 in), about 4.5 oz (129 g) | LONGWIN LS060HB-KJ, or any 60 mm K9 half-ball "dome magnifier" | The glass |
| 1 | Adafruit QT Py ESP32 Pico, 22.0 x 17.9 x 5.9 mm (0.87 x 0.70 x 0.23 in) | Adafruit product 5395 (adafruit.com/product/5395) | Bluetooth bridge to your speaker |
| 1 | JST SH 4-pin (STEMMA QT / Qwiic) cable to female jumper sockets, 150 to 200 mm (6 to 8 in) | Adafruit product 4397 (150 mm), or equal | Joins the screen board to the bridge board, plugs in, no solder |
| 3 pins | 2.54 mm (0.1 in) pin header with long pins, 19 mm (0.75 in) overall | any "long pin" single-row header strip | Go into the screen board's socket; bent flat |
| 1 | USB-A to USB-C cable. Plug body no bigger than 12.35 x 6.5 mm (0.49 x 0.26 in) | any cable that meets the USB-C plug size limit; the build used Anker A8173 | Power |
| 1 | 5 V 2 A USB charger | any | Power |
| 15 | Round rubber bumper feet, 1/4 in (6.4 mm) across, about 2 mm thick, self-stick | any | 3 under the orb, 12 on the stand |

## Screws

| Qty | Size | US size | Where |
|---|---|---|---|
| 3 | M2 x 12 mm flat head (countersunk) machine screw | must be metric M2: the board's brass standoffs are M2 thread. 12 mm = 0.47 in long | Base, up into the screen board's standoffs |
| 1 | M2 x 12 mm flat head (countersunk) | a #2 x 1/2 in flat head sheet-metal screw also works here: it threads into plastic | Lock screw: stand into orb base |
| 2 | M2 x 12 mm flat head (countersunk) | a #2 x 1/2 in flat head sheet-metal screw also works here | Stand lid |

Six M2 x 12 screws in all. Holes in the plastic: 2.3 mm (0.091 in) clearance, 1.7 mm (0.067 in) pilot where a screw cuts its own thread.

## Printed parts

| Qty | File | Material |
|---|---|---|
| 1 | `cad/stl/orb_base_v1_1.stl` | PLA |
| 1 of 3 | `cad/stl/orb_bezel_D594_v1_1.stl`, `..._D600_...`, `..._D606_...` (for domes of 59.4 / 60.0 / 60.6 mm, 2.34 / 2.36 / 2.39 in) | PLA |
| 1 | `cad/stl/orb_stand_v1_1.stl` | PLA, 100% infill |
| 1 | `cad/stl/orb_stand_lid_v1_1.stl` | PLA |

## Optional

- Clear filler between the screen and the glass (a 0.5 mm (0.02 in) clear silicone sheet, or liquid optical clear adhesive). It makes the picture
  fill the dome from low angles. On the real build the silicone sheet trapped bubbles on both faces, and liquid adhesive is permanent.
  The orb works with nothing there. Try any filler on a spare dome first.

## Tools

#0 Phillips screwdriver with a thin shaft at least 1.5 in (40 mm) long (the lock screw sits at the bottom of a 1.3 in deep hole),
small pliers, calipers if you have them.

The Bluetooth bridge board, its cable and the 3 pins are only needed if you want sound. Faces, clock and home data work without them.
