# Other people's work in this repo

Everything here is ours and free for personal use (see `LICENSE` and `COMMERCIAL_LICENSE.md`) **except** the items below, which keep their own terms.

## The star table

`firmware/components/orbcore/orb_sky_data.c` is adapted from two sources and is itself licensed **CC BY-SA 4.0**
(https://creativecommons.org/licenses/by-sa/4.0/). If you change and share that file, share it under the same license and keep these credits:

- Star positions, brightness, color and distance: **HYG Database v4.1**, astronexus, https://codeberg.org/astronexus/hyg, CC BY-SA 4.0
- Constellation figures: **Stellarium**, sky culture `modern_iau`, https://github.com/Stellarium/stellarium, CC BY-SA 4.0

What we changed: kept stars to magnitude 7.5 plus every star in a figure, moved positions to the year 2027, packed them into a C table.

## Fonts (drawn into C tables)

| Where | Font | License |
|---|---|---|
| `nx_fonts.c` | Google Sans Flex | SIL Open Font License 1.1: `licenses/google-sans-flex/` |
| `nx_fonts.c`, `nx_float.c` (icons) | Font Awesome Free, solid style | `licenses/FontAwesome-LICENSE.txt` (fonts: SIL OFL 1.1, icons: CC BY 4.0) |
| `orb_assets.c`, `nx_float.c` | DejaVu Sans | Bitstream Vera / DejaVu license, https://dejavu-fonts.github.io/License.html |

"Google Sans Flex" is a trademark of Google LLC. This project is not connected with Google.

## Maps

- `orb_globe_data.c`: Natural Earth 1:50m land, public domain, https://www.naturalearthdata.com
- `sphere_earth.c`: Natural Earth II land and sea colors, public domain, recolored; city lights from Wikidata city records, CC0. The clouds are computed noise.

## Code

- `firmware-bridge/main/bridge_main.c` and `bt_app_core.*` start from Espressif's `a2dp_source` example in ESP-IDF (public domain / CC0; the notice is in the files).
- The build downloads two Espressif components, not copied here: `esp_codec_dev` 1.6.2 and `esp_websocket_client` 1.8.0. ESP-IDF itself is Apache 2.0.

## Ideas, with thanks (no code copied)

- Redrawing only the screen tiles that changed: github.com/TimeLincoln/desk-knob
- The look of two extra faces, `sky` and `globe`: @DuaneKing

## Hardware

The Waveshare display board's 3D model belongs to Waveshare and is not included (see `cad/vendor/README.md`). Waveshare, Adafruit, Espressif,
Home Assistant and other names belong to their owners. This project is not connected with any of them.
