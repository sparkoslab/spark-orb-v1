# What the hub can send to the orb

`POST /push` with the header `Authorization: Bearer <push_key>` and one JSON object. Add `"rooms": ["office"]` to reach only some orbs (room names or orb ids).

```
curl -X POST http://HUB:9341/overlay/dashboard -H "Authorization: Bearer $PUSH_KEY"      # visual | time | dashboard
curl -X POST http://HUB:9341/face/blackhole    -H "Authorization: Bearer $PUSH_KEY"
curl -X POST http://HUB:9341/push -H "Authorization: Bearer $PUSH_KEY" -d '{"t":"alert","kind":"delivery","text":"Pizza, 4 min","dur":60}'
```

| `t` | keys |
|---|---|
| `alert` | `kind`: porch, delivery, printer, eta, info, fire, intruder, none. `text`, `dur` seconds |
| `alarm` | `at` epoch seconds (0 = off), `ramp` seconds of sunrise before it |
| `night` | `on` true/false, `level` 0 to 1 |
| `sleep` | `on` true/false: dim to a faint clock |
| `privacy` | `on` true/false: true = screen dark, microphones off |
| `cfg` | everything below |

## `cfg` keys

| key | value |
|---|---|
| `overlay` | 0 visual only, 1 time, 2 dashboard. Kept through a restart |
| `face` | `sphere` (the showreel), blackhole, plasma, sun, moon, zodiac, eye, nebula, earth, world, controls, hub, agents, music, house, timers, album, movie, sky, globe. Kept through a restart |
| `os` | an object with the house data below |

## `os`: house data

Every key is optional. A section older than 10 minutes is greyed. `null` = not known. One whole line must stay under 4096 bytes.

| key | value |
|---|---|
| `wx` | [temp, high, low, "Partly sunny", icon 0 to 11 (order of `OS_WX_*` in orb_os.h)] |
| `ho` | [lights on, ACs on, cameras up, doors open, cameras in all, "Porch 9:41"] |
| `np` | [song, artist, movie or show]: what is playing, "" = nothing. Hidden after 150 s without an update |
| `pr` | [state 0 none 1 idle 2 printing 3 paused 4 error 5 done, percent, layer, layers, "9:36 AM", fault text]: a 3D printer |
| `al` | next alarm, epoch seconds (0 = none) |
| `tm` | [[label, end epoch seconds, length in seconds], ... 2] |
| `mu` | [on, playing, title, artist, position s, length s, volume or null, room 0 to 3]: the music page |
| `art` | ["cover_name.jpg", color, "2023"]: a 240 x 240 baseline JPEG under 32 KB in the hub's `art/` folder |
| `mv` | [on, playing, title, year, position s, length s, "poster_name.jpg", color] |
| `ag` | [["name", state], ... 4]: AI agents. 0 off, 1 idle, 2 working, 3 needs you |
| `use` | [week %, 5-hour % or null, "Wed 8AM", jobs, alerts] |
| `sp` | [[model, up 0/1, GPU %, memory %, temp F], ... 2]: your AI computers |
| `rv` | [dollars this month, % of the month gone] |

## Line format

`<64 hex digits: HMAC-SHA256(orb key, json)> <json>`. The JSON always has a rising `seq` and `ts` (epoch seconds). The orb drops lines with a bad signature, an old `seq`, or a `ts` more than 5 s older than the newest one it has seen. The first valid line after power-on sets its clock.
