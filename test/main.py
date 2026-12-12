# PC replica of the bot's Discord flow: gateway IDENTIFY (intents=1),
# on INTERACTION_CREATE -> defer(type5) then after 1.5s PATCH(type7).
# Prints every HTTP status + response body. Token read from secrets.h, never printed.
import asyncio, json, re, sys
import requests, websockets

import os
_here = os.path.dirname(os.path.abspath(__file__))
SECRETS = os.path.join(_here, "..", "include", "secrets.h")
CFG     = os.path.join(_here, "..", "include", "config.h")

def grab(path, name, quoted=True):
    src = open(path, encoding="utf-8", errors="replace").read()
    pat = r'#define\s+' + name + r'\s+("([^"]+)"|(\d+))'
    m = re.search(pat, src)
    if not m: sys.exit("missing " + name)
    return m.group(2) if m.group(2) else m.group(3)

TOKEN   = grab(SECRETS, "DISCORD_BOT_TOKEN")
APP_ID  = grab(SECRETS, "DISCORD_APP_ID")
GUILD   = grab(CFG, "DISCORD_GUILD_ID")
CH      = grab(CFG, "DISCORD_CONTROL_CHANNEL")
HEADERS = {"Authorization": "Bot " + TOKEN,
           "Content-Type": "application/json",
           "User-Agent": "DiscordBot (https://github.com/Raven-s-Soul/ESP32-ServerController, 1.0)"}

def rest(method, path, body=None):
    url = "https://discord.com" + path
    r = requests.request(method, url, headers=HEADERS,
                         json=body, timeout=15)
    print(f"  -> {method} {path} = HTTP {r.status_code}")
    if r.status_code not in (200, 201, 204):
        print("     body:", r.text[:400])
    return r

async def run():
    # 1) Register commands exactly like firmware (validates the whole REST path now)
    cmds = [
        {"name": "wake",   "description": "Turn the Proxmox server on (Wake-on-LAN)"},
        {"name": "status", "description": "Check if the server is online"},
        {"name": "ping",   "description": "Check if the bot is alive"},
        {"name": "help",   "description": "How to use this bot"},
    ]
    guild = grab(CFG, "DISCORD_GUILD_ID")
    r = rest("PUT", f"/api/v10/applications/{APP_ID}/guilds/{guild}/commands", cmds)
    print("command registration:", "OK" if r.status_code in (200, 201) else "FAILED")

    async with websockets.connect("wss://gateway.discord.gg/?v=10&encoding=json") as ws:
        hello = json.loads(await ws.recv())
        hb_ms = hello["d"]["heartbeat_interval"]
        seq = None
        async def identify():
            await ws.send(json.dumps({"op": 2, "d": {
                "token": TOKEN, "intents": 1,
                "properties": {"os": "pc-test", "browser": "harness", "device": "harness"},
                "shard": [0, 1]}}))
            print("IDENTIFY sent")
        await identify()
        async def hbloop():
            while True:
                await asyncio.sleep(hb_ms / 1000)
                await ws.send(json.dumps({"op": 1, "d": seq}))
        asyncio.create_task(hbloop())

        async for raw in ws:
            msg = json.loads(raw)
            if msg.get("s") is not None: seq = msg["s"]
            op, t = msg.get("op"), msg.get("t")
            if op == 9:
                print("INVALID_SESSION"); break
            if op == 0 and t == "INTERACTION_CREATE":
                d = msg["d"]
                name = d["data"]["name"]
                iid, tok = d["id"], d["token"]
                ch = d.get("channel_id", "?")
                print(f"[{t}] /{name} id={iid} channel={ch} expected={CH} "
                      + ("MATCH" if ch == CH else "**WRONG CHANNEL**"))
                r = rest("POST", f"/api/v10/interactions/{iid}/{tok}/callback", {"type": 5})
                defer_ok = r.status_code in (200, 201, 204)
                print("defer:", "OK (Discord shows 'is thinking...')" if defer_ok else "FAILED")
                await asyncio.sleep(1.5)
                # Correct per docs: edit ORIGINAL response via webhook endpoint
                r2 = rest("PATCH", f"/api/v10/webhooks/{APP_ID}/{tok}/messages/@original",
                          {"content": "PC-harness: defer+update flow works ✅"})
                print("update:", "OK (message should have changed)" if r2.status_code == 200 else "FAILED")

import urllib3; urllib3.disable_warnings()
asyncio.run(run())
