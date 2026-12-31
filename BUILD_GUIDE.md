# Build guide, Spark Orb v1.1

![How it goes together](cad/assembly_diagram.png)

No soldering and no glue. Six small screws, three pins, one plug-in cable.

**Honest note:** steps 1 to 12 follow the v1.0 build that was really done. Steps 13 to 20 (stand, bridge bay, lock screw) are new in
v1.1 and are written from the CAD. Nobody has done them with printed parts yet.

Directions: "back" is the side of the base with the USB-C hole.

## Print

1. Print the base, all three bezel rings, the stand and the lid (settings in the README).
2. Check the base before you go on: hold the screen board over it, USB-C toward the back hole. You should see a round post under each
   of the board's three brass standoffs: two beside the board's black 8-pin socket, one on the opposite side.

## Flash first

3. Flash the screen board and the bridge board over USB while they are still bare. The commands are in the
   README under "Flash it". Check that the screen lights up before you close anything.

## Wires

4. Break 3 pins off the long-pin header, still joined by their plastic.
5. Bend the three long legs flat, 90 degrees, all the same way. Hold the plastic with pliers and bend right at the plastic.
6. On the back of the screen board is a black 8-pin socket labeled `IO18 IO17 IO16 RXD TXD 3V3 GND VBUS`. Push the three short ends
   into **TXD, 3V3 and GND**. The flat legs point toward the middle of the board.
7. Take the plug-in cable. Push three of its single sockets onto the bent pins: **red on 3V3, black on GND, blue on TXD.** Fold the
   yellow one back; it is not used.

## Screen board into the base

8. Feed the cable's small white plug down through the slot in the base floor and pull the slack through.
9. Lower the screen board in, screen up, USB-C toward the back hole. Its three standoffs land on the three posts. Look through the
   back hole: the USB-C socket should sit in the middle of it. The bent pins and their sockets lie flat in the shallow pocket under
   the 8-pin socket. If the board rocks, a socket is standing up: lift and lay it flat.
10. Hold the board in, turn the base over, and drive **3 screws** up through the three countersunk holes into the brass standoffs.
    Start each one two turns by hand. Snug, not tight.
11. Press 3 rubber feet into the three round pockets on the flat bottom.

## Glass

12. Pick the bezel ring that needs a firm push onto the dome and then has no play (try 60.0 first; loose means use 59.4; will not go
    on means use 60.6). Lower ring and dome onto the base, turn until the ring's three lugs drop into the slots, then twist clockwise
    a short way (about 22 degrees) to the click. Lift the orb by the glass: it should come up as one piece.

## Stand

13. Press 12 rubber feet into the pockets on the stand's three resting faces.
14. Hold the orb over the cup with its USB-C hole toward the stand's cable tunnel. Feed the white plug down the hole in the cup floor.
15. Push the orb straight down into the cup until it sits on its feet. Six small ribs grip it, so it takes a firm push.
16. Turn stand and orb over together. Drive the **lock screw** up the deep center hole until it stops, then a quarter turn more. It
    threads 0.2 in (5 mm) into the orb base. Do not force it: the orb is resting on rubber feet and they should only squash a little.

## Bluetooth bridge

17. The white plug is now hanging out of the bay under the stand. Click it into the bridge board's small 4-pin socket.
18. Stand the bridge board on its long edge in the narrow slot, connector end toward the middle of the stand. Tuck the spare cable
    into the square bay next to it.
19. Set the lid in (big face out) and drive the **2 lid screws**. The lid sits just below the surface, so the stand rests on its feet.

## Power

20. Push the USB-C plug through the tunnel in the side of the stand into the orb. Plug in the charger.

## Taking it apart

Unplug. Lid off, bridge board out, unplug the white plug. Lock screw out. Pull the orb straight up and feed the cable out after it.

## If something does not fit

- A base screw will not start: the board is turned. USB-C must face the back hole.
- The orb will not push into the cup: your printer runs tight. Rebuild the stand with a smaller rib (`STAND_PARAMS='{"rib_int":0.1}'`).
- The orb drops in with no push at all: your printer runs loose. That is fine. The lock screw is what holds it.
- The white plug will not pass the base slot: turn it so its wide side lines up with the long side of the slot.
