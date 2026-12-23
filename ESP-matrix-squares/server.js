/*
 * Serveur léger pour le simulateur de matrice.
 * - Sert les fichiers statiques (simulator.html, etc.).
 * - Expose une petite API de persistance :
 *     GET  /api/state  -> renvoie l'état enregistré (JSON)
 *     POST /api/state  -> enregistre l'état (réglages + capteurs) dans state.json
 * Ainsi tout ce qui est enregistré depuis la page web est retrouvé après
 * fermeture/réouverture, même sur une autre machine du réseau local.
 *
 * Aucune dépendance : lancer avec «  node server.js  » (depuis ce dossier)
 * ou «  node ESP-matrix-squares/server.js  » (depuis la racine du dépôt).
 */
const http = require("http");
const fs   = require("fs");
const path = require("path");

const DIR   = __dirname;
const STATE = path.join(DIR, "state.json");
const PORT  = process.env.PORT || 3461;

const TYPES = {
  ".html": "text/html; charset=utf-8",
  ".js":   "text/javascript; charset=utf-8",
  ".css":  "text/css; charset=utf-8",
  ".json": "application/json; charset=utf-8",
  ".ino":  "text/plain; charset=utf-8",
};

function send(res, code, type, body) {
  res.writeHead(code, { "Content-Type": type, "Access-Control-Allow-Origin": "*" });
  res.end(body);
}

// ─── État émotion : tally décroissant, source unique pour l'écran ET la lumière ───
// Un détecteur (webcam, etc.) POST /api/emotion {emotion:"joie"} ou {scores:{...}}.
// Le simulateur et un contrôleur lumière lisent GET /api/emotion -> dominant + rgb.
const EMO_RGB = {
  joie: [255, 210, 40], tristesse: [60, 120, 255], colere: [255, 50, 40],
  peur: [160, 60, 230], surprise: [40, 220, 230], degout: [90, 200, 70], neutre: [200, 200, 210],
};
let emoTally = {}, emoLast = Date.now();
function emoDecay() {
  const now = Date.now(), f = Math.exp(-((now - emoLast) / 1000) / 6);   // demi-vie ~4 s
  emoLast = now;
  for (const k in emoTally) { emoTally[k] *= f; if (emoTally[k] < 0.001) delete emoTally[k]; }
}
function emoDominant() {
  let best = -1, bk = "neutre";
  for (const k in emoTally) if (emoTally[k] > best) { best = emoTally[k]; bk = k; }
  return bk;
}

const server = http.createServer((req, res) => {
  // Pré-vol CORS
  if (req.method === "OPTIONS") {
    res.writeHead(204, {
      "Access-Control-Allow-Origin": "*",
      "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
      "Access-Control-Allow-Headers": "Content-Type",
    });
    return res.end();
  }

  const url = req.url.split("?")[0];

  // ─── API de persistance ───
  if (url === "/api/state") {
    if (req.method === "GET") {
      fs.readFile(STATE, "utf8", (e, d) => send(res, 200, TYPES[".json"], e ? "{}" : d));
      return;
    }
    if (req.method === "POST") {
      let body = "";
      req.on("data", c => (body += c));
      req.on("end", () => {
        try { JSON.parse(body || "{}"); } catch (_) { return send(res, 400, TYPES[".json"], '{"error":"bad json"}'); }
        fs.writeFile(STATE, body || "{}", err =>
          send(res, err ? 500 : 200, TYPES[".json"], err ? '{"error":"write"}' : '{"ok":true}'));
      });
      return;
    }
    return send(res, 405, TYPES[".json"], '{"error":"method"}');
  }

  // ─── API émotion ───
  if (url === "/api/emotion") {
    if (req.method === "GET") {
      emoDecay();
      const dom = emoDominant();
      return send(res, 200, TYPES[".json"], JSON.stringify({ dominant: dom, rgb: EMO_RGB[dom] || [200, 200, 210], tally: emoTally, ts: Date.now() }));
    }
    if (req.method === "POST") {
      let body = "";
      req.on("data", c => (body += c));
      req.on("end", () => {
        let o; try { o = JSON.parse(body || "{}"); } catch (_) { return send(res, 400, TYPES[".json"], '{"error":"bad json"}'); }
        emoDecay();
        if (o.scores && typeof o.scores === "object") { for (const k in o.scores) emoTally[k] = (emoTally[k] || 0) + Number(o.scores[k] || 0); }
        else if (o.emotion) emoTally[o.emotion] = (emoTally[o.emotion] || 0) + (Number(o.weight) || 1);
        const dom = emoDominant();
        send(res, 200, TYPES[".json"], JSON.stringify({ ok: true, dominant: dom, rgb: EMO_RGB[dom] || [200, 200, 210] }));
      });
      return;
    }
    return send(res, 405, TYPES[".json"], '{"error":"method"}');
  }

  // ─── Fichiers statiques ───
  let rel = url === "/" ? "/simulator.html" : decodeURIComponent(url);
  const fp = path.normalize(path.join(DIR, rel));
  if (!fp.startsWith(DIR)) return send(res, 403, "text/plain", "forbidden");

  fs.readFile(fp, (e, d) => {
    if (e) return send(res, 404, "text/plain", "not found");
    send(res, 200, TYPES[path.extname(fp).toLowerCase()] || "application/octet-stream", d);
  });
});

server.on("error", (err) => {
  if (err.code === "EADDRINUSE") {
    console.log("");
    console.log("  Un serveur ecoute deja sur le port " + PORT + ".");
    console.log("  C'est probablement le simulateur deja lance.");
    console.log("  Ouvrez simplement  http://localhost:" + PORT + "  dans le navigateur.");
    console.log("  (Pour utiliser un autre port :  set PORT=3462 && node server.js )");
    console.log("");
    process.exit(0);   // sortie propre : pas de pile d'erreur
  }
  throw err;
});

server.listen(PORT, () => console.log("Simulateur + persistance : http://localhost:" + PORT));
