// Spark Orb V1 settings.
//   1. Copy this file to config.h (same folder). config.h is in .gitignore, so your password never ends up in git.
//   2. Fill in the first block. That is all a stand-alone orb needs.
#pragma once

// ---------------- 1. everyone ----------------
#define ORB_WIFI_SSID       "YOUR_NETWORK_NAME"        // 2.4 GHz network (the ESP32-S3 has no 5 GHz)
#define ORB_WIFI_PASSWORD   "YOUR_NETWORK_PASSWORD"    // WPA2 or WPA3
#define ORB_TIMEZONE        "UTC0"                     // POSIX time zone, e.g. US East "EST5EDT,M3.2.0,M11.1.0"
#define ORB_LATITUDE        51.4779                    // where the orb stands, degrees north; one decimal is plenty
#define ORB_LONGITUDE       0.0                        // degrees east (the Americas are negative). Used only on the orb, for the sky
#define ORB_TIME_SERVER     "pool.ntp.org"             // the only internet address a stand-alone orb contacts. Your router's address often works too
#define ORB_START_OVERLAY   OV_TIME                    // text over the faces: OV_NONE = visual only, OV_TIME = time, OV_DASH = dashboard
#define ORB_ROT180          1                          // 1 = the board sits as in the build guide (USB-C at the back). 0 = the other way up

// ---------------- 2. optional: a hub on your own computer (server/orb_hub.py) ----------------
// Adds weather, lights, cameras, printer, music lines and alerts, remote face changes, and the live Visual | Time | Dashboard switch.
// Home Assistant and REST are set up in the hub's own config, so no home password or token is ever stored on the orb.
#define ORB_HUB_HOST        ""                         // LAN address or name of that computer. "" = no hub, stand-alone
#define ORB_HUB_HOST_ALT    ""                         // a second address to try when the first is gone for 3 minutes. "" = none
#define ORB_HUB_PORT        9341
#define ORB_ID              "orb1"                     // same name as in the hub's config
#define ORB_KEY             ""                         // 64 hex digits, same as in the hub's config: python3 server/orb_hub.py --new-key
#define ORB_ROOM            "office"

// ---------------- 3. optional: your own voice server ----------------
// Not included in this repo: speech-to-text, the assistant and text-to-speech run on your computer. The formats are in
// components/orbcore/orb_proto.h. While ORB_VOICE_PORT is 0 the microphone chip is never switched on.
#define ORB_VOICE_PORT      0
#define ORB_VOICE_KEY       ""
#define ORB_SPEAKER_NAME    ""                         // Bluetooth name of the speaker, for the QT Py bridge board
#define ORB_PRIVACY_KEY     ""                         // hex; lets a signed "privacy on" packet (UDP 8559) switch mics and screen off. "" = ignore
