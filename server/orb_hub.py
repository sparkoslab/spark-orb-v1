#!/usr/bin/env python3
"""Spark Orb hub: a small example server for one or more orbs on your own network.

  pip install aiohttp
  cp hub.example.json hub.json          then fill it in (hub.json is in .gitignore)
  python3 orb_hub.py --new-key          prints a key: use one per orb (also ORB_KEY in the firmware's config.h) and one for push_key
  python3 orb_hub.py [hub.json] [--verbose]

The orb opens one websocket (/orb?id=...). Every line in both directions is signed with that orb's key. The hub sends
  - what you POST to /push        any program on your network can put something on the orb (REST)
  - Home Assistant's states       weather, lights, AC, cameras, doors, music: optional, read-only, every 20 s
Message formats: PAYLOAD.md. The traffic is signed, not encrypted: keep it on a network you trust.
"""
import asyncio, hashlib, hmac, json, re, secrets, sys, time
from pathlib import Path

if "--new-key" in sys.argv: print(secrets.token_hex(32)); sys.exit()
from aiohttp import ClientSession, ClientTimeout, WSMsgType, web

VERBOSE = "--verbose" in sys.argv
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
CONF_FILE = Path(ARGS[0] if ARGS else Path(__file__).with_name("hub.json"))
FACES = {"sphere", "blackhole", "plasma", "sun", "moon", "zodiac", "eye", "nebula", "earth", "world", "controls",
         "hub", "agents", "music", "house", "timers", "album", "movie", "sky", "globe", "auto"}
OVERLAYS = {"visual": 0, "time": 1, "dashboard": 2}
PUSHABLE = {"cfg", "alert", "np", "glance", "alarm", "scene", "night", "face", "sleep", "voice", "privacy"}
WX = {"sunny": ("Sunny", 1), "clear-night": ("Clear", 2), "partlycloudy": ("Partly cloudy", 3), "cloudy": ("Cloudy", 5), "rainy": ("Rain", 6),
      "pouring": ("Heavy rain", 6), "lightning": ("Storm", 8), "lightning-rainy": ("Storm", 8), "snowy": ("Snow", 9), "snowy-rainy": ("Sleet", 9),
      "hail": ("Hail", 9), "fog": ("Fog", 10), "windy": ("Windy", 11), "windy-variant": ("Windy", 11)}      # icon numbers: OS_WX_* in orb_os.h


def log(*a): print(time.strftime("%H:%M:%S"), *a, flush=True)


def sign(key: bytes, obj: dict) -> str:
    js = json.dumps(obj, separators=(",", ":"), ensure_ascii=False)
    return hmac.new(key, js.encode(), hashlib.sha256).hexdigest() + " " + js


def verify(key: bytes, line: str):
    tag, _, js = line.partition(" ")
    good = hmac.new(key, js.encode(), hashlib.sha256).hexdigest()
    return json.loads(js) if hmac.compare_digest(tag.encode(), good.encode()) else None


class Orb:
    def __init__(self, oid, conf, ws):
        self.id, self.room, self.key, self.ws, self.seq, self.lock = oid, conf.get("room", ""), bytes.fromhex(conf["key"]), ws, 0, asyncio.Lock()

    async def send(self, obj):
        async with self.lock:                                   # the orb wants rising seq numbers
            self.seq += 1
            line = sign(self.key, {"seq": self.seq, "ts": round(time.time(), 3), **obj})
            if len(line.encode()) >= 4096: raise ValueError("line too long for the orb (4096 bytes)")
            await self.ws.send_str(line)


class Hub:
    def __init__(self, conf):
        self.conf, self.orbs, self.last = conf, {}, {}           # last: newest message of each lasting kind, for an orb that (re)connects

    async def to_orbs(self, obj):
        rooms = obj.pop("rooms", None); n = 0
        for o in list(self.orbs.values()):
            if rooms and o.room not in rooms and o.id not in rooms: continue
            try: await o.send(obj); n += 1
            except (ConnectionError, RuntimeError): pass
        return n

    # ---- the orb's websocket ----
    async def orb(self, req):
        oid = req.query.get("id", ""); conf = self.conf["orbs"].get(oid)
        if not conf: raise web.HTTPForbidden(text="unknown orb id")
        ws = web.WebSocketResponse(max_msg_size=8192); await ws.prepare(req)
        o = Orb(oid, conf, ws); self.orbs[oid] = o; log(oid, "connected")
        await o.send({"t": "hello", "tz": self.conf.get("timezone", "UTC0")})
        await o.send({"t": "privacy", "on": bool(self.conf.get("privacy", False))})
        await o.send({"t": "taps", "on": True, "thresh": self.conf.get("tap_threshold_g", 0.22)})
        for m in list(self.last.values()): await o.send(m)
        beat = asyncio.create_task(self.heartbeat(o))
        try:
            async for msg in ws:
                if msg.type != WSMsgType.TEXT: continue
                m = verify(o.key, msg.data)
                if m is None: log(oid, "bad signature: is ORB_KEY the same on both sides?"); continue
                if VERBOSE or m.get("t") not in ("perf", "status", "ota"): log(oid, json.dumps({k: v for k, v in m.items() if k not in ("seq", "ts", "id")}))
        finally:
            beat.cancel()
            if self.orbs.get(oid) is o: del self.orbs[oid]
            log(oid, "gone")
        return ws

    async def heartbeat(self, o):                                # 20 s without a line = the orb dims and mutes itself
        while True:
            await asyncio.sleep(1)
            try: await o.send({"t": "hb"})
            except (ConnectionError, RuntimeError): return

    # ---- REST ----
    def allowed(self, req):
        want = "Bearer " + self.conf["push_key"]
        if not hmac.compare_digest(req.headers.get("Authorization", "").encode(), want.encode()): raise web.HTTPUnauthorized(text="wrong or missing push_key")

    async def push(self, req):
        self.allowed(req)
        try: m = await req.json(); assert isinstance(m, dict) and m.get("t") in PUSHABLE
        except (ValueError, AssertionError): raise web.HTTPBadRequest(text="send a JSON object with t = one of " + ", ".join(sorted(PUSHABLE)))
        try: return web.json_response({"sent_to": await self.to_orbs(m)})
        except ValueError as e: raise web.HTTPBadRequest(text=str(e))

    async def overlay(self, req):
        self.allowed(req); name = req.match_info["name"]
        if name not in OVERLAYS: raise web.HTTPNotFound(text="visual, time or dashboard")
        return web.json_response({"sent_to": await self.to_orbs({"t": "cfg", "overlay": OVERLAYS[name]})})

    async def face(self, req):
        self.allowed(req); name = req.match_info["name"]
        if name not in FACES: raise web.HTTPNotFound(text=", ".join(sorted(FACES)))
        return web.json_response({"sent_to": await self.to_orbs({"t": "cfg", "face": name})})

    async def art(self, req):                                    # 240 x 240 JPEG covers, see PAYLOAD.md
        name = req.match_info["name"]; f = CONF_FILE.resolve().parent / "art" / name
        if not re.fullmatch(r"[\w-]+\.jpg", name) or not f.is_file(): raise web.HTTPNotFound()
        return web.FileResponse(f)

    # ---- Home Assistant (optional) ----
    async def home_assistant(self):
        ha = self.conf.get("home_assistant") or {}
        if not ha.get("url"): return
        head = {"Authorization": "Bearer " + ha["token"]}; bad = None
        async with ClientSession(headers=head, timeout=ClientTimeout(total=10)) as s:
            while True:
                try:
                    async with s.get(ha["url"].rstrip("/") + "/api/states") as r:
                        r.raise_for_status(); st = {e["entity_id"]: e for e in await r.json()}
                    m = {"t": "cfg", "os": house(ha, st)}; self.last["house"] = m; await self.to_orbs(dict(m))
                    if bad is not False: log("Home Assistant: reading", len(st), "entities"); bad = False
                except Exception as e:                           # keep trying; the orb greys old values by itself after 10 minutes
                    if bad is not True: log("Home Assistant not answering:", type(e).__name__, e); bad = True
                await asyncio.sleep(20)


def house(ha, st):
    """Home Assistant states -> the orb's "os" keys. Only what is named in hub.json is sent."""
    state = lambda e: st.get(e, {}).get("state"); attr = lambda e, k: st.get(e, {}).get("attributes", {}).get(k)
    count = lambda key, good: sum(good(state(e)) for e in ha[key]) if ha.get(key) else None
    out = {}; w = ha.get("weather")
    if w and isinstance(attr(w, "temperature"), (int, float)):
        words, icon = WX.get(state(w), (str(state(w)).capitalize(), 0)); out["wx"] = [round(attr(w, "temperature")), None, None, words, icon]
    cams = ha.get("cameras") or []
    if any(ha.get(k) for k in ("lights", "ac", "cameras", "doors")):
        out["ho"] = [count("lights", lambda s: s == "on"), count("ac", lambda s: s not in (None, "off", "unavailable", "unknown")),
                     count("cameras", lambda s: s not in (None, "unavailable", "unknown")), count("doors", lambda s: s == "on"), len(cams), ""]
    p = ha.get("media_player")
    if p: on = state(p) == "playing"; out["np"] = [(attr(p, "media_title") or "")[:47] if on else "", (attr(p, "media_artist") or "")[:47] if on else "", ""]
    return out


def main():
    if not CONF_FILE.exists(): sys.exit("There is no %s yet. Make one with: cp hub.example.json %s, then fill it in" % (CONF_FILE.name, CONF_FILE.name))
    conf = json.loads(CONF_FILE.read_text())
    if len(conf.get("push_key", "")) < 32: sys.exit("push_key in %s is missing: python3 orb_hub.py --new-key" % CONF_FILE.name)
    for oid, o in conf["orbs"].items():
        if not re.fullmatch(r"[0-9a-fA-F]{64}", o.get("key", "")): sys.exit("orb %s needs a 64-digit key: python3 orb_hub.py --new-key" % oid)
    hub = Hub(conf); app = web.Application()
    app.add_routes([web.get("/orb", hub.orb), web.post("/push", hub.push), web.post("/overlay/{name}", hub.overlay), web.post("/face/{name}", hub.face), web.get("/art/{name}", hub.art)])

    async def start(app): app["ha"] = asyncio.create_task(hub.home_assistant())
    app.on_startup.append(start)
    log("hub on port", conf.get("port", 9341), "for", ", ".join(conf["orbs"]))
    web.run_app(app, host=conf.get("listen", "0.0.0.0"), port=conf.get("port", 9341), print=None)


if __name__ == "__main__": main()
