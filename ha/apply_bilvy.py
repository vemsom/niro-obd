"""Lägger bilvy-sektionen (bilvy_section.json) i dashboard_bilen / vy "bil".

Idempotent: sektionen har en markör (markdown-titeln) och läggs bara till en gång.
Guard: alla refererade entiteter måste finnas i HA, annars vägrar skriptet (--force
överstyr, men då ritas "Entity not available"-kort i dashboarden).

    export HASS_URL=... HASS_TOKEN=...
    python apply_bilvy.py            # torrkörning om något saknas
    python apply_bilvy.py --apply    # skriv
"""
import asyncio
import json
import os
import sys
import time

import aiohttp

URL_PATH = "dashboard-bilen"
VIEW = "bil"
MARKER = "Batteriet direkt från BMS:en"


def ws_url(base: str) -> str:
    return base.replace("https://", "wss://").replace("http://", "ws://").rstrip("/") + "/api/websocket"


class WS:
    def __init__(self, sess, ws):
        self.sess, self.ws, self.n = sess, ws, 0

    async def call(self, type_, **kw):
        self.n += 1
        msg = {"id": self.n, "type": type_}
        msg.update(kw)
        await self.ws.send_json(msg)
        while True:
            r = await self.ws.receive_json()
            if r.get("id") == self.n and r.get("type") == "result":
                if not r.get("success"):
                    raise RuntimeError(f"{type_} failed: {r.get('error')}")
                return r.get("result")


async def main(apply: bool, force: bool):
    base = os.environ["HASS_URL"].rstrip("/")
    tok = os.environ["HASS_TOKEN"]
    section = json.load(open("bilvy_section.json"))
    need = sorted({e["entity"] for c in section["cards"]
                   for e in (c.get("entities") or []) if isinstance(e, dict) and "entity" in e}
                  | {e.get("entity") for c in section["cards"] if c["type"] == "grid"
                     for e in c["cards"]})

    async with aiohttp.ClientSession() as s:
        async with s.ws_connect(ws_url(base), ssl=False, heartbeat=30) as ws:
            hello = await ws.receive_json()
            assert hello["type"] == "auth_required", hello
            await ws.send_json({"type": "auth", "access_token": tok})
            auth = await ws.receive_json()
            assert auth["type"] == "auth_ok", auth
            w = WS(s, ws)

            states = {x["entity_id"]: x for x in await w.call("get_states")}
            missing = [e for e in need if e not in states]
            print(f"entiteter i HA: {len(need) - len(missing)}/{len(need)}")
            for m in missing:
                print("  SAKNAS:", m)
            if missing and not force:
                print("\nAVBRUTET: sektionen ritas inte med saknade entiteter. "
                      "Kör med --force för att lägga den ändå.")
                return 1

            cfg = await w.call("lovelace/config", url_path=URL_PATH)
            views = cfg["views"]
            labels = [(v.get("path"), v.get("title"), len(v.get("cards", []))) for v in views]
            print("vyer:", labels)
            view = next((v for v in views if v.get("path") == VIEW), None)
            if view is None:
                print("AVBRUTET: ingen vy med path", VIEW)
                return 1
            if any(c.get("title") == MARKER for c in view.get("cards", [])):
                print("Redan applicerad (markören finns) — inget att göra.")
                return 0

            backup = f"lovelace-bilen-backup-{time.strftime('%Y%m%d-%H%M%S')}.json"
            open(backup, "w").write(json.dumps(cfg, ensure_ascii=False, indent=2))
            print("backup:", backup, "| kort före:", len(view["cards"]))

            if not apply:
                print("torrkörning: --apply för att skriva")
                return 0

            view["cards"] = view["cards"] + [section]
            await w.call("lovelace/config/save", url_path=URL_PATH, config=cfg)

            again = await w.call("lovelace/config", url_path=URL_PATH)
            av = next(v for v in again["views"] if v.get("path") == VIEW)
            others_before = [l for l in labels if l[0] != VIEW]
            others_after = [(v.get("path"), v.get("title"), len(v.get("cards", [])))
                            for v in again["views"] if v.get("path") != VIEW]
            print("kort efter:", len(av["cards"]))
            print("sista kortet är sektionen:", av["cards"][-1].get("type") == "vertical-stack",
                  "| markör:", any(c.get("title") == MARKER for c in av["cards"]))
            print("övriga vyer oförändrade:", others_before == others_after)
            return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main("--apply" in sys.argv, "--force" in sys.argv)))
