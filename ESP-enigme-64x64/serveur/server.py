#!/usr/bin/env python3
"""Suivi ENIGME 4x64 — stdlib seule. python server.py [port]  (defaut 8080)
Les bornes (ou la passerelle ESP-NOW->USB) POSTent des evenements ; la page web
lit /api/state et permet de nommer les joueurs / les equipes."""
import json, os, sys, time, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
DB = os.path.join(HERE, "state.json")
BORNES = ["CARRE", "PLUIE", "BALAYAGE", "TRON"]
lock = threading.Lock()

def fresh():
    return {"groups": [{"id": i, "name": "Sans équipe" if i == 0 else f"Équipe {i}"} for i in range(7)],
            "badges": {}, "prog": {}}
state = fresh()
if os.path.exists(DB):
    try: state = json.load(open(DB, encoding="utf8"))
    except Exception: pass

def save():
    json.dump(state, open(DB, "w", encoding="utf8"), ensure_ascii=False)

def prog(gid):
    p = state["prog"].setdefault(str(gid), {"start": 0, "finished": None, "best": None, "runs": 0, "bornes": []})
    if not p["bornes"]: p["bornes"] = [{"status": "todo", "hints": 0, "fails": 0, "at": 0} for _ in BORNES]
    return p

def event(d):
    t, b, uid, now = d.get("type"), int(d.get("borne", 0)) % 4, d.get("uid"), time.time()
    bd = None
    if uid:
        bd = state["badges"].setdefault(uid, {"name": "", "group": 0, "last": 0, "seen": 0})
        bd["last"], bd["seen"], bd["borne"] = now, bd["seen"] + 1, b
    gid = bd["group"] if bd else 0
    p = prog(gid)
    if not p["start"]: p["start"] = now
    bo = p["bornes"][b]
    if t == "badge" and bo["status"] == "todo": bo["status"] = "play"
    elif t == "hint": bo["hints"] += 1
    elif t == "fail": bo["fails"] += 1
    elif t == "solved": bo["status"], bo["at"] = "done", now
    elif t == "finale":
        dur = now - p["start"]; p["finished"] = dur; p["runs"] += 1
        p["best"] = dur if p["best"] is None else min(p["best"], dur)
        p["bornes"] = []; p["start"] = 0; prog(gid)
    save()

class H(BaseHTTPRequestHandler):
    def _send(self, code, body, ctype="application/json"):
        if not isinstance(body, bytes): body = json.dumps(body, ensure_ascii=False).encode()
        self.send_response(code); self.send_header("Content-Type", ctype + "; charset=utf-8")
        self.send_header("Access-Control-Allow-Origin", "*"); self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_OPTIONS(self): self._send(204, b"")
    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/api/state":
            with lock: self._send(200, {**state, "now": time.time(), "bornes": BORNES})
        elif path in ("/", "/index.html"): self._send(200, open(os.path.join(HERE, "index.html"), "rb").read(), "text/html")
        elif path == "/proto": self._send(200, open(os.path.join(HERE, "..", "proto.html"), "rb").read(), "text/html")
        else: self._send(404, {"error": "not found"})
    def do_POST(self):
        try: d = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        except Exception: return self._send(400, {"error": "json"})
        with lock:
            if self.path == "/api/event": event(d)
            elif self.path == "/api/badge" and d.get("uid"):            # nom / equipe d'un joueur
                bd = state["badges"].setdefault(d["uid"], {"name": "", "group": 0, "last": 0, "seen": 0})
                if "name" in d: bd["name"] = str(d["name"])[:20]
                if "group" in d: bd["group"] = int(d["group"])
                save()
            elif self.path == "/api/group":                              # renommer une equipe
                for g in state["groups"]:
                    if g["id"] == int(d.get("id", -1)): g["name"] = str(d.get("name", ""))[:24]
                save()
            elif self.path == "/api/reset": state.clear(); state.update(fresh()); save()
            else: return self._send(404, {"error": "not found"})
        self._send(200, {"ok": True})
    def log_message(self, *a): pass

if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    print(f"ENIGME 4x64 — suivi sur http://localhost:{port}/  (simulateur : /proto)")
    ThreadingHTTPServer(("0.0.0.0", port), H).serve_forever()
