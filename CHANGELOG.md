# Changelog

## Firmware `orb-2026.12.30-9-oss1` (2026-12-30)
- New: the orb heals itself when its hub connection keeps dropping. Six lost connections inside 90 seconds and it restarts. A stalled download could
  leave the radio passing small messages and losing big ones; the old 3-minute watchdog missed that, because the orb kept getting its small "hello".
  A single reconnect never restarts it, a hub that is switched off doesn't count, and it never cuts off an update. After such a restart it waits 10 minutes before another.
  The rule is in `firmware/main/feed_drops.h`; its desktop check is `firmware/test/feed_drops_test.c`.
- Taps no longer change the face. A firm tap can ring twice in the glass and count as two. 1, 2 or 4 taps dim, 3 is the night light.
  The launcher can't be opened by tapping now; pick a face from the server with `POST /face/<name>`.
- The pause between two gestures is 2.2 seconds (was 1.5), so a bounce can't wake what the tap just dimmed.
- This public version compiles but has not been run on an orb yet.

## Firmware `orb-2026.12.30-7-oss1` (2026-12-30)
- One tap now dims the orb at once on every face. While the show was on, the first tap opened the home controls and it took a second tap to dim.
  No tap opens the home controls now; show them from the server with `POST /face/controls`. In the launcher, one tap still opens the selected page.
- This public version compiles but has not been run on an orb yet.

## v1.1 (2026-12-30) - design checked, not yet printed

**Base**
- Screw bosses moved to the board's real standoff positions: (14.70, 13.75), (14.70, -13.75), (-20.50, 0) mm with USB-C toward -Y.
  v1.0 had them at (13.75, 14.70), (-13.75, 14.70), (0, -20.50): X and Y swapped.
- Boss tops raised 0.03 mm to meet the standoffs exactly (the standoffs are 3.50 mm tall, not 3.53).
- Bluetooth bridge pocket, its retainer frame and its 2 screws removed from the base.
- New: cable slot through the floor (6.4 x 3.6 mm) for the bridge lead, and a 1.7 mm center pilot hole for the stand's lock screw.
- Feet moved to 10 / 130 / 250 degrees and the six vent slots moved, to clear the new bosses.
- Everything above the floor (screen height, dome seat, bezel ring, USB-C pocket, microphone ducts) is unchanged from the printed v1.0.

**Stand**
- Outside unchanged.
- New: M2x12 lock screw through the middle of the cup floor.
- Grip ribs: pointed, 0.20 mm into the orb's band (were flat, 0.12 mm).
- New: bridge bay underneath (slot for the board on edge, room for spare cable, duct up to the cup), closed by a flush lid with 2 screws.

**Firmware (first public release, `orb-2026.12.30-6-oss1`)**
- The firmware of our own orbs, cleaned for publishing: every address, name and key moved to `firmware/include/config.h`.
- New: stand-alone mode. With no hub set, the orb gets the time from the internet and runs its faces by itself.
- New: `server/orb_hub.py`, a small example hub (REST, optional Home Assistant).
- This public version compiles but has not been run on an orb yet.

**Checks**
- New `verify_orb_base.py`: reads hole axes out of the exported STEP and compares them with the standoff axes in the board maker's STEP.
  The v1.0 check looked only for collisions, and a hole in the wrong place collides with nothing.
- New `verify_orb_assembly.py`: 14 checks (board in base, orb in stand, lock screw, cable path, bridge placement, tipping, outside shape).

## v1.0 (2026-11) - built
- First build. Works, with the three problems listed in the README.
